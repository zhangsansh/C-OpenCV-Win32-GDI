// =============================================================================
//  PageSettings.cpp  --  参数配置页面 + 文件夹选择工具
// -----------------------------------------------------------------------------
//  内容 :
//    · BrowseFolderW / LeafNameW : IFileDialog 文件夹选择与路径末段提取
//    · App::PageSettings : 三张卡片
//        ① 存储路径：数据根目录（可浏览选择）、日志子目录、图片子目录 + 目录结构预览
//        ② 保存行为：保存原图 / 保存分割图 / 识别后自动归档 / 叠加中文标签
//        ③ 识别参数：最小面积千分比 / 置信度阈值 / 最大目标数 / 视频抽帧间隔 / 处理分辨率上限
//    · 底部操作：保存配置 / 重新载入 / 恢复默认 / 打开数据目录
//  布局 : 设计画布 1520×960，左列 leftW=470，cardH1=422、cardH2=244（已修重叠）。
// =============================================================================
#include "Pages.h"
#include <shlobj.h>
#include <objbase.h>
#include <algorithm>

using namespace Gdiplus;

std::wstring BrowseFolderW(HWND owner, const wchar_t* title)
{
    wchar_t disp[MAX_PATH] = {};
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_USENEWUI;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return L"";
    SHGetPathFromIDListW(pidl, disp);
    CoTaskMemFree(pidl);
    return disp;
}

std::wstring LeafNameW(const std::wstring& p)
{
    std::wstring s = p;
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? s : s.substr(pos + 1);
}

