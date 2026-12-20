// =============================================================================
//  PageCharts.cpp  --  数据分析页面
// -----------------------------------------------------------------------------
//  内容 :
//    · ChartBarsData / ChartDonutData / ChartTrendData / ChartHistoData
//      ：从 g_state.stats 提取图表数据（柱状、环形、近 7 日折线、置信度直方图）
//    · App::PageCharts ：4 个 KPI + 三张图 + 置信度分布 + 右栏参数区
//  参数 : 右栏可直接修改识别参数，"应用并保存参数"写回 ini，
//         "用新参数重跑当前图"对当前图片重新检测。
// =============================================================================
#include "Pages.h"
#include <algorithm>
#include <cmath>
#include <ctime>

using namespace Gdiplus;

void App::ChartBarsData(std::vector<std::pair<std::wstring, double>>& out)
{
    out.clear();
    std::lock_guard<std::mutex> lk(st.mtx);
    for (int i = 0; i < 4; ++i)
    {
        auto it = st.stats.todayCats.find(det::CatName(i));
        out.push_back({ det::CatName(i), it == st.stats.todayCats.end() ? 0.0 : (double)it->second });
    }
}

void App::ChartDonutData(std::vector<std::pair<std::wstring, double>>& out)
{
    out.clear();
    std::lock_guard<std::mutex> lk(st.mtx);
    for (int i = 0; i < 4; ++i)
    {
        auto it = st.stats.allCats.find(det::CatName(i));
        out.push_back({ det::CatName(i), it == st.stats.allCats.end() ? 0.0 : (double)it->second });
    }
}

