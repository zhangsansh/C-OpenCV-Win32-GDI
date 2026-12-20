// =============================================================================
//  AppState.h  --  配置 / 日志 / 记录 / 统计 / 持久化
// -----------------------------------------------------------------------------
//  项目 : 生活垃圾分类可视化系统（C++ / OpenCV / Win32 + GDI+）
//  职责 : 定义程序配置项（Config）、日志与识别记录结构，并实现：
//           · 配置文件读写（<exe目录>\garbage_config.ini，UTF-8）
//           · 按日期归档的目录布局（<root>\yyyy-MM-dd\{images,segments,logs,params}）
//           · operations.log / records.csv / objects.csv 的追加写入
//           · 启动时扫描历史目录，重建图表所需的统计数据
//  实现 : AppState.cpp       全局实例 : g_state
// =============================================================================
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <deque>
#include <map>
#include <mutex>

// -----------------------------------------------------------------------------
// 程序配置（持久化于 <exe目录>\garbage_config.ini）
// 字段名与 ini 键名一一对应，见 AppState::LoadConfig / SaveConfig。
// -----------------------------------------------------------------------------
struct Config
{
    std::wstring rootDir;                 // 数据根目录（按日期分子目录）；相对路径以 exe 目录为基准
    std::wstring logSub      = L"logs";    // 日志子目录名
    std::wstring imageSub    = L"images";  // 图片子目录名（分割图固定写在 segments）
    int  minAreaPermille     = 6;          // 最小目标面积（占整图千分比，6‰ ≈ 0.6%）
    int  confThreshold       = 45;         // 置信度阈值（%），用于统计"达标目标数"
    int  maxObjects          = 12;         // 单张图最多输出目标数
    int  videoStride         = 8;          // 视频每 N 帧做一次检测
    int  maxImageSide        = 1280;       // 处理分辨率上限（长边，最小 480）
    bool saveOriginal        = true;       // 是否保存原图
    bool saveSegments        = true;       // 是否保存分割小图
    bool autoSave            = true;       // 识别后自动归档
    bool drawLabels          = true;       // 叠加图上是否绘制中文标签
};

// 日志级别：信息（常规）、操作（用户动作 / 关键流程）、警告、错误
enum class LogLevel { Info, Op, Warn, Error };

// 一条界面日志（滚动展示，最多保留 800 条）
struct LogEntry
{
    SYSTEMTIME ts{};
    LogLevel   lv = LogLevel::Info;
    std::wstring text;
};

// 一次识别（图片或视频帧）的汇总记录，对应 records.csv 的一行
struct DetectRecord
{
    SYSTEMTIME   ts{};
    std::wstring source;        // 来源文件名
    std::wstring kind;          // 图片 / 视频
    int          objects = 0;   // 目标数
    double       avgConf = 0;   // 综合可信度 0..1
    std::wstring imagePath;     // 处理后的图片（叠加图）绝对路径
};

// 单个目标的明细行，对应 objects.csv 的一行（图表统计的数据来源）
struct ObjRow
{
    std::wstring category;
    std::wstring subtype;
    double confidence  = 0;
    double areaRatio   = 0;
    double circularity = 0;
    double solidity    = 0;
};

// 图表页 / 日志页使用的汇总统计（由 AppendResult 增量维护，或 LoadHistory 全量重建）
struct Stats
{
    int totalObjects     = 0;   // 累计目标数
    int totalDetections  = 0;   // 累计识别次数
    int todayObjects     = 0;
    int todayDetections  = 0;
    int todayImages      = 0;   // 今日归档的图片文件数
    std::map<std::wstring, int> todayCats;    // 今日四分类计数
    std::map<std::wstring, int> allCats;      // 累计四分类计数
    std::map<std::wstring, int> dailyObjects; // yyyy-mm-dd -> 目标数（近 7 日折线）
    std::vector<double>         confs;        // 置信度样本（0..1，最多 600 个，用于直方图）
};

// ---------------- 通用工具（宽字符 / UTF-8 / 路径 / 时间格式化） ----------------
std::string  W2U8(const std::wstring& w);                    // 宽字符 -> UTF-8
std::wstring U82W(const std::string& s);                     // UTF-8 -> 宽字符
std::wstring JoinPath(const std::wstring& a, const std::wstring& b); // 拼接路径（自动补分隔符）
bool         EnsureDir(const std::wstring& path);            // 递归创建目录
bool         DirExists(const std::wstring& path);
bool         FileExists(const std::wstring& path);
std::wstring FmtDate(const SYSTEMTIME& t);                   // yyyy-MM-dd（同时用作日期目录名）
std::wstring FmtClock(const SYSTEMTIME& t);                  // HH:mm:ss
std::wstring FmtStamp(const SYSTEMTIME& t);                  // yyyyMMdd_HHmmss_mmm（文件名前缀）
std::wstring ExeDir();                                       // exe 所在目录
std::wstring Num(double v, int decimals = 0);                // 数值转宽字符串
std::wstring Percent(double v01);                            // 0..1 -> "83%"

// -----------------------------------------------------------------------------
// 应用状态：配置 / 日志 / 记录 / 统计 / 持久化
// 单例：全局对象 g_state；所有公共方法内部用 mtx 保护，可从工作线程调用 Log()。
// -----------------------------------------------------------------------------
class AppState
{
public:
    Config       cfg;              // 当前生效配置
    std::wstring exePathDir;       // exe 目录
    std::wstring iniPath;          // 配置文件完整路径

    std::deque<LogEntry>        logs;          // 界面日志（有上限）
    std::vector<DetectRecord>   todayRecords;  // 今日识别记录（最多 200 条）
    Stats                       stats;
    std::mutex                  mtx;

    /// @brief 初始化：定位 exe 目录、读取配置、创建默认数据目录、载入历史统计。
    void Init(HINSTANCE inst);

    // ---- 日志：写入界面队列 + 追加到当日 operations.log ----
    void Log(LogLevel lv, const std::wstring& msg);
    void LogInfo(const std::wstring& m) { Log(LogLevel::Info, m); }
    void LogOp(const std::wstring& m)   { Log(LogLevel::Op,   m); }
    void LogWarn(const std::wstring& m) { Log(LogLevel::Warn, m); }
    void LogErr(const std::wstring& m)  { Log(LogLevel::Error,m); }

    // ---- 路径（全部按日期归档） ----
    std::wstring DayDir(const SYSTEMTIME& t) const;    // <root>\yyyy-MM-dd
    std::wstring TodayDir() const;
    std::wstring LogDir(const SYSTEMTIME& t) const;    // <day>\logs
    std::wstring ImageDir(const SYSTEMTIME& t) const;  // <day>\images
    std::wstring SegDir(const SYSTEMTIME& t) const;    // <day>\segments
    std::wstring ParamDir(const SYSTEMTIME& t) const;  // <day>\params
    std::wstring TodayLogFile() const;
    std::wstring TodayImageDir() const;
    std::wstring TodaySegDir() const;

    // ---- 持久化 ----
    void LoadConfig();          // 读 garbage_config.ini（缺失时写入默认值）
    void SaveConfig();          // 写配置 + 当日参数快照
    void SaveParamSnapshot();   // 写 <day>\params\params.ini
    void LoadHistory();         // 扫描所有日期目录，重建 stats / todayRecords
    void AppendResult(const DetectRecord& rec, const std::vector<ObjRow>& objs); // 追加 CSV 并更新统计
    void ClearStatsView();      // 仅清空内存统计（不删除已落盘文件）

private:
    void AppendCsvRow(const std::wstring& path, const std::vector<std::wstring>& fields);
};

extern AppState g_state;
