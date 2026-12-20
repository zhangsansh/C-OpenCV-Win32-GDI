// =============================================================================
//  PageLogs.cpp  --  日志与记录页面
// -----------------------------------------------------------------------------
//  内容 :
//    · 左侧：运行日志（按级别过滤：全部 / 操作 / 信息 / 警告 / 错误，支持滚动）
//    · 右侧：今日识别记录列表（点击行可在资源管理器中定位处理后图片）
//    · 底部：4 个指标卡（今日识别次数 / 今日目标数 / 累计目标数 / 达标率）
//  数据源 : g_state.logs（内存队列）与 g_state.todayRecords（由 CSV 载入）
// =============================================================================
#include "Pages.h"
#include <algorithm>
#include <shellapi.h>

using namespace Gdiplus;

static const wchar_t* LvName(LogLevel lv)
{
    switch (lv)
    {
    case LogLevel::Op:    return L"操作";
    case LogLevel::Warn:  return L"警告";
    case LogLevel::Error: return L"错误";
    default:              return L"信息";
    }
}

static Color LvColor(LogLevel lv)
{
    switch (lv)
    {
    case LogLevel::Op:    return ui::kAccent;
    case LogLevel::Warn:  return ui::kWarn;
    case LogLevel::Error: return ui::kRed;
    default:              return ui::kSub;
    }
}

static Color LvBg(LogLevel lv)
{
    switch (lv)
    {
    case LogLevel::Op:    return ui::Col(255, 236, 242, 255);
    case LogLevel::Warn:  return ui::Col(255, 254, 246, 229);
    case LogLevel::Error: return ui::Col(255, 253, 236, 236);
    default:              return ui::Col(255, 242, 244, 248);
    }
}