void App::ChartTrendData(std::vector<std::pair<std::wstring, double>>& out)
{
    out.clear();
    std::lock_guard<std::mutex> lk(st.mtx);
    time_t now = time(nullptr);
    for (int d = 6; d >= 0; --d)
    {
        time_t t = now - (time_t)d * 86400;
        struct tm lt{};
        localtime_s(&lt, &t);
        wchar_t key[32], lab[32];
        swprintf_s(key, L"%04d-%02d-%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
        swprintf_s(lab, L"%02d-%02d", lt.tm_mon + 1, lt.tm_mday);
        auto it = st.stats.dailyObjects.find(key);
        out.push_back({ lab, it == st.stats.dailyObjects.end() ? 0.0 : (double)it->second });
    }
}

void App::ChartHistoData(std::vector<int>& bins)
{
    bins.assign(5, 0);
    std::lock_guard<std::mutex> lk(st.mtx);
    for (double v : st.stats.confs)
    {
        int idx = (int)(v * 100.0 / 20.0);
        idx = std::clamp(idx, 0, 4);
        bins[idx]++;
    }
}

void App::PageCharts(ui::Ctx& c, RECT r)
{
    const int railW = 304;
    const int gap = 14;
    RECT main = ui::Rc(r.left, r.top, ui::W(r) - railW - gap, ui::H(r));
    RECT rail = ui::Rc(main.right + gap, r.top, railW, ui::H(r));

    // ---------- KPI ----------
    int kpiH = 92;
    int mw = (ui::W(main) - 3 * gap) / 4;
    int avgConf = 0;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        double sum = 0;
        for (double v : st.stats.confs) sum += v;
        avgConf = st.stats.confs.empty() ? 0 : (int)std::lround(sum / st.stats.confs.size() * 100.0);
    }
    int todayObj = 0, totalObj = 0, todayDet = 0, totalDet = 0;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        todayObj = st.stats.todayObjects;
        totalObj = st.stats.totalObjects;
        todayDet = st.stats.todayDetections;
        totalDet = st.stats.totalDetections;
    }
    ui::Metric(c, ui::Rc(main.left, main.top, mw, kpiH), L"今日目标数",
               std::to_wstring(todayObj), L"累计 " + std::to_wstring(totalObj) + L" 个", ui::kAccent);
    ui::Metric(c, ui::Rc(main.left + (mw + gap), main.top, mw, kpiH), L"今日识别次数",
               std::to_wstring(todayDet), L"累计 " + std::to_wstring(totalDet) + L" 次", ui::kAccent2);
    ui::Metric(c, ui::Rc(main.left + (mw + gap) * 2, main.top, mw, kpiH), L"平均置信度",
               std::to_wstring(avgConf) + L"%", L"最近 " + std::to_wstring(st.stats.confs.size()) + L" 个目标样本", ui::kGreen);
    ui::Metric(c, ui::Rc(main.left + (mw + gap) * 3, main.top, mw, kpiH), L"归档目录数",
               std::to_wstring(st.stats.dailyObjects.size()), L"按日期划分", ui::kWarn);

    // ---------- 图表区 ----------
    int rowsTop = main.top + kpiH + gap;
    int rowsH = main.bottom - rowsTop;
    int midH = (int)(rowsH * 0.53);
    RECT mid = ui::Rc(main.left, rowsTop, ui::W(main), midH);
    RECT bot = ui::Rc(main.left, mid.bottom + gap, ui::W(main), main.bottom - mid.bottom - gap);

    int midRightW = (int)(ui::W(main) * 0.36);
    RECT barCard = ui::Rc(mid.left, mid.top, ui::W(main) - midRightW - gap, midH);
    RECT donutCard = ui::Rc(barCard.right + gap, mid.top, midRightW, midH);

    int botRightW = (int)(ui::W(main) * 0.40);
    RECT lineCard = ui::Rc(bot.left, bot.top, ui::W(main) - botRightW - gap, ui::H(bot));
    RECT histCard = ui::Rc(lineCard.right + gap, bot.top, botRightW, ui::H(bot));

    std::vector<std::pair<std::wstring, double>> bars, donut, trend;
    std::vector<int> hist;
    ChartBarsData(bars);
    ChartDonutData(donut);
    ChartTrendData(trend);
    ChartHistoData(hist);

    // 柱状图
    ui::Card(c, barCard, L"今日分类统计");
    ui::Chip(c, ui::Rc(barCard.right - 116, barCard.top + 12, 98, 24), L"单位：目标数", ui::kMuted, ui::Col(255, 244, 246, 250));
    ui::Bars(c, ui::Rc(barCard.left + 12, barCard.top + 42, ui::W(barCard) - 24, ui::H(barCard) - 54), bars,
             { ui::kCat[0], ui::kCat[1], ui::kCat[2], ui::kCat[3] });

    // 环形图
    ui::Card(c, donutCard, L"累计分类占比");
    RECT dArea = ui::Rc(donutCard.left + 8, donutCard.top + 40, ui::H(donutCard) - 56, ui::H(donutCard) - 56);
    ui::Donut(c, dArea, donut, { ui::kCat[0], ui::kCat[1], ui::kCat[2], ui::kCat[3] });

    int legendX = dArea.right + 6;
    int legendW = donutCard.right - legendX - 12;
    int ly = donutCard.top + 52;
    double dtotal = 0;
    for (auto& d : donut) dtotal += d.second;
    for (int i = 0; i < 4; ++i)
    {
        RECT lr = ui::Rc(legendX, ly, legendW, 20);
        int pct = dtotal > 0 ? (int)std::lround(donut[i].second * 100.0 / dtotal) : 0;
        ui::Legend(c, lr, donut[i].first, ui::kCat[i], ui::kSub);
        ui::Text(c, std::to_wstring((int)donut[i].second) + L" · " + std::to_wstring(pct) + L"%",
                 ui::Rc(legendX, ly + 18, legendW, 18), 10.5f, ui::kMuted, 0, false, false, true);
        ly += 42;
    }

    // 趋势图
    ui::Card(c, lineCard, L"近 7 日识别目标数");
    ui::Text(c, L"数据来源：各日期目录下的 objects.csv", ui::Rc(lineCard.left + 170, lineCard.top + 13, ui::W(lineCard) - 190, 22),
             10.5f, ui::kMuted, 2, false, false, true);
    ui::LineTrend(c, ui::Rc(lineCard.left + 12, lineCard.top + 40, ui::W(lineCard) - 24, ui::H(lineCard) - 52), trend, ui::kAccent);

    // 置信度分布
    ui::Card(c, histCard, L"置信度分布");
    ui::Histo(c, ui::Rc(histCard.left + 12, histCard.top + 40, ui::W(histCard) - 24, ui::H(histCard) - 52),
              hist, { L"0-20", L"20-40", L"40-60", L"60-80", L"80-100" }, ui::kAccent2);

    // ---------- 右侧参数栏 ----------
    ui::Card(c, rail, L"识别参数");
    int x = rail.left + 18;
    int w = ui::W(rail) - 36;
    int y = rail.top + 48;

    ui::Stepper(c, C_STEP + 0, C_STEP + 1, ui::Rc(x, y, w, 54), L"最小目标面积", st.cfg.minAreaPermille, 1, 40, L"‰");
    y += 62;
    ui::Stepper(c, C_STEP + 2, C_STEP + 3, ui::Rc(x, y, w, 54), L"置信度阈值", st.cfg.confThreshold, 5, 95, L"%");
    y += 62;
    ui::Stepper(c, C_STEP + 4, C_STEP + 5, ui::Rc(x, y, w, 54), L"单图最多目标数", st.cfg.maxObjects, 1, 30, L" 个");
    y += 62;
    ui::Stepper(c, C_STEP + 6, C_STEP + 7, ui::Rc(x, y, w, 54), L"视频检测间隔", st.cfg.videoStride, 1, 60, L" 帧");
    y += 66;

    ui::HLine(c, y, x, x + w, ui::kBorder, 1.f);
    y += 14;

    ui::Button(c, C_APPLY, ui::Rc(x, y, w, 38), L"应用并保存参数", 1);
    y += 46;
    ui::Button(c, C_RERUN, ui::Rc(x, y, w, 36), L"用新参数重跑当前图", 0, !view.src.empty());
    y += 44;
    ui::Button(c, C_OPENROOT, ui::Rc(x, y, w, 36), L"打开数据目录", 0);
    y += 44;
    ui::Button(c, C_CLEARSTATS, ui::Rc(x, y, w, 36), L"仅清空统计视图", 2);
    y += 48;

    std::wstring note =
        L"参数修改会立即作用于下一次识别，点「应用并保存参数」后写入 garbage_config.ini，"
        L"并在当日 params 目录留存快照。所有图表数据来自按日期归档的 records.csv / objects.csv，"
        L"重启程序后会自动重新载入。";
    auto lines = ui::WrapLines(c, note, 11.f, (float)w, 20);
    for (auto& line : lines)
    {
        ui::Text(c, line, ui::Rc(x, y, w, 17), 11.f, ui::kMuted, 0, false, false, true);
        y += 17;
    }
}