void App::PageSettings(ui::Ctx& c, RECT r)
{
    const int leftW = 470;
    const int gap = 16;
    const int cardH1 = 422;
    const int cardH2 = 244;

    RECT storage = ui::Rc(r.left, r.top, leftW, cardH1);
    RECT behavior = ui::Rc(r.left, storage.bottom + gap, leftW, cardH2);

    int rx = storage.right + gap;
    int rw = r.right - rx;
    RECT params = ui::Rc(rx, r.top, rw, cardH1);
    RECT actions = ui::Rc(rx, params.bottom + gap, rw, cardH2);

    // ---------------- 存储设置 ----------------
    ui::Card(c, storage, L"存储与归档");
    int x = storage.left + 18;
    int w = ui::W(storage) - 36;
    int y = storage.top + 46;

    auto rowLabel = [&](const wchar_t* t, int yy)
    {
        ui::Text(c, t, ui::Rc(x, yy, 108, 34), 12.f, ui::kSub, 0, false, false, true);
    };

    // 根目录
    rowLabel(L"数据根目录", y);
    RECT rootBox = ui::Rc(x + 112, y, w - 112 - 86, 34);
    ui::FillRound(c, rootBox, 8, ui::Col(255, 249, 250, 253));
    ui::StrokeRound(c, rootBox, 8, ui::kBorder, 1.f);
    ui::Text(c, st.cfg.rootDir, ui::Inset(rootBox, 10, 0), 11.5f, ui::kText, 0, false, false, true);
    ui::Button(c, S_BROWSE_ROOT, ui::Rc(rootBox.right + 8, y, 78, 34), L"浏览…", 0);
    y += 44;

    rowLabel(L"日志子目录", y);
    RECT logBox = ui::Rc(x + 112, y, w - 112 - 86, 34);
    ui::FillRound(c, logBox, 8, ui::Col(255, 249, 250, 253));
    ui::StrokeRound(c, logBox, 8, ui::kBorder, 1.f);
    ui::Text(c, st.cfg.logSub, ui::Inset(logBox, 10, 0), 11.5f, ui::kText, 0, false, false, true);
    ui::Button(c, S_BROWSE_LOG, ui::Rc(logBox.right + 8, y, 78, 34), L"选择…", 0);
    y += 44;

    rowLabel(L"图片子目录", y);
    RECT imgBox = ui::Rc(x + 112, y, w - 112 - 86, 34);
    ui::FillRound(c, imgBox, 8, ui::Col(255, 249, 250, 253));
    ui::StrokeRound(c, imgBox, 8, ui::kBorder, 1.f);
    ui::Text(c, st.cfg.imageSub, ui::Inset(imgBox, 10, 0), 11.5f, ui::kText, 0, false, false, true);
    ui::Button(c, S_BROWSE_IMG, ui::Rc(imgBox.right + 8, y, 78, 34), L"选择…", 0);
    y += 48;

    ui::HLine(c, y, x, x + w, ui::kBorder, 1.f);
    y += 12;

    ui::Text(c, L"当日目录结构", ui::Rc(x, y, 140, 20), 11.5f, ui::kMuted, 0, true, false, true);
    y += 22;

    SYSTEMTIME now; GetLocalTime(&now);
    std::wstring dayDir = st.DayDir(now);
    std::vector<std::wstring> structure = {
        dayDir,
        L"  ├─ " + st.cfg.imageSub + L"\\   （检测后的图片、原图）",
        L"  ├─ segments\\   （每个目标的抠图）",
        L"  ├─ " + st.cfg.logSub + L"\\operations.log   （操作日志）",
        L"  ├─ params\\params.ini   （参数快照）",
        L"  └─ records.csv / objects.csv   （持久化统计）"
    };
    for (auto& s : structure)
    {
        ui::Text(c, s, ui::Rc(x, y, w, 18), 10.5f, ui::kSub, 0, false, false, true);
        y += 18;
    }

    ui::Button(c, S_OPEN_ROOT, ui::Rc(x, storage.bottom - 50, 130, 34), L"打开根目录", 0);
    ui::Text(c, L"所有日志、参数、识别图片均按日期自动归档并持久保存",
             ui::Rc(x + 142, storage.bottom - 50, w - 142, 34), 10.5f, ui::kMuted, 0, false, false, true);

    // ---------------- 保存行为 ----------------
    ui::Card(c, behavior, L"保存行为");
    x = behavior.left + 18;
    w = ui::W(behavior) - 36;
    y = behavior.top + 48;

    ui::Toggle(c, S_TOG_ORIG, ui::Rc(x, y, w, 30), L"保存原始图片（*_orig.png）", st.cfg.saveOriginal);
    y += 40;
    ui::Toggle(c, S_TOG_SEG, ui::Rc(x, y, w, 30), L"保存每个目标的分割图到 segments 目录", st.cfg.saveSegments);
    y += 40;
    ui::Toggle(c, S_TOG_AUTO, ui::Rc(x, y, w, 30), L"识别完成后自动归档（写入 CSV 与统计）", st.cfg.autoSave);
    y += 40;
    ui::Toggle(c, S_TOG_LABEL, ui::Rc(x, y, w, 30), L"在结果图上绘制中文分类标签", st.cfg.drawLabels);
    y += 40;

    ui::Text(c, L"提示：关闭自动归档后，可在识别页手动点击「保存结果」。",
             ui::Rc(x, behavior.bottom - 30, w, 20), 10.5f, ui::kMuted, 0, false, false, true);

    // ---------------- 识别参数 ----------------
    ui::Card(c, params, L"识别参数");
    x = params.left + 18;
    w = ui::W(params) - 36;
    y = params.top + 48;

    ui::Stepper(c, S_STEP + 0, S_STEP + 1, ui::Rc(x, y, w, 54), L"最小目标面积占比（千分比）", st.cfg.minAreaPermille, 1, 40, L"‰");
    y += 54;
    ui::Stepper(c, S_STEP + 2, S_STEP + 3, ui::Rc(x, y, w, 54), L"置信度阈值", st.cfg.confThreshold, 5, 95, L"%");
    y += 54;
    ui::Stepper(c, S_STEP + 4, S_STEP + 5, ui::Rc(x, y, w, 54), L"单张图片最多输出目标数", st.cfg.maxObjects, 1, 30, L" 个");
    y += 54;
    ui::Stepper(c, S_STEP + 6, S_STEP + 7, ui::Rc(x, y, w, 54), L"视频检测间隔", st.cfg.videoStride, 1, 60, L" 帧");
    y += 54;
    ui::Stepper(c, S_STEP + 8, S_STEP + 9, ui::Rc(x, y, w, 54), L"处理分辨率上限（长边）", st.cfg.maxImageSide, 480, 2560, L" px");

    // ---------------- 操作 ----------------
    ui::Card(c, actions, L"配置操作");
    x = actions.left + 18;
    w = ui::W(actions) - 36;
    y = actions.top + 48;

    ui::Button(c, S_SAVE, ui::Rc(x, y, w, 38), L"保存配置并立即生效", 1);
    y += 46;
    int halfW = (w - 10) / 2;
    ui::Button(c, S_RELOAD, ui::Rc(x, y, halfW, 34), L"重新载入配置", 0);
    ui::Button(c, S_DEFAULT, ui::Rc(x + halfW + 10, y, halfW, 34), L"恢复默认参数", 2);
    y += 44;
    ui::Button(c, S_OPEN_LOGDIR, ui::Rc(x, y, halfW, 34), L"打开日志目录", 0);
    ui::Button(c, S_OPEN_IMGDIR, ui::Rc(x + halfW + 10, y, halfW, 34), L"打开图片目录", 0);

    ui::Text(c, L"配置文件：" + st.iniPath, ui::Rc(x, actions.bottom - 30, w, 20),
             10.5f, ui::kMuted, 0, false, false, true);
}
