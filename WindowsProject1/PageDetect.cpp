// =============================================================================
//  PageDetect.cpp  --  识别工作台页面
// -----------------------------------------------------------------------------
//  内容 :
//    · RunVideoLoop      : 视频后台线程，按 cfg.videoStride 抽帧检测并更新预览
//    · App::PickImage/PickVideo/LoadImageFile/AnalyzeCurrent/SaveCurrent
//    · App::StartVideo/StopVideo  : 视频线程生命周期与暂停控制
//    · App::FitView/ResetTransform/ClearGallery/BuildGallery : 视图与分割画廊
//    · App::PageDetect   : 页面排版与绘制（左：预览 + 工具条 + 分割画廊；右：统计 + 分析）
//  交互 : 滚轮缩放（以光标为锚点）、左键拖动平移、右键拖动旋转、双击复位。
//  落盘 : SaveCurrent 输出 <day>\images\*_detect.png、*_orig.png 与
//         <day>\segments\*_objNN_类别_置信度.png，并调用 AppendResult 记录 CSV。
// =============================================================================
#include "Pages.h"
#include <algorithm>
#include <cmath>

using namespace Gdiplus;

static std::wstring FileNameOnly(const std::wstring& p)
{
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? p : p.substr(pos + 1);
}

// 视频解码 + 逐帧检测线程
static void RunVideoLoop(App& app, cv::VideoCapture cap)
{
    cv::Mat frame;
    int idx = 0;
    int stride = std::max(1, app.st.cfg.videoStride);
    while (!app.vid.stopReq)
    {
        if (app.vid.paused) { Sleep(30); continue; }
        if (!cap.read(frame) || frame.empty()) break;
        ++idx;

        bool doDetect = (idx % stride == 1);
        cv::Mat show;
        if (doDetect)
        {
            DetectResult r = det::Analyze(frame, app.st.cfg);
            show = r.annotated;
            std::lock_guard<std::mutex> lk(app.vid.mtx);
            app.vid.lastObjects = (int)r.objects.size();
            app.vid.lastConf = r.overallConf;
            app.vid.detectCount++;
            app.vid.lastRes = r;
        }
        else
        {
            show = frame;
        }

        {
            std::lock_guard<std::mutex> lk(app.vid.mtx);
            app.vid.latest = show;
            app.vid.dirty = true;
            app.vid.frameIdx = idx;
            app.vid.posSec = idx / (app.vid.fps > 1.0 ? app.vid.fps : 25.0);
        }
    }
    app.vid.running = false;
    app.st.LogInfo(L"视频处理结束，共解码 " + std::to_wstring(idx) + L" 帧");
}

void App::FitView()
{
    Bitmap* b = vid.running ? vid.bmp : view.bmp;
    if (!b) { view.fitPending = false; return; }
    int w = b->GetWidth(), h = b->GetHeight();
    if (w <= 0 || h <= 0 || ui::W(view.viewRc) <= 8 || ui::H(view.viewRc) <= 8) return;
    view.zoom = std::min((double)(ui::W(view.viewRc) - 26) / w, (double)(ui::H(view.viewRc) - 26) / h);
    if (view.zoom <= 0) view.zoom = 1.0;
    view.panX = view.panY = 0;
    view.rot = 0;
    view.fitPending = false;
}

void App::ResetTransform()
{
    view.zoom = 1.0;
    view.rot = 0.0;
    view.panX = view.panY = 0.0;
    view.fitPending = true;
}

void App::ClearGallery()
{
    for (auto* b : gal) delete b;
    gal.clear();
    galTitle.clear();
    galSub.clear();
    galConf.clear();
    galPath.clear();
    galScroll = 0;
}

void App::BuildGallery(const DetectResult& r)
{
    ClearGallery();
    for (auto& o : r.objects)
    {
        gal.push_back(ui::BitmapFromMat(o.cutout));
        galTitle.push_back(L"#" + std::to_wstring(o.index) + L" " + o.category);
        galSub.push_back(o.subtype);
        galConf.push_back(o.confidence);
    }
}

