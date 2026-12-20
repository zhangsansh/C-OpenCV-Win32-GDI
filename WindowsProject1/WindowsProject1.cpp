// =============================================================================
//  WindowsProject1.cpp  --  程序入口与主窗口外壳
// -----------------------------------------------------------------------------
//  内容 :
//    1) wWinMain        : 初始化 GDI+ / AppState，创建主窗口；支持命令行带图启动
//                         （WindowsProject1.exe "D:\photo.jpg" 直接进入识别页并识别）
//    2) WndProc         : 消息循环入口；WM_PAINT 调 App::Paint，鼠标消息统一换算为
//                         逻辑坐标后交给 App（ToLogical）
//    3) App::Paint      : 双缓冲绘制；采用"固定设计画布 1520×960 + 等比缩放居中"，
//                         因此 100%~200% DPI 或 4K 屏下布局都不会被裁切
//    4) App::Layout/PaintHeader/PaintNav : 页面骨架（顶栏 + 左侧导航 + 内容区）
//    5) App::HitTest/OnClick/OnMove/OnWheel/OnMouseUp/Command : 命中测试与命令分发
//    6) App::Tick       : 定时器驱动（时钟刷新、视频帧刷新、首帧消费命令行图片）
//  说明 : 所有坐标均为"逻辑坐标"，物理像素换算见 App::ToLogical。
// =============================================================================
// WindowsProject1.cpp : 生活垃圾分类智能识别与可视化平台
//
// 轻量 Win32 + GDI+ 界面 + OpenCV 图像分析。
// 页面：识别工作台 / 日志与记录 / 数据分析 / 参数配置

#include "framework.h"
#include "WindowsProject1.h"
#include <windowsx.h>
#include <objbase.h>
#include <shellapi.h>
#include <commdlg.h>
#include <gdiplus.h>
#include <string>
#include <algorithm>
#include <map>

#include "Pages.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

using namespace Gdiplus;

#define MAX_LOADSTRING 100

App g_app;

static const wchar_t* kWndClass = L"GarbageSortWnd";
static const wchar_t* kTitle = L"生活垃圾分类智能识别与可视化平台";

