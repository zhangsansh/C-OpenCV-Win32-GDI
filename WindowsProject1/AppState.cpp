// =============================================================================
//  AppState.cpp  --  配置 / 日志 / 记录 / 统计 / 持久化 的实现
// -----------------------------------------------------------------------------
//  内容 :
//    1) 编码与路径工具：W2U8 / U82W / JoinPath / EnsureDir / ExeDir 等
//    2) 时间格式化：FmtDate(yyyy-MM-dd) / FmtClock(HH:mm:ss) / FmtStamp(yyyyMMdd_HHmmss_mmm)
//    3) ini 读写：ReadIni / WriteIni（UTF-8，手写实现，不依赖第三方库）
//    4) CSV 工具：CsvEscape / ParseCsv（支持引号转义，供 LoadHistory 读回历史）
//    5) AppState::Init/LoadConfig/SaveConfig/SaveParamSnapshot
//    6) AppState::Log -> 追加 <day>\logs\operations.log（UTF-8 BOM，字段以 " | " 分隔）
//    7) AppState::AppendResult -> 追加 records.csv / objects.csv 并增量更新统计
//    8) AppState::LoadHistory -> 扫描全部日期目录重建图表统计
//  重要 : 所有文件流均使用宽字符路径 path.c_str()，避免中文目录/文件名走 ANSI 代码页导致乱码。
// =============================================================================
#include "AppState.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cwchar>

AppState g_state;

// ------------------------------------------------------------------
// 字符串 / 路径工具
// ------------------------------------------------------------------
std::string W2U8(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring U82W(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b)
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    std::wstring r = a;
    if (r.back() != L'\\' && r.back() != L'/') r += L'\\';
    std::wstring bb = b;
    while (!bb.empty() && (bb.front() == L'\\' || bb.front() == L'/')) bb.erase(bb.begin());
    return r + bb;
}

bool DirExists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool EnsureDir(const std::wstring& path)
{
    if (path.empty()) return false;
    std::wstring p = path;
    for (auto& ch : p) if (ch == L'/') ch = L'\\';
    size_t start = (p.size() >= 2 && p[1] == L':') ? 3 : 1;
    for (size_t i = start; i <= p.size(); ++i)
    {
        if (i == p.size() || p[i] == L'\\')
        {
            std::wstring sub = p.substr(0, i);
            if (!sub.empty()) CreateDirectoryW(sub.c_str(), nullptr);
        }
    }
    return DirExists(p);
}