void App::PickImage()
{
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"图片文件\0*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.tif;*.tiff\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = L"选择要识别的照片";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    LoadImageFile(file);
}

void App::PickVideo()
{
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"视频文件\0*.mp4;*.avi;*.mkv;*.mov;*.wmv;*.flv\0所有文件\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = L"选择要识别的视频";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    StartVideo(file);
}

void App::LoadImageFile(const std::wstring& path)
{
    cv::Mat img;
    if (!det::ReadImage(path, img) || img.empty())
    {
        st.LogErr(L"图片读取失败：" + path);
        MessageBoxW(hwnd, (L"无法读取图片：\n" + path).c_str(), L"提示", MB_ICONWARNING);
        return;
    }
    StopVideo();
    if (view.bmp) { delete view.bmp; view.bmp = nullptr; }
    view.src = img;
    view.sourceName = FileNameOnly(path);
    view.hasResult = false;
    view.savedPath.clear();
    ClearGallery();
    ResetTransform();
    st.LogOp(L"载入图片：" + path + L"（" + std::to_wstring(img.cols) + L"×" + std::to_wstring(img.rows) + L"）");
    AnalyzeCurrent();
}

void App::AnalyzeCurrent(bool archive)
{
    if (view.src.empty())
    {
        st.LogWarn(L"请先选择图片");
        return;
    }
    busy = true;
    SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    view.result = det::Analyze(view.src, st.cfg);
    view.hasResult = true;
    if (view.bmp) { delete view.bmp; view.bmp = nullptr; }
    view.bmp = ui::BitmapFromMat(view.result.annotated);
    BuildGallery(view.result);
    view.fitPending = true;
    view.savedPath.clear();

    st.LogOp(L"识别完成：" + view.sourceName + L"，目标 " +
             std::to_wstring(view.result.objects.size()) + L" 个，综合可信度 " + Percent(view.result.overallConf));
    if (!view.result.tips.empty()) st.LogInfo(L"分析建议：" + view.result.tips.front());

    if (archive && st.cfg.autoSave && view.result.ok) SaveCurrent(L"img");

    busy = false;
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    InvalidateRect(hwnd, nullptr, FALSE);
}

void App::SaveCurrent(const std::wstring& kind)
{
    if (!view.hasResult || view.result.annotated.empty())
    {
        st.LogWarn(L"当前没有可保存的识别结果");
        return;
    }
    SYSTEMTIME now; GetLocalTime(&now);
    EnsureDir(st.ImageDir(now));
    EnsureDir(st.SegDir(now));

    std::wstring stamp = FmtStamp(now);
    std::wstring base = stamp + L"_" + kind;
    std::wstring imgPath = JoinPath(st.ImageDir(now), base + L"_detect.png");

    if (!det::WriteImage(imgPath, view.result.annotated))
    {
        st.LogErr(L"处理结果写入失败：" + imgPath);
        return;
    }
    if (st.cfg.saveOriginal)
        det::WriteImage(JoinPath(st.ImageDir(now), base + L"_orig.png"), view.src);

    std::vector<ObjRow> rows;
    for (size_t i = 0; i < view.result.objects.size(); ++i)
    {
        auto& o = view.result.objects[i];
        ObjRow row;
        row.category = o.category;
        row.subtype = o.subtype;
        row.confidence = o.confidence;
        row.areaRatio = o.areaRatio;
        row.circularity = o.circularity;
        row.solidity = o.solidity;
        rows.push_back(row);

        if (st.cfg.saveSegments && !o.cutout.empty())
        {
            wchar_t name[320];
            swprintf_s(name, L"%s_obj%02d_%s_%d.png", base.c_str(), o.index,
                       o.category.c_str(), (int)std::lround(o.confidence * 100.0));
            det::WriteImage(JoinPath(st.SegDir(now), name), o.cutout);
        }
    }

    DetectRecord rec{};
    rec.ts = now;
    rec.source = view.sourceName.empty() ? L"未命名" : view.sourceName;
    rec.kind = (kind == L"frame") ? L"视频" : L"图片";
    rec.objects = (int)view.result.objects.size();
    rec.avgConf = view.result.overallConf;
    rec.imagePath = imgPath;

    st.AppendResult(rec, rows);
    st.SaveParamSnapshot();
    view.savedPath = imgPath;

    st.LogOp(L"已归档识别结果：" + imgPath + L"（目标 " + std::to_wstring(rows.size()) + L" 个）");

    if (st.cfg.saveSegments)
        st.LogInfo(L"分割小图已输出到：" + st.SegDir(now));
}