static float DpiScaleOf(HWND h)
{
    typedef UINT(WINAPI* PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow pfn = (PFN_GetDpiForWindow)GetProcAddress(
        GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    if (pfn)
    {
        UINT d = pfn(h);
        if (d >= 72) return d / 96.f;
    }
    return 1.f;
}

static std::wstring WeekdayText(const SYSTEMTIME& t)
{
    static const wchar_t* wd[] = { L"星期日", L"星期一", L"星期二", L"星期三", L"星期四", L"星期五", L"星期六" };
    return wd[t.wDayOfWeek % 7];
}

static void ShellOpenPath(const std::wstring& path)
{
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void ShellShowInExplorer(const std::wstring& path)
{
    std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

// ------------------------------------------------------------------
// 初始化
// ------------------------------------------------------------------
void App::Init(HINSTANCE hInstance)
{
    inst = hInstance;
    dpiScale = 1.f;
    st.Init(hInstance);
    st.LogInfo(L"界面初始化完成，共 4 个功能页面");
}

void App::Cleanup()
{
    StopVideo();
    ClearGallery();
    if (view.bmp) { delete view.bmp; view.bmp = nullptr; }
}

// ------------------------------------------------------------------
// 布局
// ------------------------------------------------------------------
void App::Layout(RECT& content)
{
    RECT cl{};
    GetClientRect(hwnd, &cl);
    float k = dpiScale > 0 ? dpiScale : 1.f;
    int Wl = (int)(cl.right / k);
    int Hl = (int)(cl.bottom / k);
    content = ui::Rc(228, 84, std::max(200, Wl - 248), std::max(200, Hl - 104));
}

// ------------------------------------------------------------------
// 顶部与导航
// ------------------------------------------------------------------
void App::PaintHeader(ui::Ctx& c, RECT r)
{
    ui::FillSolid(c, r, ui::kCard);
    ui::HLine(c, r.bottom - 1, 0, r.right, ui::kBorder, 1.f);

    RECT logo = ui::Rc(20, 15, 34, 34);
    ui::FillRound(c, logo, 10, ui::kAccent);
    ui::Text(c, L"分", logo, 17.f, ui::Col(255, 255, 255, 255), 1, true, false, true);

    ui::Text(c, kTitle, ui::Rc(66, 12, 460, 24), 16.f, ui::kText, 0, true, false, true);
    ui::Text(c, L"OpenCV 分割 · 多特征分类 · 置信度分析 · 按日期自动归档", ui::Rc(66, 34, 520, 18),
             10.5f, ui::kMuted, 0, false, false, true);

    SYSTEMTIME now; GetLocalTime(&now);
    std::wstring clock = FmtDate(now) + L"  " + FmtClock(now);
    ui::Text(c, clock, ui::Rc(r.right - 320, 14, 210, 22), 12.f, ui::kSub, 2, false, false, true);
    ui::Text(c, WeekdayText(now), ui::Rc(r.right - 320, 34, 210, 18), 10.5f, ui::kMuted, 2, false, false, true);

    std::wstring root = st.cfg.rootDir;
    ui::Chip(c, ui::Rc(r.right - 640, 20, 300, 26), L"数据目录：" + root, ui::kSub, ui::Col(255, 244, 246, 251));
}

void App::PaintNav(ui::Ctx& c, RECT r)
{
    ui::FillSolid(c, r, ui::kCard);
    ui::VLine(c, r.right - 1, r.top, r.bottom, ui::kBorder, 1.f);

    struct Item { int id; PageId page; const wchar_t* icon; const wchar_t* label; const wchar_t* sub; };
    Item items[4] = {
        { NAV_DETECT,   PageId::Detect,   L"识", L"识别工作台", L"图片 / 视频目标识别" },
        { NAV_LOGS,     PageId::Logs,     L"志", L"日志与记录", L"操作日志 · 识别记录" },
        { NAV_CHARTS,   PageId::Charts,   L"图", L"数据分析",   L"分类统计 · 趋势图表" },
        { NAV_SETTINGS, PageId::Settings, L"设", L"参数配置",   L"存储目录 · 识别参数" }
    };

    int y = r.top + 16;
    for (auto& it : items)
    {
        RECT item = ui::Rc(r.left + 12, y, ui::W(r) - 24, 58);
        bool sel = (page == it.page);
        bool hov = ui::PtIn(item, c.mouse);
        if (sel)
        {
            ui::FillRound(c, item, 10, ui::Col(255, 238, 243, 255));
            ui::FillRound(c, ui::Rc(item.left + 1, item.top + 18, 3, 22), 2, ui::kAccent);
        }
        else if (hov)
        {
            ui::FillRound(c, item, 10, ui::Col(255, 247, 249, 252));
        }

        RECT ic = ui::Rc(item.left + 14, item.top + 15, 28, 28);
        ui::FillRound(c, ic, 8, sel ? ui::kAccent : ui::Col(255, 238, 242, 249));
        ui::Text(c, it.icon, ic, 13.f, sel ? ui::Col(255, 255, 255, 255) : ui::kSub, 1, true, false, true);
        ui::Text(c, it.label, ui::Rc(item.left + 52, item.top + 10, ui::W(item) - 62, 20), 12.5f,
                 sel ? ui::kAccent : ui::kText, 0, sel, false, true);
        ui::Text(c, it.sub, ui::Rc(item.left + 52, item.top + 31, ui::W(item) - 62, 18), 10.f,
                 ui::kMuted, 0, false, false, true);
        if (c.hits) c.hits->push_back({ it.id, item });
        y += 66;
    }

    // 底部概览
    RECT stat = ui::Rc(r.left + 12, r.bottom - 168, ui::W(r) - 24, 156);
    ui::FillRound(c, stat, 10, ui::Col(255, 247, 249, 252));
    ui::StrokeRound(c, stat, 10, ui::kBorder, 1.f);
    ui::Text(c, L"今日概览", ui::Rc(stat.left + 14, stat.top + 10, ui::W(stat) - 28, 18), 11.f, ui::kSub, 0, true, false, true);

    int tv = 0, td = 0, ti = 0;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        tv = st.stats.todayObjects;
        td = st.stats.todayDetections;
        ti = st.stats.todayImages;
    }
    struct { const wchar_t* k; int v; } rows[3] = {
        { L"目标总数", tv }, { L"识别次数", td }, { L"归档图片", ti }
    };
    int oy = stat.top + 34;
    for (auto& row : rows)
    {
        ui::Text(c, row.k, ui::Rc(stat.left + 14, oy, 88, 20), 10.5f, ui::kMuted, 0, false, false, true);
        ui::Text(c, std::to_wstring(row.v), ui::Rc(stat.left + 100, oy, ui::W(stat) - 114, 20), 11.5f, ui::kText, 2, true, false, true);
        oy += 24;
    }
    ui::HLine(c, oy + 2, stat.left + 14, stat.right - 14, ui::kBorder, 1.f);
    ui::Text(c, st.TodayDir(), ui::Rc(stat.left + 14, oy + 10, ui::W(stat) - 28, 36), 9.5f, ui::kMuted, 0, false, true, false);
}

// ------------------------------------------------------------------
// 绘制
// ------------------------------------------------------------------
void App::Paint(HDC hdc, RECT rc)
{
    UNREFERENCED_PARAMETER(rc);
    RECT cl{};
    GetClientRect(hwnd, &cl);
    int pw = std::max(1L, cl.right);
    int ph = std::max(1L, cl.bottom);

    dpiScale = DpiScaleOf(hwnd);

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, pw, ph);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    // 设计画布固定为 1520x960 逻辑像素，按窗口大小整体等比缩放并居中，
    // 这样在任何分辨率 / 缩放下布局都不会挤爆或被裁掉。
    {
        const float kDesignW = 1520.f, kDesignH = 960.f;
        float k = std::min(pw / kDesignW, ph / kDesignH);
        if (k <= 0.f) k = 1.f;
        dpiScale = k;
        fitOffX = (pw - kDesignW * k) * 0.5f;
        fitOffY = (ph - kDesignH * k) * 0.5f;
    }

    {
        Graphics gfx(mem);
        gfx.SetSmoothingMode(SmoothingModeAntiAlias);
        gfx.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        // 让 GDI+ 以“像素”为页面单位：否则 150% 缩放时字体还会被 DPI 再放大一次
        gfx.SetPageUnit(UnitPixel);

        // 先用背景色铺满整个客户区（画布以外的留白）
        SolidBrush bgBrush(ui::kBg);
        gfx.FillRectangle(&bgBrush, 0, 0, pw, ph);

        gfx.TranslateTransform(fitOffX, fitOffY);
        gfx.ScaleTransform(dpiScale, dpiScale);

        float k = dpiScale > 0 ? dpiScale : 1.f;
        UNREFERENCED_PARAMETER(k);
        const int Wl = 1520;
        const int Hl = 960;

        ui::Ctx c;
        c.g = &gfx;
        c.hits = &hits;
        c.mouse = mouse;

        hits.clear();
        rowMap.clear();

        ui::FillSolid(c, ui::Rc(0, 0, Wl, Hl), ui::kBg);
        PaintHeader(c, ui::Rc(0, 0, Wl, 64));
        PaintNav(c, ui::Rc(0, 64, 208, Hl - 64));

        RECT content = ui::Rc(228, 84, Wl - 248, Hl - 104);
        switch (page)
        {
        case PageId::Detect:   PageDetect(c, content);   break;
        case PageId::Logs:     PageLogs(c, content);     break;
        case PageId::Charts:   PageCharts(c, content);   break;
        case PageId::Settings: PageSettings(c, content); break;
        }
    }

    BitBlt(hdc, 0, 0, pw, ph, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// ------------------------------------------------------------------
// 命中与交互
// ------------------------------------------------------------------
int App::HitTest(POINT p)
{
    for (auto it = hits.rbegin(); it != hits.rend(); ++it)
        if (ui::PtIn(it->second, p)) return it->first;
    return 0;
}

void App::OnClick(POINT p)
{
    int id = HitTest(p);
    if (id)
    {
        Command(id);
        return;
    }
    if (ui::PtIn(view.viewRc, p) && (view.bmp || vid.bmp))
    {
        view.dragPan = true;
        view.dragStart = p;
        view.panX0 = view.panX;
        view.panY0 = view.panY;
        SetCapture(hwnd);
    }
}

void App::OnDoubleClick(POINT p)
{
    if (ui::PtIn(view.viewRc, p))
    {
        ResetTransform();
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void App::OnMove(POINT p)
{
    mouse = p;
    int hov = HitTest(p);
    bool changed = (hov != hover);
    hover = hov;

    if (view.dragPan)
    {
        view.panX = view.panX0 + (p.x - view.dragStart.x);
        view.panY = view.panY0 + (p.y - view.dragStart.y);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (view.dragRot)
    {
        view.rot = view.rot0 + (p.x - view.dragStart.x) * 0.4;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (changed) InvalidateRect(hwnd, nullptr, FALSE);
}

void App::OnMouseUp()
{
    if (view.dragPan || view.dragRot)
    {
        view.dragPan = false;
        view.dragRot = false;
        ReleaseCapture();
    }
}

void App::OnWheel(POINT p, short delta)
{
    if (ui::PtIn(view.viewRc, p))
    {
        double factor = delta > 0 ? 1.15 : 1.0 / 1.15;
        double nz = std::clamp(view.zoom * factor, 0.05, 30.0);
        double zr = nz / std::max(1e-6, view.zoom);
        double cx = (view.viewRc.left + view.viewRc.right) / 2.0;
        double cy = (view.viewRc.top + view.viewRc.bottom) / 2.0;
        double px = p.x - cx;
        double py = p.y - cy;
        view.panX = px - (px - view.panX) * zr;
        view.panY = py - (py - view.panY) * zr;
        view.zoom = nz;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (ui::PtIn(rcGal, p))
    {
        galScroll = std::max(0.0, galScroll - delta / 120.0 * 120.0);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (ui::PtIn(rcLogs, p))
    {
        logScroll = std::max(0.0, logScroll - delta / 120.0 * 2.0);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (ui::PtIn(rcRecs, p))
    {
        recScroll = std::max(0.0, recScroll - delta / 120.0 * 48.0);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
}

// ------------------------------------------------------------------
// 命令分发
// ------------------------------------------------------------------
void App::Command(int id)
{
    bool refreshAll = true;

    if (id >= L_ROW && id < L_ROW + 99)
    {
        auto it = rowMap.find(id);
        if (it != rowMap.end())
        {
            int idx = it->second;
            std::lock_guard<std::mutex> lk(st.mtx);
            if (idx >= 0 && idx < (int)st.todayRecords.size())
            {
                const auto& rec = st.todayRecords[idx];
                if (!rec.imagePath.empty() && FileExists(rec.imagePath))
                    ShellShowInExplorer(rec.imagePath);
                else
                    MessageBoxW(hwnd, L"该记录对应的图片不存在（可能未保存原图）。", L"提示", MB_ICONINFORMATION);
            }
        }
        return;
    }

    if (id >= C_STEP && id < C_STEP + 8)
    {
        int idx = (id - C_STEP) / 2;
        int delta = ((id - C_STEP) % 2 == 0) ? -1 : 1;
        int* targets[4] = { &st.cfg.minAreaPermille, &st.cfg.confThreshold, &st.cfg.maxObjects, &st.cfg.videoStride };
        int los[4] = { 1, 5, 1, 1 };
        int his[4] = { 40, 95, 30, 60 };
        if (idx >= 0 && idx < 4)
        {
            *targets[idx] = std::clamp(*targets[idx] + delta, los[idx], his[idx]);
            st.SaveParamSnapshot();
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (id >= S_STEP && id < S_STEP + 10)
    {
        int idx = (id - S_STEP) / 2;
        int delta = ((id - S_STEP) % 2 == 0) ? -1 : 1;
        int* targets[5] = { &st.cfg.minAreaPermille, &st.cfg.confThreshold, &st.cfg.maxObjects,
                            &st.cfg.videoStride, &st.cfg.maxImageSide };
        int los[5] = { 1, 5, 1, 1, 480 };
        int his[5] = { 40, 95, 30, 60, 2560 };
        if (idx >= 0 && idx < 5)
        {
            *targets[idx] = std::clamp(*targets[idx] + delta, los[idx], his[idx]);
            st.SaveParamSnapshot();
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    switch (id)
    {
    // ---------- 导航 ----------
    case NAV_DETECT:   page = PageId::Detect;   break;
    case NAV_LOGS:     page = PageId::Logs;     st.LogInfo(L"切换到「日志与记录」页面"); break;
    case NAV_CHARTS:   page = PageId::Charts;   st.LogInfo(L"切换到「数据分析」页面"); break;
    case NAV_SETTINGS: page = PageId::Settings; st.LogInfo(L"切换到「参数配置」页面"); break;

    // ---------- 识别页 ----------
    case D_PICK_IMG: PickImage(); break;
    case D_PICK_VID: PickVideo(); break;
    case D_PLAY:
        if (vid.running)
        {
            vid.paused = !vid.paused;
            st.LogOp(vid.paused ? L"暂停视频识别" : L"继续播放视频");
        }
        break;
    case D_STOP_VID:
        if (vid.running)
        {
            StopVideo();
            st.LogOp(L"停止视频识别");
        }
        break;
    case D_ZOOM_IN:
        view.zoom = std::min(30.0, view.zoom * 1.25);
        break;
    case D_ZOOM_OUT:
        view.zoom = std::max(0.05, view.zoom / 1.25);
        break;
    case D_ROT_L:
        view.rot -= 15.0;
        st.LogOp(L"视图旋转 -15°");
        break;
    case D_ROT_R:
        view.rot += 15.0;
        st.LogOp(L"视图旋转 +15°");
        break;
    case D_RESET:
        ResetTransform();
        st.LogOp(L"视图缩放/旋转已复位");
        break;
    case D_LABELS:
        st.cfg.drawLabels = !st.cfg.drawLabels;
        st.SaveConfig();
        if (view.hasResult && !view.src.empty()) AnalyzeCurrent(false);
        break;
    case D_SAVE:
        if (vid.running)
        {
            std::lock_guard<std::mutex> lk(vid.mtx);
            if (!vid.lastRes.annotated.empty())
            {
                view.result = vid.lastRes;
                view.hasResult = true;
                view.sourceName = vid.name + L" @ " + Num(vid.posSec, 1) + L"s";
                SaveCurrent(L"frame");
            }
            else
            {
                st.LogWarn(L"当前帧还没有检测结果，请稍候再保存");
            }
        }
        else
        {
            SaveCurrent(L"img");
        }
        break;
    case D_OPEN_OUT:
        EnsureDir(st.TodayImageDir());
        ShellOpenPath(st.TodayImageDir());
        st.LogOp(L"打开输出目录：" + st.TodayImageDir());
        break;

    // ---------- 日志页 ----------
    case L_FILTER_ALL:  logFilter = 0; logScroll = 0; break;
    case L_FILTER_OP:   logFilter = 1; logScroll = 0; break;
    case L_FILTER_INFO: logFilter = 2; logScroll = 0; break;
    case L_FILTER_WARN: logFilter = 3; logScroll = 0; break;
    case L_FILTER_ERR:  logFilter = 4; logScroll = 0; break;
    case L_OPENLOG:
        EnsureDir(st.LogDir([] { SYSTEMTIME t{}; GetLocalTime(&t); return t; }()));
        ShellOpenPath(st.LogDir([] { SYSTEMTIME t{}; GetLocalTime(&t); return t; }()));
        st.LogOp(L"打开日志目录：" + st.LogDir([] { SYSTEMTIME t{}; GetLocalTime(&t); return t; }()));
        break;
    case L_OPENIMG:
        EnsureDir(st.TodayImageDir());
        ShellOpenPath(st.TodayImageDir());
        st.LogOp(L"打开图片目录：" + st.TodayImageDir());
        break;
    case L_REFRESH:
        st.LoadHistory();
        st.LogInfo(L"已从磁盘重新载入历史统计");
        break;
    case L_CLEARV:
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            st.logs.clear();
            logScroll = 0;
        }
        st.LogOp(L"日志视图已清空（磁盘日志文件保留）");
        break;
    case L_EXPORT:
        if (FileExists(st.TodayLogFile()))
            ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + st.TodayLogFile() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        else
            MessageBoxW(hwnd, L"今日暂无日志文件。", L"提示", MB_ICONINFORMATION);
        break;

    // ---------- 图表页 ----------
    case C_APPLY:
        st.SaveConfig();
        break;
    case C_RERUN:
        if (view.src.empty())
            MessageBoxW(hwnd, L"请先在识别页载入一张图片。", L"提示", MB_ICONINFORMATION);
        else
            AnalyzeCurrent(false);
        break;
    case C_CLEARSTATS:
        st.ClearStatsView();
        logScroll = recScroll = 0;
        st.LogOp(L"统计视图已清空（磁盘文件保留）");
        break;
    case C_OPENROOT:
        EnsureDir(st.cfg.rootDir);
        ShellOpenPath(st.cfg.rootDir);
        st.LogOp(L"打开数据根目录：" + st.cfg.rootDir);
        break;

    // ---------- 设置页 ----------
    case S_BROWSE_ROOT:
        {
            std::wstring dir = BrowseFolderW(hwnd, L"选择数据根目录");
            if (!dir.empty())
            {
                st.cfg.rootDir = dir;
                EnsureDir(st.cfg.rootDir);
                st.LogOp(L"数据根目录已设置为：" + dir);
            }
        }
        break;
    case S_BROWSE_LOG:
        {
            std::wstring dir = BrowseFolderW(hwnd, L"选择日志目录（使用所选文件夹名称作为子目录名）");
            if (!dir.empty())
            {
                st.cfg.logSub = LeafNameW(dir);
                st.LogOp(L"日志子目录已设置为：" + st.cfg.logSub);
            }
        }
        break;
    case S_BROWSE_IMG:
        {
            std::wstring dir = BrowseFolderW(hwnd, L"选择图片目录（使用所选文件夹名称作为子目录名）");
            if (!dir.empty())
            {
                st.cfg.imageSub = LeafNameW(dir);
                st.LogOp(L"图片子目录已设置为：" + st.cfg.imageSub);
            }
        }
        break;
    case S_OPEN_ROOT:
        EnsureDir(st.cfg.rootDir);
        ShellOpenPath(st.cfg.rootDir);
        break;
    case S_OPEN_LOGDIR:
        EnsureDir(st.LogDir([] { SYSTEMTIME t{}; GetLocalTime(&t); return t; }()));
        ShellOpenPath(st.LogDir([] { SYSTEMTIME t{}; GetLocalTime(&t); return t; }()));
        break;
    case S_OPEN_IMGDIR:
        EnsureDir(st.TodayImageDir());
        ShellOpenPath(st.TodayImageDir());
        break;
    case S_TOG_ORIG:  st.cfg.saveOriginal = !st.cfg.saveOriginal; break;
    case S_TOG_SEG:   st.cfg.saveSegments = !st.cfg.saveSegments; break;
    case S_TOG_AUTO:  st.cfg.autoSave = !st.cfg.autoSave; break;
    case S_TOG_LABEL: st.cfg.drawLabels = !st.cfg.drawLabels; break;
    case S_SAVE:
        st.SaveConfig();
        MessageBoxW(hwnd, L"配置已保存并立即生效。", L"提示", MB_ICONINFORMATION);
        break;
    case S_RELOAD:
        st.LoadConfig();
        st.LogInfo(L"已重新载入配置文件");
        break;
    case S_DEFAULT:
        {
            Config def;
            def.rootDir = st.cfg.rootDir;
            st.cfg = def;
            st.LogOp(L"参数已恢复默认值（数据根目录保持不变）");
        }
        break;

    default:
        refreshAll = false;
        break;
    }

    if (refreshAll) InvalidateRect(hwnd, nullptr, FALSE);
}

void App::Tick()
{
    // 支持命令行直接带一张图片启动：WindowsProject1.exe "D:\photo.jpg"
    if (!pendingImage.empty())
    {
        std::wstring p = pendingImage;
        pendingImage.clear();
        page = PageId::Detect;
        LoadImageFile(p);          // 内部会自动识别并归档
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    SYSTEMTIME now; GetLocalTime(&now);
    std::wstring clk = FmtDate(now) + L" " + FmtClock(now);
    bool clkChanged = (clk != lastClock);
    lastClock = clk;

    bool videoNew = false;
    {
        std::lock_guard<std::mutex> lk(vid.mtx);
        if (vid.dirty)
        {
            cv::Mat f = vid.latest;
            vid.dirty = false;
            if (!f.empty())
            {
                Gdiplus::Bitmap* nb = ui::BitmapFromMat(f);
                if (nb)
                {
                    if (vid.bmp) delete vid.bmp;
                    vid.bmp = nb;
                    videoNew = true;
                }
            }
        }
    }

    if (clkChanged)
        InvalidateRect(hwnd, nullptr, FALSE);
    else if (videoNew && page == PageId::Detect)
        InvalidateRect(hwnd, nullptr, FALSE);
    else if (page == PageId::Detect && vid.running)
        InvalidateRect(hwnd, nullptr, FALSE);
}

// ------------------------------------------------------------------
// 窗口过程
// ------------------------------------------------------------------
static LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    App& app = g_app;
    switch (message)
    {
    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hWnd, &ps);
            app.Paint(hdc, ps.rcPaint);
            EndPaint(hWnd, &ps);
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        InvalidateRect(hWnd, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO:
        {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            // 界面按 1520x960 设计画布等比缩放，最小尺寸取物理像素即可
            mmi->ptMinTrackSize.x = 980;
            mmi->ptMinTrackSize.y = 640;
        }
        return 0;

    case WM_MOUSEMOVE:
        {
            POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            app.OnMove(app.ToLogical(p));
        }
        return 0;

    case WM_LBUTTONDOWN:
        {
            SetFocus(hWnd);
            POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            app.OnClick(app.ToLogical(p));
        }
        return 0;

    case WM_LBUTTONUP:
        app.OnMouseUp();
        return 0;

    case WM_LBUTTONDBLCLK:
        {
            POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            app.OnDoubleClick(app.ToLogical(p));
        }
        return 0;

    case WM_RBUTTONDOWN:
        {
            POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            POINT lp = app.ToLogical(p);
            if (ui::PtIn(app.view.viewRc, lp) && app.view.bmp)
            {
                app.view.dragRot = true;
                app.view.dragStart = lp;
                app.view.rot0 = app.view.rot;
                SetCapture(hWnd);
            }
        }
        return 0;

    case WM_RBUTTONUP:
        if (app.view.dragRot)
        {
            app.view.dragRot = false;
            ReleaseCapture();
        }
        return 0;

    case WM_MOUSEWHEEL:
        {
            POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hWnd, &p);
            POINT lp = app.ToLogical(p);
            app.OnWheel(lp, GET_WHEEL_DELTA_WPARAM(wParam));
        }
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT)
        {
            if (app.view.dragPan) SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            else if (app.view.dragRot) SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            else if (app.hover) SetCursor(LoadCursorW(nullptr, IDC_HAND));
            else SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_TIMER:
        if (wParam == 1) app.Tick();
        return 0;

    case WM_DPICHANGED:
        {
            RECT* prc = (RECT*)lParam;
            SetWindowPos(hWnd, nullptr, prc->left, prc->top,
                         prc->right - prc->left, prc->bottom - prc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(hWnd, nullptr, TRUE);
        }
        return 0;

    case WM_DESTROY:
        KillTimer(hWnd, 1);
        app.Cleanup();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, message, wParam, lParam);
}

// ------------------------------------------------------------------
// 入口
// ------------------------------------------------------------------
int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                      _In_opt_ HINSTANCE hPrevInstance,
                      _In_ LPWSTR lpCmdLine,
                      _In_ int nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);

    // 命令行参数：可选的图片路径，用于“双击图片 / 命令行直接识别”
    if (lpCmdLine && lpCmdLine[0])
    {
        std::wstring p = lpCmdLine;
        if (p.size() >= 2 && p.front() == L'"' && p.back() == L'"')
            p = p.substr(1, p.size() - 2);
        g_app.pendingImage = p;
    }

    // 高 DPI 感知（按需动态调用，避免低版本系统缺失导出）
    {
        typedef BOOL(WINAPI* PFN_SetCtx)(DPI_AWARENESS_CONTEXT);
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto pfn = (PFN_SetCtx)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (pfn) pfn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    GdiplusStartupInput gdiInput;
    ULONG_PTR gdiToken = 0;
    GdiplusStartup(&gdiToken, &gdiInput, nullptr);
    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    g_app.Init(hInstance);

    WNDCLASSEXW wcex{};
    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wcex.lpfnWndProc = WndProc;
    wcex.hInstance = hInstance;
    wcex.hIcon = LoadIconW(hInstance, MAKEINTRESOURCE(IDI_WINDOWSPROJECT1));
    wcex.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcex.hbrBackground = nullptr;
    wcex.lpszClassName = kWndClass;
    wcex.hIconSm = LoadIconW(hInstance, MAKEINTRESOURCE(IDI_SMALL));
    if (!RegisterClassExW(&wcex))
        return 0;

    HWND hWnd = CreateWindowExW(0, kWndClass, kTitle, WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, 0, 1520, 960,
                                nullptr, nullptr, hInstance, nullptr);
    if (!hWnd)
    {
        GdiplusShutdown(gdiToken);
        if (SUCCEEDED(hrCom)) CoUninitialize();
        return 0;
    }

    g_app.hwnd = hWnd;

    ShowWindow(hWnd, SW_SHOWMAXIMIZED);
    UpdateWindow(hWnd);
    SetTimer(hWnd, 1, 50, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    GdiplusShutdown(gdiToken);
    if (SUCCEEDED(hrCom)) CoUninitialize();
    return (int)msg.wParam;
}
