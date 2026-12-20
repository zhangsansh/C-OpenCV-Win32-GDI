#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <thread>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include "AppState.h"
#include "Detector.h"
#include "Ui.h"

enum class PageId { Detect = 0, Logs, Charts, Settings };

// 控件 id
enum CtlId : int
{
    NAV_DETECT = 1, NAV_LOGS, NAV_CHARTS, NAV_SETTINGS,

    D_PICK_IMG = 100, D_PICK_VID, D_STOP_VID, D_PLAY, D_SAVE, D_OPEN_OUT,
    D_ZOOM_IN, D_ZOOM_OUT, D_ROT_L, D_ROT_R, D_RESET, D_LABELS,

    L_FILTER_ALL = 150, L_FILTER_OP, L_FILTER_INFO, L_FILTER_WARN, L_FILTER_ERR,
    L_OPENLOG, L_OPENIMG, L_REFRESH, L_CLEARV, L_EXPORT,
    L_ROW = 200,                       // 200..249 今日记录行

    C_STEP = 300,                      // 300..307 参数步进（8 个按钮）
    C_APPLY = 320, C_RERUN, C_CLEARSTATS, C_OPENROOT,

    S_ROOT = 400, S_BROWSE_ROOT, S_BROWSE_LOG, S_BROWSE_IMG, S_OPEN_ROOT,
    S_STEP = 420,                      // 420..429
    S_TOG_ORIG = 440, S_TOG_SEG, S_TOG_AUTO, S_TOG_LABEL,
    S_SAVE = 450, S_DEFAULT, S_RELOAD, S_OPEN_LOGDIR, S_OPEN_IMGDIR
};

struct DetectView
{
    cv::Mat      src;                 // 原始 BGR
    DetectResult result;
    std::wstring sourceName;
    Gdiplus::Bitmap* bmp = nullptr;   // 叠加图（有结果时）或原图
    bool  hasResult = false;
    double zoom = 1.0, rot = 0.0;
    double panX = 0.0, panY = 0.0;
    bool  fitPending = true;
    bool  dragPan = false, dragRot = false;
    POINT dragStart{};
    double panX0 = 0, panY0 = 0, rot0 = 0;
    RECT  viewRc{};
    std::wstring savedPath;
};

struct VideoState
{
    std::thread th;
    std::atomic<bool> stopReq{ false };
    std::atomic<bool> running{ false };
    std::atomic<bool> paused{ false };
    std::mutex mtx;
    cv::Mat latest;            // 带标注的 BGR 帧
    DetectResult lastRes;      // 最近一次检测结果（用于保存当前帧）
    bool dirty = false;
    Gdiplus::Bitmap* bmp = nullptr;
    std::wstring name;
    std::wstring openPath;     // 实际打开路径（可能是临时副本）
    std::wstring tempCopy;
    int frameIdx = 0;
    int detectCount = 0;
    double fps = 0, posSec = 0, durSec = 0;
    double lastConf = 0;
    int lastObjects = 0;
};

struct App
{
    HINSTANCE inst = nullptr;
    HWND hwnd = nullptr;
    AppState st;
    PageId page = PageId::Detect;

    std::vector<std::pair<int, RECT>> hits;
    POINT mouse{ -99999, -99999 };
    int hover = 0;
    float dpiScale = 1.f;
    float fitOffX = 0.f, fitOffY = 0.f;   // 画布在客户区的居中偏移（物理像素）

    // 物理像素 -> 逻辑坐标（考虑缩放与居中偏移）
    POINT ToLogical(POINT p) const
    {
        float k = dpiScale > 0.f ? dpiScale : 1.f;
        POINT q{ (LONG)((p.x - fitOffX) / k), (LONG)((p.y - fitOffY) / k) };
        return q;
    }

    DetectView view;
    VideoState vid;

    int logFilter = 0;            // 0 全部 1 操作 2 信息 3 警告 4 错误
    double logScroll = 0, recScroll = 0, galScroll = 0;
    RECT rcLogs{}, rcRecs{}, rcGal{};
    std::map<int, int> rowMap;    // 记录行 id -> todayRecords 下标

    std::vector<Gdiplus::Bitmap*> gal;
    std::vector<std::wstring> galTitle, galSub;
    std::vector<double> galConf;
    std::vector<std::wstring> galPath;

    bool  busy = false;
    std::wstring lastClock;
    std::wstring pendingImage;    // 命令行启动时指定的图片，首帧后自动识别

    void Init(HINSTANCE hInstance);
    void Paint(HDC hdc, RECT rc);
    void Layout(RECT& content);
    void PaintHeader(ui::Ctx& c, RECT r);
    void PaintNav(ui::Ctx& c, RECT r);

    void PageDetect(ui::Ctx& c, RECT r);
    void PageLogs(ui::Ctx& c, RECT r);
    void PageCharts(ui::Ctx& c, RECT r);
    void PageSettings(ui::Ctx& c, RECT r);

    int  HitTest(POINT p);
    void OnClick(POINT p);
    void OnDoubleClick(POINT p);
    void OnMove(POINT p);
    void OnWheel(POINT p, short delta);
    void OnMouseUp();
    void Command(int id);
    void Tick();

    void PickImage();
    void PickVideo();
    void LoadImageFile(const std::wstring& path);
    void AnalyzeCurrent(bool archive = true);
    void ClearGallery();
    void BuildGallery(const DetectResult& r);
    void SaveCurrent(const std::wstring& kind);
    void StartVideo(const std::wstring& path);
    void StopVideo();
    void FitView();
    void ResetTransform();
    void Cleanup();

    // 页面辅助
    void ChartBarsData(std::vector<std::pair<std::wstring, double>>& out);
    void ChartTrendData(std::vector<std::pair<std::wstring, double>>& out);
    void ChartHistoData(std::vector<int>& bins);
    void ChartDonutData(std::vector<std::pair<std::wstring, double>>& out);
};

extern App g_app;

// 文件夹选择与路径名工具（实现见 PageSettings.cpp）
std::wstring BrowseFolderW(HWND owner, const wchar_t* title);
std::wstring LeafNameW(const std::wstring& path);
