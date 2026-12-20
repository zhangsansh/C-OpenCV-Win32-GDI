// =============================================================================
//  Ui.h  --  轻量自绘控件库（GDI+）
// -----------------------------------------------------------------------------
//  项目 : 生活垃圾分类可视化系统
//  职责 : 提供"无子窗口"的即时模式(Immediate Mode)控件：
//           卡片、按钮、开关、步进器、标签、进度条、指标卡、图例、
//           环形图 / 柱状图 / 折线图 / 直方图，以及 cv::Mat -> Gdiplus::Bitmap
//           转换与"可缩放+可旋转"的图片视图绘制。
//  机制 : 绘制的同时把 (控件 id, 矩形) 写入 hits 列表，主窗口用 HitTest 做命中判断，
//         因此不需要为每个控件创建 HWND；坐标一律使用"逻辑坐标"（1520×960 设计画布）。
//  说明 : 字体固定 "Microsoft YaHei UI"，按字号缓存；调用前必须已 SetPageUnit(UnitPixel)。
// =============================================================================
#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <opencv2/core.hpp>
#include <string>
#include <vector>

namespace ui
{
    // 主题色：背景 / 卡片 / 边框 / 主文字 / 次文字 / 弱文字 / 主色 / 辅色 / 绿 / 红 / 黄 / 灰
    extern Gdiplus::Color kBg, kCard, kBorder, kText, kSub, kMuted,
                         kAccent, kAccent2, kGreen, kRed, kWarn, kGray;
    extern Gdiplus::Color kCat[4];   // 四分类色：#3B82F6 / #22A06B / #E5484D / #8A94A6

    Gdiplus::Color Col(BYTE a, BYTE r, BYTE g, BYTE b);   // ARGB 组色

    // 绘制上下文：包住 Graphics、命中列表、当前鼠标位置（用于 hover 态）
    struct Ctx
    {
        Gdiplus::Graphics* g = nullptr;
        std::vector<std::pair<int, RECT>>* hits = nullptr;
        POINT mouse{ -99999, -99999 };
    };

    inline RECT Rc(int x, int y, int w, int h) { RECT r{ x, y, x + w, y + h }; return r; }
    inline int  W(RECT r) { return r.right - r.left; }
    inline int  H(RECT r) { return r.bottom - r.top; }
    inline bool PtIn(RECT r, POINT p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }
    RECT Inset(RECT r, int dx, int dy);      // 内缩矩形
    Gdiplus::RectF RF(RECT r);               // RECT -> RectF

    // ---- 基础绘制 ----
    void Shadow(Ctx& c, RECT r, int radius, int spread, BYTE alpha);   // 卡片投影
    void FillRound(Ctx& c, RECT r, int radius, Gdiplus::Color col);    // 圆角填充
    void StrokeRound(Ctx& c, RECT r, int radius, Gdiplus::Color col, float w = 1.f);
    void FillSolid(Ctx& c, RECT r, Gdiplus::Color col);
    void HLine(Ctx& c, int y, int x1, int x2, Gdiplus::Color col, float w = 1.f);  // 水平分隔线
    void VLine(Ctx& c, int x, int y1, int y2, Gdiplus::Color col, float w = 1.f);  // 垂直分隔线

    /// @brief 绘制文本。align：0 左 / 1 中 / 2 右；wrap：自动换行；vcenter：垂直居中。
    void Text(Ctx& c, const std::wstring& t, RECT r, float px, Gdiplus::Color col,
              int align = 0, bool bold = false, bool wrap = false, bool vcenter = false);
    /// @brief 度量文本宽度（与 Text 使用相同字体缓存，保证排版一致）。
    float TextW(Ctx& c, const std::wstring& t, float px, bool bold = false);
    /// @brief 按像素宽度折行，最多 maxLines 行，超出以省略号结尾。
    std::vector<std::wstring> WrapLines(Ctx& c, const std::wstring& t, float px, float maxW, int maxLines);

    void Clip(Ctx& c, RECT r);     // 设置裁剪区（滚动列表用）
    void Unclip(Ctx& c);           // 复位裁剪

    // ---- 交互控件：绘制 + 注册命中区域，返回传入的 id（便于链式调用） ----
    /// @brief 按钮。style：0 次要（白底描边）/ 1 主要（蓝底）/ 2 危险（红字）/ 3 幽灵（无底色）。
    int Button(Ctx& c, int id, RECT r, const std::wstring& label, int style = 0, bool enabled = true);
    int Toggle(Ctx& c, int id, RECT r, const std::wstring& label, bool on);   // 开关
    /// @brief 步进器：左侧 "-"、中间数值 + 单位、右侧 "+"；自动夹在 [lo, hi]。
    int Stepper(Ctx& c, int idMinus, int idPlus, RECT r, const std::wstring& label,
                int value, int lo, int hi, const std::wstring& suffix);

    void Card(Ctx& c, RECT r, const std::wstring& title = L"");              // 卡片容器（含标题）
    void Chip(Ctx& c, RECT r, const std::wstring& text, Gdiplus::Color fg, Gdiplus::Color bg); // 小标签
    void Progress(Ctx& c, RECT r, double frac, Gdiplus::Color col, Gdiplus::Color bg);         // 进度条
    void Metric(Ctx& c, RECT r, const std::wstring& label, const std::wstring& value,
                const std::wstring& sub, Gdiplus::Color accent);             // 指标卡
    void Legend(Ctx& c, RECT r, const std::wstring& text, Gdiplus::Color dot, Gdiplus::Color txt); // 图例

    // ---- 图表 ----
    void Donut(Ctx& c, RECT r, const std::vector<std::pair<std::wstring, double>>& items,
               const std::vector<Gdiplus::Color>& cols);        // 环形图（占比）
    void Bars(Ctx& c, RECT r, const std::vector<std::pair<std::wstring, double>>& items,
              const std::vector<Gdiplus::Color>& cols);        // 竖直柱状图
    void LineTrend(Ctx& c, RECT r, const std::vector<std::pair<std::wstring, double>>& pts, Gdiplus::Color col); // 折线趋势
    void Histo(Ctx& c, RECT r, const std::vector<int>& bins, const std::vector<std::wstring>& labels, Gdiplus::Color col); // 直方图

    /// @brief cv::Mat(BGR/BGRA) -> Gdiplus::Bitmap，调用方负责 delete。
    Gdiplus::Bitmap* BitmapFromMat(const cv::Mat& bgr);
    /// @brief 在 view 区域内绘制图片，支持缩放（zoom）、旋转（rotDeg）与平移（panX/panY）。
    ///        panX/panY 为相对视图中心的像素偏移，旋转围绕图片中心进行。
    void DrawMatView(Ctx& c, Gdiplus::Bitmap* bmp, RECT view, double zoom, double rotDeg, double panX, double panY);
}