void App::PageLogs(ui::Ctx& c, RECT r)
{
    RECT tb = ui::Rc(r.left, r.top, ui::W(r), 40);
    int bodyTop = r.top + 52;
    int kpiH = 92;
    RECT body = ui::Rc(r.left, bodyTop, ui::W(r), ui::H(r) - 52 - kpiH - 14);
    RECT kpi = ui::Rc(r.left, r.bottom - kpiH, ui::W(r), kpiH);

    // ---------- 工具栏 ----------
    struct { int id; const wchar_t* label; } filters[] = {
        { L_FILTER_ALL, L"全部" }, { L_FILTER_OP, L"操作" }, { L_FILTER_INFO, L"信息" },
        { L_FILTER_WARN, L"警告" }, { L_FILTER_ERR, L"错误" }
    };
    int fx = tb.left;
    int selIdx = logFilter;
    for (int i = 0; i < 5; ++i)
    {
        int wBtn = (int)ui::TextW(c, filters[i].label, 12.f, false) + 30;
        ui::Button(c, filters[i].id, ui::Rc(fx, tb.top + 4, wBtn, 32), filters[i].label, i == selIdx ? 1 : 0);
        fx += wBtn + 8;
    }

    int rightX = tb.right;
    struct { int id; const wchar_t* label; int w; } acts[] = {
        { L_EXPORT, L"打开日志文件", 116 }, { L_OPENIMG, L"打开图片目录", 116 },
        { L_OPENLOG, L"打开日志目录", 116 }, { L_REFRESH, L"刷新", 64 },
        { L_CLEARV, L"清空视图", 82 }
    };
    for (auto& a : acts)
    {
        rightX -= a.w;
        ui::Button(c, a.id, ui::Rc(rightX, tb.top + 4, a.w, 32), a.label, 0);
        rightX -= 8;
    }

    // ---------- 日志表 ----------
    int recW = 356;
    RECT logCard = ui::Rc(body.left, body.top, ui::W(body) - recW - 14, ui::H(body));
    RECT recCard = ui::Rc(logCard.right + 14, body.top, recW, ui::H(body));

    ui::Card(c, logCard, L"");
    ui::Text(c, L"运行日志", ui::Rc(logCard.left + 18, logCard.top + 13, 140, 22), 13.5f, ui::kText, 0, true, false, true);
    ui::Text(c, st.TodayLogFile(), ui::Rc(logCard.left + 150, logCard.top + 13, ui::W(logCard) - 170, 22),
             10.5f, ui::kMuted, 2, false, false, true);

    RECT head = ui::Rc(logCard.left + 18, logCard.top + 44, ui::W(logCard) - 36, 24);
    ui::Text(c, L"时间", ui::Rc(head.left, head.top, 80, 24), 10.5f, ui::kMuted, 0, true, false, true);
    ui::Text(c, L"级别", ui::Rc(head.left + 84, head.top, 60, 24), 10.5f, ui::kMuted, 0, true, false, true);
    ui::Text(c, L"内容", ui::Rc(head.left + 148, head.top, ui::W(head) - 148, 24), 10.5f, ui::kMuted, 0, true, false, true);
    ui::HLine(c, head.bottom, logCard.left + 18, logCard.right - 18, ui::kBorder, 1.f);

    RECT list = ui::Rc(logCard.left + 18, head.bottom + 4, ui::W(logCard) - 36, logCard.bottom - head.bottom - 22);
    rcLogs = list;
    ui::Clip(c, list);

    int rowH = 26;
    int shown = 0;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        int skip = (int)logScroll;
        int y = list.top;
        for (auto it = st.logs.rbegin(); it != st.logs.rend(); ++it)
        {
            int lvIdx = it->lv == LogLevel::Op ? 1 : it->lv == LogLevel::Info ? 2 : it->lv == LogLevel::Warn ? 3 : 4;
            if (logFilter != 0 && lvIdx != logFilter) continue;
            if (skip > 0) { --skip; continue; }
            if (y + rowH > list.bottom + 2) break;

            if (shown % 2 == 0)
                ui::FillSolid(c, ui::Rc(list.left, y, ui::W(list), rowH), ui::Col(255, 250, 251, 253));

            ui::Text(c, FmtClock(it->ts), ui::Rc(list.left + 4, y, 76, rowH), 10.5f, ui::kMuted, 0, false, false, true);
            ui::Chip(c, ui::Rc(list.left + 86, y + 3, 46, 20), LvName(it->lv), LvColor(it->lv), LvBg(it->lv));
            ui::Text(c, it->text, ui::Rc(list.left + 148, y, ui::W(list) - 152, rowH), 11.5f, ui::kText, 0, false, false, true);

            y += rowH;
            ++shown;
        }
        if (shown == 0)
            ui::Text(c, L"当前筛选条件下暂无日志", ui::Rc(list.left, list.top + 20, ui::W(list), 22),
                     11.5f, ui::kMuted, 1, false, false, true);
    }
    ui::Unclip(c);

    // ---------- 今日识别记录 ----------
    ui::Card(c, recCard, L"");
    ui::Text(c, L"今日识别记录", ui::Rc(recCard.left + 18, recCard.top + 13, 180, 22), 13.5f, ui::kText, 0, true, false, true);
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        ui::Chip(c, ui::Rc(recCard.right - 92, recCard.top + 12, 74, 24),
                 std::to_wstring(st.todayRecords.size()) + L" 条", ui::kAccent, ui::Col(255, 236, 242, 255));
    }
    ui::Text(c, L"单击条目可在资源管理器中打开对应处理图", ui::Rc(recCard.left + 18, recCard.top + 40, ui::W(recCard) - 36, 18),
             10.f, ui::kMuted, 0, false, false, true);

    RECT rlist = ui::Rc(recCard.left + 12, recCard.top + 64, ui::W(recCard) - 24, ui::H(recCard) - 76);
    rcRecs = rlist;
    ui::Clip(c, rlist);
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        int total = (int)st.todayRecords.size();
        int itemH = 62;
        double maxScroll = std::max(0.0, (double)total * itemH - ui::H(rlist));
        recScroll = std::min(recScroll, maxScroll);
        int y = rlist.top - (int)recScroll;
        for (int i = total - 1; i >= 0; --i)
        {
            if (y + itemH < rlist.top - 4) { y -= itemH; continue; }
            if (y > rlist.bottom) break;
            auto& rec = st.todayRecords[i];
            RECT item = ui::Rc(rlist.left, y, ui::W(rlist), itemH - 6);
            ui::FillRound(c, item, 8, ui::Col(255, 249, 250, 253));
            ui::StrokeRound(c, item, 8, ui::kBorder, 1.f);

            ui::Text(c, FmtClock(rec.ts) + L"  ·  " + rec.kind, ui::Rc(item.left + 10, item.top + 7, 160, 18),
                     10.5f, ui::kMuted, 0, false, false, true);
            ui::Text(c, rec.source, ui::Rc(item.left + 10, item.top + 25, ui::W(item) - 20, 18),
                     11.5f, ui::kText, 0, true, false, true);
            wchar_t buf[128];
            swprintf_s(buf, L"%d 个目标 · 可信度 %.0f%%", rec.objects, rec.avgConf * 100.0);
            ui::Text(c, buf, ui::Rc(item.left + 10, item.top + 42, ui::W(item) - 20, 16), 10.f, ui::kSub, 0, false, false, true);

            if (c.hits)
            {
                int rid = L_ROW + (i % 99);
                c.hits->push_back({ rid, item });
                rowMap[rid] = i;
            }
            y += itemH;
        }
        if (total == 0)
            ui::Text(c, L"今天还没有识别记录", ui::Rc(rlist.left, rlist.top + 24, ui::W(rlist), 22),
                     11.5f, ui::kMuted, 1, false, false, true);
    }
    ui::Unclip(c);

    // ---------- 底部指标 ----------
    int mw = (ui::W(kpi) - 3 * 14) / 4;
    std::lock_guard<std::mutex> lk(st.mtx);
    ui::Metric(c, ui::Rc(kpi.left, kpi.top, mw, kpiH), L"日志条数",
               std::to_wstring(st.logs.size()), L"当前会话（内存）", ui::kAccent);
    ui::Metric(c, ui::Rc(kpi.left + (mw + 14), kpi.top, mw, kpiH), L"今日识别次数",
               std::to_wstring(st.stats.todayDetections), L"来自 records.csv", ui::kAccent2);
    ui::Metric(c, ui::Rc(kpi.left + (mw + 14) * 2, kpi.top, mw, kpiH), L"今日目标总数",
               std::to_wstring(st.stats.todayObjects), L"来自 objects.csv", ui::kGreen);
    ui::Metric(c, ui::Rc(kpi.left + (mw + 14) * 3, kpi.top, mw, kpiH), L"今日归档图片",
               std::to_wstring(st.stats.todayImages), st.cfg.imageSub, ui::kWarn);
}