void App::StartVideo(const std::wstring& path)
{
    StopVideo();
    if (view.bmp) { delete view.bmp; view.bmp = nullptr; }
    view.hasResult = false;
    view.src.release();
    ClearGallery();

    cv::VideoCapture cap;
    std::wstring openPath = path;

    if (!cap.open(W2U8(openPath)))
    {
        // 中文路径兜底：复制到临时目录后打开
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        SYSTEMTIME now; GetLocalTime(&now);
        std::wstring tmpFile = JoinPath(tmp, L"gv_" + FmtStamp(now) + L".mp4");
        if (CopyFileW(path.c_str(), tmpFile.c_str(), FALSE) && cap.open(W2U8(tmpFile)))
        {
            vid.tempCopy = tmpFile;
            openPath = tmpFile;
        }
        else
        {
            st.LogErr(L"无法打开视频：" + path);
            MessageBoxW(hwnd, (L"无法打开视频（可能是编码不支持）：\n" + path).c_str(), L"提示", MB_ICONWARNING);
            return;
        }
    }

    double fps = cap.get(cv::CAP_PROP_FPS);
    double total = cap.get(cv::CAP_PROP_FRAME_COUNT);
    vid.fps = (fps > 1.0 && fps < 240.0) ? fps : 25.0;
    vid.durSec = total > 0 ? total / vid.fps : 0;
    vid.name = FileNameOnly(path);
    vid.openPath = openPath;
    vid.frameIdx = 0;
    vid.detectCount = 0;
    vid.posSec = 0;
    vid.paused = false;
    vid.stopReq = false;
    vid.running = true;

    view.sourceName = vid.name;
    view.fitPending = true;
    view.zoom = 1.0;
    view.rot = 0;
    view.panX = view.panY = 0;

    st.LogOp(L"开始播放并识别视频：" + path + L"（fps " + Num(vid.fps, 1) +
             L"，每 " + std::to_wstring(st.cfg.videoStride) + L" 帧检测一次）");

    vid.th = std::thread(RunVideoLoop, std::ref(*this), std::move(cap));
}

void App::StopVideo()
{
    if (vid.th.joinable())
    {
        vid.stopReq = true;
        vid.th.join();
    }
    vid.stopReq = false;
    vid.running = false;
    vid.paused = false;
    if (!vid.tempCopy.empty())
    {
        DeleteFileW(vid.tempCopy.c_str());
        vid.tempCopy.clear();
    }
    if (vid.bmp) { delete vid.bmp; vid.bmp = nullptr; }
}

