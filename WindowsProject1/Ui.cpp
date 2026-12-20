// =============================================================================
//  Ui.cpp  --  自绘控件与图表库的实现（GDI+）
// -----------------------------------------------------------------------------
//  内容 :
//    · 主题色定义与字体缓存（"Microsoft YaHei UI"，按字号缓存，避免每帧重建）
//    · 基础绘制：圆角填充、描边、阴影、分割线、文本（左/中/右、换行、垂直居中）
//    · 交互控件：Button / Toggle / Stepper（绘制同时把命中矩形写入 Ctx::hits）
//    · 容器与展示：Card / Chip / Progress / Metric / Legend
//    · 图表：Donut（环形占比）/ Bars（柱状）/ LineTrend（折线）/ Histo（直方图）
//    · 图像：BitmapFromMat（cv::Mat -> Gdiplus::Bitmap）、DrawMatView（缩放/旋转/平移）
//  注意 : 调用方必须先 g->SetPageUnit(UnitPixel)，否则 144DPI 下像素会被再次放大。
// =============================================================================
#include "Ui.h"
#include <opencv2/imgproc.hpp>
#include <map>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace ui
{
    Color kBg(255, 243, 246, 251);
    Color kCard(255, 255, 255, 255);
    Color kBorder(255, 228, 233, 241);
    Color kText(255, 24, 32, 46);
    Color kSub(255, 95, 107, 125);
    Color kMuted(255, 146, 156, 174);
    Color kAccent(255, 56, 105, 244);
    Color kAccent2(255, 124, 92, 255);
    Color kGreen(255, 32, 158, 106);
    Color kRed(255, 226, 70, 74);
    Color kWarn(255, 232, 155, 30);
    Color kGray(255, 138, 148, 166);
    Color kCat[4] = {
        Color(255, 59, 130, 246),
        Color(255, 34, 160, 107),
        Color(255, 229, 72, 77),
        Color(255, 138, 148, 166)
    };

    Color Col(BYTE a, BYTE r, BYTE g, BYTE b) { return Color(a, r, g, b); }

    static Font* GetFont(float px, bool bold)
    {
        static std::map<long long, Font*> cache;
        long long key = (long long)std::lround(px * 10.f) * 2 + (bold ? 1 : 0);
        auto it = cache.find(key);
        if (it != cache.end()) return it->second;

        Font* f = new Font(L"Microsoft YaHei UI", px, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        if (f->GetLastStatus() != Ok)
        {
            delete f;
            f = new Font(L"Microsoft YaHei", px, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        }
        cache[key] = f;
        return f;
    }

    RECT Inset(RECT r, int dx, int dy) { return RECT{ r.left + dx, r.top + dy, r.right - dx, r.bottom - dy }; }
    RectF RF(RECT r) { return RectF((REAL)r.left, (REAL)r.top, (REAL)W(r), (REAL)H(r)); }

    void FillSolid(Ctx& c, RECT r, Color col)
    {
        SolidBrush b(col);
        c.g->FillRectangle(&b, RF(r));
    }

    void FillRound(Ctx& c, RECT r, int radius, Color col)
    {
        GraphicsPath p;
        float rad = (float)std::min(radius, std::min(W(r), H(r)) / 2);
        float d = rad * 2.f;
        RectF rr = RF(r);
        if (d < 2.f) { p.AddRectangle(rr); }
        else
        {
            p.AddArc(rr.X, rr.Y, d, d, 180, 90);
            p.AddArc(rr.GetRight() - d, rr.Y, d, d, 270, 90);
            p.AddArc(rr.GetRight() - d, rr.GetBottom() - d, d, d, 0, 90);
            p.AddArc(rr.X, rr.GetBottom() - d, d, d, 90, 90);
            p.CloseFigure();
        }
        SolidBrush b(col);
        c.g->FillPath(&b, &p);
    }

    void StrokeRound(Ctx& c, RECT r, int radius, Color col, float w)
    {
        GraphicsPath p;
        float rad = (float)std::min(radius, std::min(W(r), H(r)) / 2);
        float d = rad * 2.f;
        RectF rr = RF(r);
        if (d < 2.f) { p.AddRectangle(rr); }
        else
        {
            p.AddArc(rr.X, rr.Y, d, d, 180, 90);
            p.AddArc(rr.GetRight() - d, rr.Y, d, d, 270, 90);
            p.AddArc(rr.GetRight() - d, rr.GetBottom() - d, d, d, 0, 90);
            p.AddArc(rr.X, rr.GetBottom() - d, d, d, 90, 90);
            p.CloseFigure();
        }
        Pen pen(col, w);
        c.g->DrawPath(&pen, &p);
    }

    void HLine(Ctx& c, int y, int x1, int x2, Color col, float w)
    {
        Pen pen(col, w);
        c.g->DrawLine(&pen, (REAL)x1, (REAL)y, (REAL)x2, (REAL)y);
    }

    void VLine(Ctx& c, int x, int y1, int y2, Color col, float w)
    {
        Pen pen(col, w);
        c.g->DrawLine(&pen, (REAL)x, (REAL)y1, (REAL)x, (REAL)y2);
    }

    void Shadow(Ctx& c, RECT r, int radius, int spread, BYTE alpha)
    {
        for (int i = spread; i >= 1; --i)
        {
            BYTE a = (BYTE)(alpha * (1.0 - (double)i / (double)(spread + 1)) * 0.55);
            if (a == 0) continue;
            RECT rr{ r.left - i, r.top - i + 2, r.right + i, r.bottom + i + 2 };
            FillRound(c, rr, radius + i, Col(a, 24, 32, 48));
        }
    }

    void Text(Ctx& c, const std::wstring& t, RECT r, float px, Color col,
              int align, bool bold, bool wrap, bool vcenter)
    {
        if (!c.g || t.empty()) return;
        Font* f = GetFont(px, bold);
        StringFormat fmt;
        fmt.SetAlignment(align == 1 ? StringAlignmentCenter : (align == 2 ? StringAlignmentFar : StringAlignmentNear));
        fmt.SetLineAlignment(vcenter ? StringAlignmentCenter : StringAlignmentNear);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        fmt.SetFormatFlags(StringFormatFlagsNoClip);
        if (!wrap) fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsNoWrap);
        SolidBrush br(col);
        c.g->DrawString(t.c_str(), (INT)t.size(), f, RF(r), &fmt, &br);
    }

    float TextW(Ctx& c, const std::wstring& t, float px, bool bold)
    {
        if (!c.g || t.empty()) return 0.f;
        Font* f = GetFont(px, bold);
        StringFormat fmt;
        fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
        RectF layout(0, 0, 6000, 200), bounds;
        c.g->MeasureString(t.c_str(), (INT)t.size(), f, layout, &fmt, &bounds);
        return bounds.Width;
    }

    std::vector<std::wstring> WrapLines(Ctx& c, const std::wstring& t, float px, float maxW, int maxLines)
    {
        std::vector<std::wstring> out;
        std::wstring line;
        for (wchar_t ch : t)
        {
            if (ch == L'\n') { out.push_back(line); line.clear(); continue; }
            std::wstring test = line + ch;
            if (!line.empty() && TextW(c, test, px, false) > maxW)
            {
                out.push_back(line);
                line = std::wstring(1, ch);
            }
            else line = test;
        }
        if (!line.empty()) out.push_back(line);
        if (maxLines > 0 && (int)out.size() > maxLines)
        {
            out.resize(maxLines);
            out.back() += L"…";
        }
        return out;
    }

    void Clip(Ctx& c, RECT r) { c.g->SetClip(RF(r)); }
    void Unclip(Ctx& c) { c.g->ResetClip(); }

    int Button(Ctx& c, int id, RECT r, const std::wstring& label, int style, bool enabled)
    {
        bool hov = enabled && PtIn(r, c.mouse);
        Color fill, txt, bd;
        switch (style)
        {
        case 1: // primary
            fill = hov ? Col(255, 40, 88, 224) : kAccent;
            txt = Col(255, 255, 255, 255);
            bd = fill;
            break;
        case 2: // danger（浅红）
            fill = hov ? Col(255, 253, 226, 226) : Col(255, 254, 238, 238);
            txt = Col(255, 206, 60, 64);
            bd = Col(255, 246, 208, 208);
            break;
        case 3: // ghost
            fill = Col(hov ? 26 : 0, 56, 105, 244);
            txt = kAccent;
            bd = Col(0, 0, 0, 0);
            break;
        default: // secondary
            fill = hov ? Col(255, 240, 245, 253) : Col(255, 255, 255, 255);
            txt = Col(255, 54, 64, 82);
            bd = kBorder;
            break;
        }
        if (!enabled)
        {
            fill = Col(255, 241, 243, 247);
            txt = Col(255, 163, 171, 184);
            bd = Col(255, 233, 236, 242);
        }
        if (style != 3) { FillRound(c, r, 8, fill); StrokeRound(c, r, 8, bd, 1.f); }
        Text(c, label, r, 12.5f, txt, 1, false, false, true);
        if (enabled && c.hits) c.hits->push_back({ id, r });
        return id;
    }

    int Toggle(Ctx& c, int id, RECT r, const std::wstring& label, bool on)
    {
        bool hov = PtIn(r, c.mouse);
        RECT sw = Rc(r.left, r.top + (H(r) - 22) / 2, 42, 22);
        FillRound(c, sw, 11, on ? kAccent : Col(255, 214, 219, 229));
        int knobX = on ? sw.right - 19 : sw.left + 3;
        SolidBrush wb(Col(255, 255, 255, 255));
        c.g->FillEllipse(&wb, (REAL)knobX, (REAL)(sw.top + 3), 16.f, 16.f);
        Text(c, label, Rc(r.left + 54, r.top, W(r) - 54, H(r)), 12.5f,
             hov ? kText : kSub, 0, false, false, true);
        if (c.hits) c.hits->push_back({ id, r });
        return id;
    }

    int Stepper(Ctx& c, int idMinus, int idPlus, RECT r, const std::wstring& label,
                int value, int lo, int hi, const std::wstring& suffix)
    {
        RECT box = r;
        if (!label.empty())
        {
            Text(c, label, Rc(r.left, r.top, W(r), 18), 11.5f, kSub, 0, false, false, true);
            box = Rc(r.left, r.top + 22, W(r), 32);
        }
        FillRound(c, box, 8, Col(255, 249, 250, 253));
        StrokeRound(c, box, 8, kBorder, 1.f);
        RECT minus = Rc(box.left, box.top, 34, H(box));
        RECT plus = Rc(box.right - 34, box.top, 34, H(box));

        bool hM = PtIn(minus, c.mouse), hP = PtIn(plus, c.mouse);
        if (hM) FillRound(c, minus, 8, Col(255, 234, 240, 252));
        if (hP) FillRound(c, plus, 8, Col(255, 234, 240, 252));
        Text(c, L"–", minus, 14.f, lo >= value ? kMuted : kAccent, 1, true, false, true);
        Text(c, L"+", plus, 14.f, hi <= value ? kMuted : kAccent, 1, true, false, true);

        wchar_t buf[64];
        swprintf_s(buf, L"%d%s", value, suffix.c_str());
        Text(c, buf, Rc(box.left + 34, box.top, W(box) - 68, H(box)), 13.f, kText, 1, true, false, true);

        if (c.hits)
        {
            c.hits->push_back({ idMinus, minus });
            c.hits->push_back({ idPlus, plus });
        }
        return value;
    }

    void Card(Ctx& c, RECT r, const std::wstring& title)
    {
        Shadow(c, r, 12, 7, 24);
        FillRound(c, r, 12, kCard);
        StrokeRound(c, r, 12, kBorder, 1.f);
        if (!title.empty())
            Text(c, title, Rc(r.left + 18, r.top + 13, W(r) - 36, 22), 13.5f, kText, 0, true, false, true);
    }

    void Chip(Ctx& c, RECT r, const std::wstring& text, Color fg, Color bg)
    {
        FillRound(c, r, 6, bg);
        Text(c, text, r, 11.f, fg, 1, false, false, true);
    }

    void Progress(Ctx& c, RECT r, double frac, Color col, Color bg)
    {
        FillRound(c, r, H(r) / 2, bg);
        int w = (int)(W(r) * std::max(0.0, std::min(1.0, frac)));
        if (w > 3) FillRound(c, Rc(r.left, r.top, w, H(r)), H(r) / 2, col);
    }

    void Metric(Ctx& c, RECT r, const std::wstring& label, const std::wstring& value,
                const std::wstring& sub, Color accent)
    {
        Card(c, r, L"");
        FillRound(c, Rc(r.left + 18, r.top + 16, 4, 16), 2, accent);
        Text(c, label, Rc(r.left + 30, r.top + 13, W(r) - 46, 20), 11.5f, kSub, 0, false, false, true);
        Text(c, value, Rc(r.left + 18, r.top + 36, W(r) - 36, 34), 23.f, kText, 0, true, false, false);
        if (!sub.empty())
            Text(c, sub, Rc(r.left + 18, r.bottom - 28, W(r) - 36, 16), 10.5f, kMuted, 0, false, false, false);
    }

    void Legend(Ctx& c, RECT r, const std::wstring& text, Color dot, Color txt)
    {
        SolidBrush b(dot);
        c.g->FillEllipse(&b, (REAL)(r.left + 2), (REAL)(r.top + H(r) / 2 - 4), 8.f, 8.f);
        Text(c, text, Rc(r.left + 16, r.top, W(r) - 16, H(r)), 11.5f, txt, 0, false, false, true);
    }

    void Donut(Ctx& c, RECT r, const std::vector<std::pair<std::wstring, double>>& items,
               const std::vector<Color>& cols)
    {
        double total = 0;
        for (auto& i : items) total += i.second;
        int size = std::min(W(r), H(r));
        RectF outer((REAL)(r.left + (W(r) - size) / 2.0), (REAL)(r.top + (H(r) - size) / 2.0), (REAL)size, (REAL)size);
        outer.Inflate(-6.f, -6.f);

        if (total <= 0.5)
        {
            SolidBrush gb(Col(255, 236, 239, 245));
            c.g->FillEllipse(&gb, outer);
            Text(c, L"暂无数据", r, 12.f, kMuted, 1, false, false, true);
            return;
        }

        float start = -90.f;
        for (size_t i = 0; i < items.size(); ++i)
        {
            float sweep = (float)(360.0 * items[i].second / total);
            if (sweep <= 0) continue;
            SolidBrush b(cols[i % cols.size()]);
            c.g->FillPie(&b, outer, start, sweep - 0.6f);
            start += sweep;
        }

        float ir = size * 0.30f;
        RectF inner(outer.X + outer.Width / 2 - ir, outer.Y + outer.Height / 2 - ir, ir * 2, ir * 2);
        SolidBrush wb(kCard);
        c.g->FillEllipse(&wb, inner);

        wchar_t buf[64];
        swprintf_s(buf, L"%d", (int)total);
        Text(c, buf, Rc((int)inner.X - 6, (int)(inner.Y + inner.Height / 2 - 20), (int)inner.Width + 12, 26),
             20.f, kText, 1, true, false, true);
        Text(c, L"目标总数", Rc((int)inner.X - 6, (int)(inner.Y + inner.Height / 2 + 6), (int)inner.Width + 12, 18),
             10.5f, kMuted, 1, false, false, true);
    }

    void Bars(Ctx& c, RECT r, const std::vector<std::pair<std::wstring, double>>& items,
              const std::vector<Color>& cols)
    {
        RECT plot{ r.left + 38, r.top + 14, r.right - 8, r.bottom - 30 };
        if (W(plot) < 40 || H(plot) < 40) return;

        double mx = 1;
        for (auto& i : items) mx = std::max(mx, i.second);
        for (int s = 0; s <= 4; ++s)
        {
            int y = plot.bottom - (int)((H(plot)) * s / 4.0);
            HLine(c, y, plot.left, plot.right, Col(255, 238, 241, 247), 1.f);
            wchar_t buf[32];
            swprintf_s(buf, L"%d", (int)std::lround(mx * s / 4.0));
            Text(c, buf, Rc(plot.left - 34, y - 8, 30, 16), 9.5f, kMuted, 2, false, false, true);
        }

        int n = (int)items.size();
        if (n == 0) return;
        float slot = (float)W(plot) / n;
        for (int i = 0; i < n; ++i)
        {
            float bw = std::min(slot * 0.36f, 42.f);
            float cx = plot.left + slot * (i + 0.5f);
            int hgt = (int)(H(plot) * (items[i].second / mx));
            RECT bar{ (int)(cx - bw / 2), plot.bottom - hgt, (int)(cx + bw / 2), plot.bottom };
            if (hgt > 1) FillRound(c, bar, (int)std::min(6.f, bw / 2), cols[i % cols.size()]);

            wchar_t buf[32];
            swprintf_s(buf, L"%d", (int)items[i].second);
            Text(c, buf, Rc((int)(cx - slot / 2), plot.bottom - hgt - 19, (int)slot, 16), 11.f, kText, 1, true, false, true);
            Text(c, items[i].first, Rc((int)(cx - slot / 2), plot.bottom + 7, (int)slot, 18), 11.f, kSub, 1, false, false, true);
        }
    }

    void LineTrend(Ctx& c, RECT r, const std::vector<std::pair<std::wstring, double>>& pts, Color col)
    {
        RECT plot{ r.left + 38, r.top + 14, r.right - 10, r.bottom - 28 };
        if (W(plot) < 40 || H(plot) < 40 || pts.size() < 2) return;

        double mx = 1;
        for (auto& p : pts) mx = std::max(mx, p.second);
        for (int s = 0; s <= 4; ++s)
        {
            int y = plot.bottom - (int)(H(plot) * s / 4.0);
            HLine(c, y, plot.left, plot.right, Col(255, 238, 241, 247), 1.f);
            wchar_t buf[32];
            swprintf_s(buf, L"%d", (int)std::lround(mx * s / 4.0));
            Text(c, buf, Rc(plot.left - 34, y - 8, 30, 16), 9.5f, kMuted, 2, false, false, true);
        }

        int n = (int)pts.size();
        std::vector<PointF> pf(n);
        for (int i = 0; i < n; ++i)
        {
            float x = plot.left + (float)W(plot) * i / (n - 1);
            float y = plot.bottom - (float)(H(plot) * pts[i].second / mx);
            pf[i] = PointF(x, y);
        }

        // 面积渐变
        GraphicsPath areaPath;
        areaPath.AddLine(pf[0].X, (REAL)plot.bottom, pf[0].X, pf[0].Y);
        for (int i = 1; i < n; ++i) areaPath.AddLine(pf[i - 1], pf[i]);
        areaPath.AddLine(pf[n - 1].X, pf[n - 1].Y, pf[n - 1].X, (REAL)plot.bottom);
        areaPath.CloseFigure();
        RectF ar = RF(plot);
        LinearGradientBrush areaBrush(ar, Color(70, col.GetR(), col.GetG(), col.GetB()),
                                          Color(6, col.GetR(), col.GetG(), col.GetB()), LinearGradientModeVertical);
        c.g->FillPath(&areaBrush, &areaPath);

        Pen pen(col, 2.2f);
        pen.SetLineJoin(LineJoinRound);
        GraphicsPath linePath;
        linePath.AddLine(pf[0], pf[1]);
        for (int i = 2; i < n; ++i) linePath.AddLine(pf[i - 1], pf[i]);
        c.g->DrawPath(&pen, &linePath);

        SolidBrush dot(col);
        SolidBrush white(kCard);
        for (int i = 0; i < n; ++i)
        {
            c.g->FillEllipse(&dot, pf[i].X - 4, pf[i].Y - 4, 8.f, 8.f);
            c.g->FillEllipse(&white, pf[i].X - 2, pf[i].Y - 2, 4.f, 4.f);

            int step = n > 7 ? 2 : 1;
            if (i % step == 0 || i == n - 1)
                Text(c, pts[i].first, Rc((int)pf[i].X - 26, plot.bottom + 6, 52, 16), 9.5f, kMuted, 1, false, false, false);
        }
        wchar_t buf[32];
        swprintf_s(buf, L"%d", (int)pts[n - 1].second);
        Text(c, buf, Rc((int)pf[n - 1].X - 30, (int)pf[n - 1].Y - 22, 60, 16), 10.5f, kText, 1, true, false, false);
    }

    void Histo(Ctx& c, RECT r, const std::vector<int>& bins, const std::vector<std::wstring>& labels, Color col)
    {
        RECT plot{ r.left + 34, r.top + 14, r.right - 10, r.bottom - 28 };
        if (bins.empty() || W(plot) < 40) return;
        int mx = 1;
        for (int b : bins) mx = std::max(mx, b);
        for (int s = 0; s <= 4; ++s)
        {
            int y = plot.bottom - (int)(H(plot) * s / 4.0);
            HLine(c, y, plot.left, plot.right, Col(255, 238, 241, 247), 1.f);
            wchar_t buf[32];
            swprintf_s(buf, L"%d", (int)(mx * s / 4.0));
            Text(c, buf, Rc(plot.left - 30, y - 8, 26, 16), 9.5f, kMuted, 2, false, false, true);
        }
        int n = (int)bins.size();
        float slot = (float)W(plot) / n;
        for (int i = 0; i < n; ++i)
        {
            float bw = slot * 0.62f;
            float cx = plot.left + slot * (i + 0.5f);
            int hgt = (int)(H(plot) * (double)bins[i] / mx);
            RECT bar{ (int)(cx - bw / 2), plot.bottom - hgt, (int)(cx + bw / 2), plot.bottom };
            SolidBrush b(Color(bins[i] ? 235 : 60, col.GetR(), col.GetG(), col.GetB()));
            if (hgt > 1) c.g->FillRectangle(&b, RF(bar));
            wchar_t buf[32];
            swprintf_s(buf, L"%d", bins[i]);
            Text(c, buf, Rc((int)(cx - slot / 2), plot.bottom - hgt - 18, (int)slot, 15), 10.f, kSub, 1, false, false, false);
            if (i < (int)labels.size())
                Text(c, labels[i], Rc((int)(cx - slot / 2), plot.bottom + 6, (int)slot, 16), 9.5f, kMuted, 1, false, false, false);
        }
    }

    Bitmap* BitmapFromMat(const cv::Mat& src)
    {
        if (src.empty()) return nullptr;
        cv::Mat bgra;
        if (src.channels() == 4) bgra = src;
        else if (src.channels() == 3) cv::cvtColor(src, bgra, cv::COLOR_BGR2BGRA);
        else cv::cvtColor(src, bgra, cv::COLOR_GRAY2BGRA);

        if (!bgra.isContinuous()) bgra = bgra.clone();

        Bitmap* bmp = new Bitmap(bgra.cols, bgra.rows, PixelFormat32bppARGB);
        BitmapData bd;
        Rect rc(0, 0, bgra.cols, bgra.rows);
        if (bmp->LockBits(&rc, ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Ok)
        {
            for (int y = 0; y < bgra.rows; ++y)
                memcpy((BYTE*)bd.Scan0 + (size_t)y * bd.Stride, bgra.ptr(y), (size_t)bgra.cols * 4);
            bmp->UnlockBits(&bd);
        }
        return bmp;
    }

    void DrawMatView(Ctx& c, Bitmap* bmp, RECT view, double zoom, double rotDeg, double panX, double panY)
    {
        if (!bmp || W(view) <= 4 || H(view) <= 4) return;
        GraphicsState st = c.g->Save();
        c.g->SetClip(RF(view));
        c.g->TranslateTransform((REAL)(view.left + W(view) / 2.0 + panX),
                                (REAL)(view.top + H(view) / 2.0 + panY));
        c.g->RotateTransform((REAL)rotDeg);
        c.g->ScaleTransform((REAL)zoom, (REAL)zoom);
        InterpolationMode old = c.g->GetInterpolationMode();
        c.g->SetInterpolationMode(InterpolationModeHighQualityBicubic);
        float iw = (float)bmp->GetWidth();
        float ih = (float)bmp->GetHeight();
        c.g->DrawImage(bmp, -iw / 2.f, -ih / 2.f, iw, ih);
        c.g->SetInterpolationMode(old);
        c.g->Restore(st);
    }
}