std::wstring FmtDate(const SYSTEMTIME& t)
{
    wchar_t b[64];
    swprintf_s(b, L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
    return b;
}

std::wstring FmtClock(const SYSTEMTIME& t)
{
    wchar_t b[64];
    swprintf_s(b, L"%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
    return b;
}

std::wstring FmtStamp(const SYSTEMTIME& t)
{
    wchar_t b[80];
    swprintf_s(b, L"%04d%02d%02d_%02d%02d%02d_%03d",
               t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return b;
}

std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring s = buf;
    size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : s.substr(0, pos);
}

std::wstring Num(double v, int decimals)
{
    wchar_t b[64];
    swprintf_s(b, L"%.*f", decimals, v);
    return b;
}

std::wstring Percent(double v01)
{
    wchar_t b[32];
    swprintf_s(b, L"%.0f%%", v01 * 100.0);
    return b;
}

// ------------------------------------------------------------------
// 简易 INI（UTF-8，key=value）
// ------------------------------------------------------------------
namespace
{
    std::map<std::wstring, std::wstring> ReadIni(const std::wstring& path)
    {
        std::map<std::wstring, std::wstring> kv;
        std::ifstream f(path.c_str(), std::ios::binary);
        if (!f) return kv;
        std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (all.size() >= 3 && (unsigned char)all[0] == 0xEF) all.erase(0, 3);
        std::wstring content = U82W(all);
        std::wistringstream ss(content);
        std::wstring line;
        while (std::getline(ss, line))
        {
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            if (line.empty() || line[0] == L'#' || line[0] == L';') continue;
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring k = line.substr(0, eq);
            std::wstring v = line.substr(eq + 1);
            while (!k.empty() && (k.back() == L' ')) k.pop_back();
            while (!v.empty() && (v.front() == L' ')) v.erase(v.begin());
            kv[k] = v;
        }
        return kv;
    }

    void WriteIni(const std::wstring& path, const std::vector<std::pair<std::wstring, std::wstring>>& items,
                  const std::wstring& header)
    {
        std::string out = "\xEF\xBB\xBF";
        out += W2U8(header) + "\n";
        for (auto& p : items) out += W2U8(p.first) + "=" + W2U8(p.second) + "\n";
        std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
        if (f) f.write(out.data(), (std::streamsize)out.size());
    }

    std::wstring CsvEscape(const std::wstring& s)
    {
        if (s.find_first_of(L",\"\r\n") == std::wstring::npos) return s;
        std::wstring r = L"\"";
        for (wchar_t c : s)
        {
            if (c == L'"') r += L"\"\"";
            else r += c;
        }
        r += L"\"";
        return r;
    }

    std::vector<std::vector<std::wstring>> ParseCsv(const std::wstring& content)
    {
        std::vector<std::vector<std::wstring>> rows;
        std::vector<std::wstring> row;
        std::wstring field;
        bool inQuote = false;
        for (size_t i = 0; i < content.size(); ++i)
        {
            wchar_t ch = content[i];
            if (inQuote)
            {
                if (ch == L'"')
                {
                    if (i + 1 < content.size() && content[i + 1] == L'"') { field += L'"'; ++i; }
                    else inQuote = false;
                }
                else field += ch;
            }
            else
            {
                if (ch == L'"') inQuote = true;
                else if (ch == L',') { row.push_back(field); field.clear(); }
                else if (ch == L'\n')
                {
                    if (!field.empty() || !row.empty()) { row.push_back(field); rows.push_back(row); }
                    row.clear(); field.clear();
                }
                else if (ch == L'\r') { }
                else field += ch;
            }
        }
        if (!field.empty() || !row.empty()) { row.push_back(field); rows.push_back(row); }
        return rows;
    }

    std::wstring ReadWhole(const std::wstring& path)
    {
        std::ifstream f(path.c_str(), std::ios::binary);
        if (!f) return {};
        std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (all.size() >= 3 && (unsigned char)all[0] == 0xEF) all.erase(0, 3);
        return U82W(all);
    }

    std::wstring TodayStr()
    {
        SYSTEMTIME t; GetLocalTime(&t);
        return FmtDate(t);
    }
}

// ------------------------------------------------------------------
// AppState
// ------------------------------------------------------------------
void AppState::Init(HINSTANCE inst)
{
    UNREFERENCED_PARAMETER(inst);
    exePathDir = ExeDir();
    iniPath = JoinPath(exePathDir, L"garbage_config.ini");

    cfg.rootDir = JoinPath(exePathDir, L"GarbageData");
    LoadConfig();

    EnsureDir(cfg.rootDir);
    SYSTEMTIME now; GetLocalTime(&now);
    EnsureDir(LogDir(now));
    EnsureDir(ImageDir(now));
    EnsureDir(SegDir(now));
    EnsureDir(ParamDir(now));

    LoadHistory();
    SaveParamSnapshot();

    Log(LogLevel::Info, L"程序启动，数据根目录：" + cfg.rootDir);
    Log(LogLevel::Info, L"配置已载入：" + iniPath);
}

void AppState::LoadConfig()
{
    auto kv = ReadIni(iniPath);
    auto getW = [&](const wchar_t* k, std::wstring& v) { auto it = kv.find(k); if (it != kv.end() && !it->second.empty()) v = it->second; };
    auto getI = [&](const wchar_t* k, int& v) { auto it = kv.find(k); if (it != kv.end()) { try { v = std::stoi(it->second); } catch (...) {} } };
    auto getB = [&](const wchar_t* k, bool& v) { auto it = kv.find(k); if (it != kv.end()) v = (it->second == L"1" || it->second == L"true"); };

    getW(L"rootDir", cfg.rootDir);
    getW(L"logSub", cfg.logSub);
    getW(L"imageSub", cfg.imageSub);
    getI(L"minAreaPermille", cfg.minAreaPermille);
    getI(L"confThreshold", cfg.confThreshold);
    getI(L"maxObjects", cfg.maxObjects);
    getI(L"videoStride", cfg.videoStride);
    getI(L"maxImageSide", cfg.maxImageSide);
    getB(L"saveOriginal", cfg.saveOriginal);
    getB(L"saveSegments", cfg.saveSegments);
    getB(L"autoSave", cfg.autoSave);
    getB(L"drawLabels", cfg.drawLabels);

    if (cfg.logSub.empty()) cfg.logSub = L"logs";
    if (cfg.imageSub.empty()) cfg.imageSub = L"images";
    cfg.minAreaPermille = std::clamp(cfg.minAreaPermille, 1, 60);
    cfg.confThreshold = std::clamp(cfg.confThreshold, 5, 95);
    cfg.maxObjects = std::clamp(cfg.maxObjects, 1, 40);
    cfg.videoStride = std::clamp(cfg.videoStride, 1, 120);
    cfg.maxImageSide = std::clamp(cfg.maxImageSide, 480, 2560);
}

void AppState::SaveConfig()
{
    WriteIni(iniPath,
        {
            { L"rootDir", cfg.rootDir },
            { L"logSub", cfg.logSub },
            { L"imageSub", cfg.imageSub },
            { L"minAreaPermille", std::to_wstring(cfg.minAreaPermille) },
            { L"confThreshold", std::to_wstring(cfg.confThreshold) },
            { L"maxObjects", std::to_wstring(cfg.maxObjects) },
            { L"videoStride", std::to_wstring(cfg.videoStride) },
            { L"maxImageSide", std::to_wstring(cfg.maxImageSide) },
            { L"saveOriginal", cfg.saveOriginal ? L"1" : L"0" },
            { L"saveSegments", cfg.saveSegments ? L"1" : L"0" },
            { L"autoSave", cfg.autoSave ? L"1" : L"0" },
            { L"drawLabels", cfg.drawLabels ? L"1" : L"0" },
        },
        L"# 生活垃圾分类可视化系统 配置文件（UTF-8）");
    SaveParamSnapshot();
    Log(LogLevel::Op, L"配置已保存：" + iniPath);
}

void AppState::SaveParamSnapshot()
{
    SYSTEMTIME now; GetLocalTime(&now);
    std::wstring dir = ParamDir(now);
    EnsureDir(dir);
    WriteIni(JoinPath(dir, L"params.ini"),
        {
            { L"time", FmtDate(now) + L" " + FmtClock(now) },
            { L"rootDir", cfg.rootDir },
            { L"minAreaPermille", std::to_wstring(cfg.minAreaPermille) },
            { L"confThreshold", std::to_wstring(cfg.confThreshold) },
            { L"maxObjects", std::to_wstring(cfg.maxObjects) },
            { L"videoStride", std::to_wstring(cfg.videoStride) },
            { L"maxImageSide", std::to_wstring(cfg.maxImageSide) },
            { L"saveOriginal", cfg.saveOriginal ? L"1" : L"0" },
            { L"saveSegments", cfg.saveSegments ? L"1" : L"0" },
            { L"autoSave", cfg.autoSave ? L"1" : L"0" },
            { L"drawLabels", cfg.drawLabels ? L"1" : L"0" },
        },
        L"# 当日生效参数快照");
}

void AppState::Log(LogLevel lv, const std::wstring& msg)
{
    SYSTEMTIME now; GetLocalTime(&now);
    LogEntry e{ now, lv, msg };
    {
        std::lock_guard<std::mutex> lk(mtx);
        logs.push_back(e);
        while (logs.size() > 800) logs.pop_front();
    }

    std::wstring dir = LogDir(now);
    EnsureDir(dir);
    AppendCsvRow(JoinPath(dir, L"operations.log"),
                 { FmtClock(now), lv == LogLevel::Op ? L"操作" : lv == LogLevel::Warn ? L"警告" :
                                  lv == LogLevel::Error ? L"错误" : L"信息", msg });
}

void AppState::AppendCsvRow(const std::wstring& path, const std::vector<std::wstring>& fields)
{
    if (path.find(L".log") != std::wstring::npos)
    {
        // 日志文件用 " | " 分隔，便于直接阅读
        std::wstring line;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            if (i) line += L" | ";
            line += fields[i];
        }
        line += L"\n";
        bool needHeader = !FileExists(path);
        std::ofstream f(path.c_str(), std::ios::binary | std::ios::app);
        if (!f) return;
        if (needHeader) f.write("\xEF\xBB\xBF", 3);
        std::string u8 = W2U8(line);
        f.write(u8.data(), (std::streamsize)u8.size());
        return;
    }

    bool needHeader = !FileExists(path);
    std::string out;
    if (needHeader) out = "\xEF\xBB\xBF";
    if (needHeader)
    {
        // 由调用者在第一行自行写入表头（通过传入 8 个字段时无法判断），这里统一交给 AppendResult 处理
    }
    for (size_t i = 0; i < fields.size(); ++i)
    {
        if (i) out += ",";
        out += W2U8(CsvEscape(fields[i]));
    }
    out += "\n";
    std::ofstream f(path.c_str(), std::ios::binary | std::ios::app);
    if (!f) return;
    f.write(out.data(), (std::streamsize)out.size());
}

std::wstring AppState::DayDir(const SYSTEMTIME& t) const { return JoinPath(cfg.rootDir, FmtDate(t)); }
std::wstring AppState::TodayDir() const { SYSTEMTIME t; GetLocalTime(&t); return DayDir(t); }
std::wstring AppState::LogDir(const SYSTEMTIME& t) const { return JoinPath(DayDir(t), cfg.logSub); }
std::wstring AppState::ImageDir(const SYSTEMTIME& t) const { return JoinPath(DayDir(t), cfg.imageSub); }
std::wstring AppState::SegDir(const SYSTEMTIME& t) const { return JoinPath(DayDir(t), L"segments"); }
std::wstring AppState::ParamDir(const SYSTEMTIME& t) const { return JoinPath(DayDir(t), L"params"); }
std::wstring AppState::TodayLogFile() const { SYSTEMTIME t; GetLocalTime(&t); return JoinPath(LogDir(t), L"operations.log"); }
std::wstring AppState::TodayImageDir() const { SYSTEMTIME t; GetLocalTime(&t); return ImageDir(t); }
std::wstring AppState::TodaySegDir() const { SYSTEMTIME t; GetLocalTime(&t); return SegDir(t); }

void AppState::LoadHistory()
{
    std::lock_guard<std::mutex> lk(mtx);
    stats = Stats{};

    std::wstring pattern = JoinPath(cfg.rootDir, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    std::vector<std::wstring> days;
    do
    {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.')
        {
            std::wstring name = fd.cFileName;
            // 形如 2026-12-20
            if (name.size() == 10 && name[4] == L'-' && name[7] == L'-')
                days.push_back(name);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    std::wstring today = TodayStr();
    for (auto& day : days)
    {
        std::wstring dayDir = JoinPath(cfg.rootDir, day);
        std::wstring objCsv = JoinPath(dayDir, L"objects.csv");
        auto rows = ParseCsv(ReadWhole(objCsv));
        int objCount = 0;
        for (auto& r : rows)
        {
            if (r.size() < 7) continue;
            if (r[0] == L"时间") continue;   // 表头
            const std::wstring& cat = r[3];
            double conf = 0;
            try { conf = std::stod(r[5]); } catch (...) {}
            objCount++;
            stats.allCats[cat]++;
            if (stats.confs.size() < 600) stats.confs.push_back(conf);
            if (day == today)
            {
                stats.todayCats[cat]++;
                stats.todayObjects++;
            }
        }
        if (objCount > 0) stats.dailyObjects[day] = objCount;
        stats.totalObjects += objCount;

        std::wstring recCsv = JoinPath(dayDir, L"records.csv");
        auto recRows = ParseCsv(ReadWhole(recCsv));
        for (auto& r : recRows)
        {
            if (r.size() < 6 || r[0] == L"时间") continue;
            stats.totalDetections++;
            if (day == today)
            {
                DetectRecord rec{};
                if (r[0].size() >= 8)
                    swscanf_s(r[0].c_str(), L"%hu:%hu:%hu", &rec.ts.wHour, &rec.ts.wMinute, &rec.ts.wSecond);
                rec.source = r[1];
                rec.kind = r[2];
                try { rec.objects = std::stoi(r[3]); } catch (...) {}
                try { rec.avgConf = std::stod(r[4]); } catch (...) {}
                rec.imagePath = r[5];
                todayRecords.push_back(rec);
                stats.todayDetections++;
            }
        }

        // 统计今日已归档图片数
        if (day == today)
        {
            std::wstring imgDir = JoinPath(dayDir, cfg.imageSub);
            WIN32_FIND_DATAW f2{};
            HANDLE h2 = FindFirstFileW(JoinPath(imgDir, L"*.png").c_str(), &f2);
            if (h2 != INVALID_HANDLE_VALUE)
            {
                do { if (!(f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) stats.todayImages++; }
                while (FindNextFileW(h2, &f2));
                FindClose(h2);
            }
        }
    }
}

void AppState::AppendResult(const DetectRecord& rec, const std::vector<ObjRow>& objs)
{
    SYSTEMTIME now; GetLocalTime(&now);
    EnsureDir(ImageDir(now));
    EnsureDir(SegDir(now));
    EnsureDir(LogDir(now));

    std::wstring dayDir = DayDir(now);
    std::wstring objCsv = JoinPath(dayDir, L"objects.csv");
    std::wstring recCsv = JoinPath(dayDir, L"records.csv");

    bool needObjHeader = !FileExists(objCsv);
    bool needRecHeader = !FileExists(recCsv);

    {
        std::lock_guard<std::mutex> lk(mtx);
        if (needObjHeader)
            AppendCsvRow(objCsv, { L"时间", L"来源", L"类型", L"分类", L"细分", L"置信度", L"面积占比", L"圆度", L"坚实度", L"图像路径" });
        int idx = 0;
        for (auto& o : objs)
        {
            ++idx;
            AppendCsvRow(objCsv, {
                FmtClock(rec.ts), rec.source, rec.kind, o.category, o.subtype,
                Num(o.confidence * 100.0, 1), Num(o.areaRatio * 100.0, 2),
                Num(o.circularity, 3), Num(o.solidity, 3), rec.imagePath });
        }
        if (needRecHeader)
            AppendCsvRow(recCsv, { L"时间", L"来源", L"类型", L"目标数", L"平均置信度", L"图像路径" });
        AppendCsvRow(recCsv, { FmtClock(rec.ts), rec.source, rec.kind,
                               std::to_wstring(rec.objects), Num(rec.avgConf * 100.0, 1), rec.imagePath });

        stats.totalObjects += (int)objs.size();
        stats.totalDetections += 1;
        stats.todayObjects += (int)objs.size();
        stats.todayDetections += 1;
        stats.dailyObjects[FmtDate(now)] += (int)objs.size();
        for (auto& o : objs)
        {
            stats.allCats[o.category]++;
            stats.todayCats[o.category]++;
            if (stats.confs.size() < 600) stats.confs.push_back(o.confidence);
        }
        if (!rec.imagePath.empty()) stats.todayImages++;
        todayRecords.push_back(rec);
        while (todayRecords.size() > 200) todayRecords.erase(todayRecords.begin());
    }
}

void AppState::ClearStatsView()
{
    std::lock_guard<std::mutex> lk(mtx);
    stats = Stats{};
    todayRecords.clear();
}