// ------------------------------------------------------------------
// 页面绘制
// ------------------------------------------------------------------
void App::PageDetect(ui::Ctx& c, RECT r)
{
    const int sideW = 384;
    const int gap = 16;
    const int galH = 198;

    RECT viewerCard = ui::Rc(r.left, r.top, ui::W(r) - sideW - gap, ui::H(r) - galH - gap);
    RECT side = ui::Rc(viewerCard.right + gap, r.top, sideW, ui::H(viewerCard));
    RECT galCard = ui::Rc(r.left, viewerCard.bottom + gap, ui::W(r), galH);

    // ---------- 预览卡 ----------
    ui::Card(c, viewerCard, L"");
    ui::Text(c, L"识别预览", ui::Rc(viewerCard.left + 18, viewerCard.top + 13, 120, 22), 13.5f, ui::kText, 0, true, false, true);

    std::wstring srcLabel = view.sourceName.empty() ? L"未载入图片 / 视频" : view.sourceName;
    if (vid.running) srcLabel += L"（视频播放中）";
    ui::Text(c, srcLabel, ui::Rc(viewerCard.left + 130, viewerCard.top + 13, ui::W(viewerCard) - 150, 22),
             11.5f, ui::kMuted, 2, false, false, true);

    RECT vr = ui::Rc(viewerCard.left + 14, viewerCard.top + 44, ui::W(viewerCard) - 28, ui::H(viewerCard) - 44 - 54);
    view.viewRc = vr;
    ui::FillRound(c, vr, 10, ui::Col(255, 15, 22, 40));
    ui::StrokeRound(c, vr, 10, ui::Col(255, 30, 41, 59), 1.f);

    Bitmap* show = nullptr;
    if (vid.running && vid.bmp) show = vid.bmp;
    else if (view.bmp) show = view.bmp;

    if (show)
    {
        if (view.fitPending) FitView();
        ui::Clip(c, vr);
        ui::DrawMatView(c, show, vr, view.zoom, view.rot, view.panX, view.panY);
        ui::Unclip(c);
    }
    else
    {
        ui::Text(c, L"选择一张照片，或载入一段视频", ui::Rc(vr.left, vr.top + ui::H(vr) / 2 - 34, ui::W(vr), 26),
                 15.f, ui::Col(255, 148, 163, 184), 1, false, false, true);
        ui::Text(c, L"支持一次识别多个生活垃圾目标，并逐目标输出分割图与置信度",
                 ui::Rc(vr.left, vr.top + ui::H(vr) / 2 - 2, ui::W(vr), 22),
                 11.5f, ui::Col(255, 100, 116, 139), 1, false, false, true);
    }

    // 工具条
    RECT tb = ui::Rc(vr.left, vr.bottom + 11, ui::W(vr), 32);
    int bx = tb.left;
    struct { int id; const wchar_t* label; } tools[] = {
        { D_ZOOM_IN, L"放大" }, { D_ZOOM_OUT, L"缩小" }, { D_ROT_L, L"左旋" },
        { D_ROT_R, L"右旋" }, { D_RESET, L"复位" }
    };
    for (auto& t : tools)
    {
        ui::Button(c, t.id, ui::Rc(bx, tb.top, 58, 30), t.label, 0, show != nullptr);
        bx += 64;
    }
    ui::Button(c, D_LABELS, ui::Rc(bx, tb.top, 86, 30), st.cfg.drawLabels ? L"隐藏标注" : L"显示标注", 3, view.hasResult);
    ui::Text(c, L"滚轮缩放 · 左键拖动平移 · 右键拖动旋转 · 双击复位",
             ui::Rc(bx + 96, tb.top, tb.right - bx - 96, 30), 10.5f, ui::kMuted, 2, false, false, true);

    // ---------- 右侧控制卡 ----------
    ui::Card(c, side, L"");
    int x = side.left + 18;
    int w = ui::W(side) - 36;
    int y = side.top + 16;

    ui::Button(c, D_PICK_IMG, ui::Rc(x, y, (w - 10) / 2, 38), L"选择图片", 1);
    ui::Button(c, D_PICK_VID, ui::Rc(x + (w - 10) / 2 + 10, y, (w - 10) / 2, 38), L"选择视频", 0);
    y += 48;
    ui::Button(c, D_PLAY, ui::Rc(x, y, (w - 10) / 2, 34), vid.paused ? L"继续播放" : L"暂停", 0, vid.running);
    ui::Button(c, D_STOP_VID, ui::Rc(x + (w - 10) / 2 + 10, y, (w - 10) / 2, 34), L"停止视频", 2, vid.running);
    y += 44;

    // 状态信息
    auto infoRow = [&](const wchar_t* k, const std::wstring& v)
    {
        ui::Text(c, k, ui::Rc(x, y, 72, 20), 11.5f, ui::kMuted, 0, false, false, true);
        ui::Text(c, v, ui::Rc(x + 74, y, w - 74, 20), 11.5f, ui::kText, 0, false, false, true);
        y += 22;
    };

    if (vid.running)
    {
        double frac = vid.durSec > 0.1 ? vid.posSec / vid.durSec : 0;
        ui::Progress(c, ui::Rc(x, y + 4, w, 6), frac, ui::kAccent, ui::Col(255, 233, 237, 244));
        y += 16;
        wchar_t tbuf[128];
        swprintf_s(tbuf, L"%.1fs / %.1fs  ·  %.0f fps  ·  检测 %d 次",
                   vid.posSec, vid.durSec, vid.fps, vid.detectCount);
        ui::Text(c, tbuf, ui::Rc(x, y, w, 20), 10.5f, ui::kSub, 0, false, false, true);
        y += 22;
    }

    infoRow(L"分辨率", view.result.width > 0 ? (std::to_wstring(view.result.width) + L" × " + std::to_wstring(view.result.height)) : L"—");
    infoRow(L"阈值", std::to_wstring(st.cfg.confThreshold) + L"% / 最小面积 " + std::to_wstring(st.cfg.minAreaPermille) + L"‰");

    ui::HLine(c, y + 4, x, x + w, ui::kBorder, 1.f);
    y += 14;

    // 结果摘要
    int nObj = (int)view.result.objects.size();
    std::wstring big = std::to_wstring(nObj);
    ui::Text(c, big, ui::Rc(x, y, 90, 46), 32.f, ui::kText, 0, true, false, false);
    float bw = ui::TextW(c, big, 32.f, true);
    ui::Text(c, L"个目标", ui::Rc(x + (int)bw + 6, y + 20, 80, 22), 12.f, ui::kSub, 0, false, false, true);

    ui::Text(c, L"综合可信度", ui::Rc(x + w - 130, y + 4, 130, 18), 11.f, ui::kMuted, 2, false, false, true);
    ui::Text(c, view.hasResult ? Percent(view.result.overallConf) : L"—",
             ui::Rc(x + w - 130, y + 20, 130, 28), 19.f, ui::kAccent, 2, true, false, false);
    y += 54;

    ui::Progress(c, ui::Rc(x, y, w, 8), view.hasResult ? view.result.overallConf : 0, ui::kAccent, ui::Col(255, 233, 237, 244));
    y += 18;

    wchar_t sbuf[128];
    if (view.hasResult)
    {
        int high = 0;
        for (auto& o : view.result.objects) if (o.confidence * 100.0 >= st.cfg.confThreshold) high++;
        swprintf_s(sbuf, L"达到阈值 %d 个 · 待复核 %d 个 · 耗时 %.0f ms",
                   high, nObj - high, view.result.elapsedMs);
    }
    else swprintf_s(sbuf, L"尚未进行识别");
    ui::Text(c, sbuf, ui::Rc(x, y, w, 18), 10.5f, ui::kMuted, 0, false, false, true);
    y += 24;

    ui::HLine(c, y, x, x + w, ui::kBorder, 1.f);
    y += 12;

    ui::Text(c, L"准确率分析", ui::Rc(x, y, w, 20), 12.5f, ui::kText, 0, true, false, true);
    y += 24;

    int bottomButtons = side.bottom - 54;
    int textAreaH = std::max(40, bottomButtons - y - 8);
    std::wstring analysis = view.hasResult ? view.result.summary : L"载入图片后，这里会给出目标数量、置信度构成以及影响准确率的因素分析。";
    for (auto& tip : (view.hasResult ? view.result.tips : std::vector<std::wstring>{ L"提示：光照均匀、目标完整时置信度更高。" }))
        analysis += L"\n· " + tip;

    auto lines = ui::WrapLines(c, analysis, 11.5f, (float)w, textAreaH / 18);
    int ly = y;
    for (auto& line : lines)
    {
        ui::Text(c, line, ui::Rc(x, ly, w, 18), 11.5f,
                 line.rfind(L"·", 0) == 0 ? ui::kSub : ui::kSub, 0, false, false, true);
        ly += 18;
    }

    // 底部按钮
    ui::Button(c, D_SAVE, ui::Rc(x, bottomButtons, (w - 10) / 2, 36), L"保存结果", 1, view.hasResult);
    ui::Button(c, D_OPEN_OUT, ui::Rc(x + (w - 10) / 2 + 10, bottomButtons, (w - 10) / 2, 36), L"打开输出目录", 0);

    // ---------- 分割目标卡 ----------
    ui::Card(c, galCard, L"");
    ui::Text(c, L"分割目标（按面积排序）", ui::Rc(galCard.left + 18, galCard.top + 13, 220, 22), 13.5f, ui::kText, 0, true, false, true);
    ui::Text(c, L"每张抠图与置信度均已归档到当日 segments 目录",
             ui::Rc(galCard.left + 240, galCard.top + 13, ui::W(galCard) - 480, 22), 10.5f, ui::kMuted, 0, false, false, true);
    ui::Chip(c, ui::Rc(galCard.right - 96, galCard.top + 12, 78, 24), std::to_wstring(gal.size()) + L" 个",
             ui::kAccent, ui::Col(255, 236, 242, 255));

    RECT strip = ui::Rc(galCard.left + 14, galCard.top + 46, ui::W(galCard) - 28, ui::H(galCard) - 58);
    rcGal = strip;
    ui::Clip(c, strip);

    if (gal.empty())
    {
        ui::Text(c, L"识别完成后，这里会显示每个目标的抠图、类别与置信度",
                 ui::Rc(strip.left, strip.top, ui::W(strip), ui::H(strip)), 11.5f, ui::kMuted, 1, false, false, true);
    }
    else
    {
        const int tileW = 152, tileH = ui::H(strip) - 4, gapT = 12;
        double maxScroll = std::max(0.0, (double)(tileW + gapT) * gal.size() - ui::W(strip));
        galScroll = std::min(galScroll, maxScroll);
        int tx = strip.left - (int)galScroll;
        for (size_t i = 0; i < gal.size(); ++i, tx += tileW + gapT)
        {
            RECT tile = ui::Rc(tx, strip.top, tileW, tileH);
            if (tile.right < strip.left - 4 || tile.left > strip.right + 4) continue;
            ui::FillRound(c, tile, 9, ui::Col(255, 247, 249, 252));
            ui::StrokeRound(c, tile, 9, ui::kBorder, 1.f);

            RECT imgBox = ui::Rc(tile.left + 5, tile.top + 5, tileW - 10, tileH - 54);
            ui::FillRound(c, imgBox, 7, ui::Col(255, 17, 24, 39));
            Bitmap* b = gal[i];
            if (b)
            {
                double z = std::min((double)(ui::W(imgBox) - 8) / b->GetWidth(), (double)(ui::H(imgBox) - 8) / b->GetHeight());
                ui::Clip(c, imgBox);
                ui::DrawMatView(c, b, imgBox, z, 0, 0, 0);
                ui::Unclip(c);
            }

            int ci = det::CatIndexFromName(galTitle[i]);
            ui::FillRound(c, ui::Rc(tile.left + 10, tile.top + 10, 52, 18), 5, ui::kCat[ci]);
            wchar_t cbuf[32];
            swprintf_s(cbuf, L"%d%%", (int)std::lround(galConf[i] * 100.0));
            ui::Text(c, cbuf, ui::Rc(tile.left + 10, tile.top + 10, 52, 18), 10.f, ui::Col(255, 255, 255, 255), 1, true, false, true);

            ui::Text(c, galTitle[i], ui::Rc(tile.left + 9, tile.bottom - 44, tileW - 18, 18), 11.5f, ui::kText, 0, true, false, true);
            ui::Text(c, galSub[i], ui::Rc(tile.left + 9, tile.bottom - 26, tileW - 18, 16), 10.f, ui::kMuted, 0, false, false, true);
        }
    }
    ui::Unclip(c);
}
