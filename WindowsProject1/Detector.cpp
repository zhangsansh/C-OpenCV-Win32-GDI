// =============================================================================
//  Detector.cpp  --  生活垃圾分割与分类引擎（经典图像处理 + 规则打分）
// -----------------------------------------------------------------------------
//  处理流水线（对应 det::Analyze 内的分节注释）：
//    1. 预处理        : 长边缩放到 maxImageSide（≥480），高斯模糊，转 Lab / HSV
//    2. 背景颜色建模  : 取画面四周边缘带像素做 kmeans，得到背景色中心
//    3. 前景掩膜      : 三路 OR
//                       fgColor    与背景色中心 Lab 距离 > 18
//                       fgContrast 与高斯模糊背景的 L 差 > 14（纹理过强时自动弃用）
//                       fgGlobal   整图 Lab 降采样 kmeans(K=6)，排除出现在边界带的簇
//                       再做 open(3×3) + close(9×9)
//    4. 目标拆分      : connectedComponentsWithStats 取连通域 ->
//                       距离变换 + 阈值 + 腐蚀打散平台 -> 分水岭（优先）
//                       大块区域再用 SplitRegionByColor 按颜色聚类拆分（补充）
//    5. 特征与分类    : 圆度 / 坚实度 / 主色相（饱和度加权圆均值）/ 面积占比 / 对比度
//                       -> ScoreCategory 四类打分归一化 -> GuessSubtype 细分猜测
//    6. 叠加绘制      : 掩膜着色 + 轮廓 + 外接框 + GDI+ 中文标签（AnnotateLabels）
//    7. 汇总分析      : 面积加权综合可信度、summary 文字、BuildTips 建议
//  说明 : 本工程不含深度学习模型，"置信度"是形状/颜色/对比度等多特征加权得到的
//         综合可信度，界面上如实标注为"综合可信度"。算法细节见 docs/05_算法说明.md。
// =============================================================================
#include "Detector.h"
#include <gdiplus.h>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <fstream>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace
{
    const wchar_t* kCatNames[4] = { L"可回收物", L"厨余垃圾", L"有害垃圾", L"其他垃圾" };

    // B,G,R
    const cv::Scalar kCatBGR[4] =
    {
        cv::Scalar(246, 130, 59),    // #3B82F6 蓝
        cv::Scalar(107, 160, 34),    // #22A06B 绿
        cv::Scalar(77, 72, 229),     // #E5484D 红
        cv::Scalar(166, 148, 138)    // #8A94A6 灰
    };

    Color CatGdi(int i)
    {
        switch (i)
        {
        case 0: return Color(235, 59, 130, 246);
        case 1: return Color(235, 34, 160, 107);
        case 2: return Color(235, 229, 72, 77);
        default: return Color(235, 138, 148, 166);
        }
    }

    inline double Clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

    void AddRoundRect(GraphicsPath& p, RectF r, float rad)
    {
        float d = std::min(rad * 2.f, std::min(r.Width, r.Height));
        if (d < 2.f) { p.AddRectangle(r); return; }
        p.AddArc(r.X, r.Y, d, d, 180, 90);
        p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
        p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
        p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
        p.CloseFigure();
    }

    // 在 BGR 图上用 GDI+ 绘制中文标签（直接写入 Mat 内存）
    void AnnotateLabels(cv::Mat& bgr, const std::vector<DetObject>& objs, bool withLabels)
    {
        if (!withLabels || objs.empty()) return;
        cv::Mat bgra;
        cv::cvtColor(bgr, bgra, cv::COLOR_BGR2BGRA);
        {
            Bitmap bmp(bgra.cols, bgra.rows, (INT)bgra.step, PixelFormat32bppARGB, bgra.data);
            Graphics g(&bmp);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);

            Font* font = new Font(L"Microsoft YaHei", 15.0f, FontStyleBold, UnitPixel);
            if (font->GetLastStatus() != Ok)
            {
                delete font;
                font = new Font(L"Arial", 15.0f, FontStyleBold, UnitPixel);
            }
            SolidBrush white(Color(255, 255, 255, 255));
            StringFormat fmt;

            for (auto& o : objs)
            {
                wchar_t buf[160];
                swprintf_s(buf, L"#%d %s %d%%", o.index, o.category.c_str(),
                           (int)std::lround(o.confidence * 100.0));

                RectF layout(0, 0, 1200, 40), bounds;
                g.MeasureString(buf, -1, font, layout, &fmt, &bounds);

                float bh = 28.f;
                float bw = bounds.Width + 20.f;
                float x = (float)o.box.x;
                float y = (float)o.box.y - bh - 6.f;
                if (y < 3.f) y = (float)o.box.y + 5.f;
                if (x + bw > bgra.cols - 3) x = (float)bgra.cols - bw - 3.f;
                if (x < 3.f) x = 3.f;
                if (y + bh > bgra.rows - 3) y = (float)bgra.rows - bh - 3.f;

                GraphicsPath path;
                AddRoundRect(path, RectF(x, y, bw, bh), 7.f);
                int ci = det::CatIndexFromName(o.category);
                SolidBrush bg(CatGdi(ci));
                g.FillPath(&bg, &path);
                g.DrawString(buf, -1, font, RectF(x + 10, y + (bh - bounds.Height) / 2.f - 1, bounds.Width + 4, bh), &fmt, &white);
            }
            delete font;
            g.Flush(FlushIntentionSync);
        }
        cv::cvtColor(bgra, bgr, cv::COLOR_BGRA2BGR);
    }

    // 多特征分类打分（返回归一化得分，四类相加为 1）
    void ScoreCategory(double hue, double sat255, double val255,
                       double circ, double solid, double areaRatio, double scores[4])
    {
        double s = sat255 / 255.0;
        double v = val255 / 255.0;
        for (int i = 0; i < 4; ++i) scores[i] = 0.10;

        if (hue >= 0)
        {
            // 可回收物：蓝 / 青 / 绿玻璃
            if (hue >= 200 && hue <= 265)      scores[0] += 0.58 * s + 0.20;
            else if (hue >= 160 && hue < 200)  scores[0] += 0.42 * s + 0.14;
            else if (hue >= 70 && hue < 160) { scores[0] += 0.16; scores[1] += 0.26; }

            // 厨余垃圾：黄绿 / 黄 / 褐
            if (hue >= 45 && hue < 150)        scores[1] += 0.38 * s + 0.12;
            if (hue >= 20 && hue < 45)         scores[1] += 0.26;
            if (hue >= 10 && hue < 32 && v < 0.62) scores[1] += 0.20;

            // 有害垃圾：红 / 橙红
            if (hue < 14 || hue >= 345)        scores[2] += 0.52 * s + 0.18;
            if (hue >= 14 && hue < 28 && s > 0.5)  scores[2] += 0.20;
            if (hue >= 28 && hue < 45 && s > 0.6)  scores[2] += 0.08;
        }

        // 白 / 灰 / 黑
        if (s < 0.16)
        {
            scores[0] += v > 0.72 ? 0.40 : 0.08;
            scores[3] += 0.32;
        }
        if (v < 0.22) scores[3] += 0.26;
        if (v > 0.85 && s < 0.25) scores[0] += 0.10;

        // 形状倾向
        scores[0] += 0.22 * solid + 0.10 * circ;
        scores[1] += 0.26 * (1.0 - solid) + 0.10 * (1.0 - circ);
        scores[3] += 0.10 * (1.0 - circ);
        scores[2] += 0.10 * solid;
        if (areaRatio < 0.03) scores[2] += 0.12;

        // —— 经验修正：纸箱 / 纸包装往往呈“暖色 + 方整 + 坚实”，常被误判为厨余 ——
        if (solid > 0.82 && s < 0.55 && hue >= 15 && hue < 60)
        {
            scores[0] += 0.30;
            scores[1] *= 0.60;
        }
        // 坚实度极高、接近方形的浅色块：纸张 / 纸盒 / 金属罐
        if (solid > 0.88 && circ < 0.82 && s < 0.38 && v > 0.50) scores[0] += 0.20;
        // 果皮菜叶形状很杂乱，坚实度极高基本不像厨余
        if (solid > 0.90) scores[1] *= 0.60;

        for (int i = 0; i < 4; ++i)
            if (scores[i] < 0) scores[i] = 0;

        double sum = scores[0] + scores[1] + scores[2] + scores[3];
        if (sum <= 1e-6) sum = 1.0;
        for (int i = 0; i < 4; ++i) scores[i] /= sum;
    }

    std::wstring GuessSubtype(int cat, double hue, double sat, double val, double circ, double solid)
    {
        UNREFERENCED_PARAMETER(circ);
        UNREFERENCED_PARAMETER(solid);
        switch (cat)
        {
        case 0:
            if (hue >= 200 && hue <= 265) return L"塑料瓶 / 塑料容器";
            if (hue >= 160 && hue < 200)  return L"玻璃容器";
            if (sat < 0.16 && val > 0.72) return L"纸张 / 纸箱";
            if (sat < 0.20)               return L"金属 / 易拉罐";
            return L"可回收塑料 / 织物";
        case 1:
            if (hue >= 60 && hue < 150) return L"菜叶 / 果皮";
            if (hue >= 20 && hue < 60)  return L"果皮 / 剩饭";
            return L"厨余残渣";
        case 2:
            if (hue < 14 || hue >= 345) return L"电池 / 灯管";
            if (sat > 0.55)             return L"过期药品 / 化学品";
            return L"有害废弃物";
        default:
            if (sat < 0.16 && val > 0.6) return L"纸巾 / 烟头";
            if (val < 0.25)              return L"陶土 / 灰土";
            return L"其他生活垃圾";
        }
    }

    void BuildTips(const std::vector<DetObject>& objs, double avg, int threshold, std::vector<std::wstring>& tips)
    {
        int low = 0, harmful = 0;
        for (auto& o : objs)
        {
            if (o.confidence * 100.0 < threshold) low++;
            if (o.category == L"有害垃圾") harmful++;
        }
        if (objs.empty())
            tips.push_back(L"未分割出有效目标：可降低最小面积阈值，或换一张背景更干净的图片。");
        if (avg < 0.60)
            tips.push_back(L"整体置信度偏低，目标与背景色差小或存在遮挡，建议在均匀光照下补拍。");
        if (low > 0)
            tips.push_back(L"有 " + std::to_wstring(low) + L" 个目标低于置信度阈值，已标记为「待复核」。");
        if (harmful > 0)
            tips.push_back(L"检测到有害垃圾目标，请单独投放至有害垃圾收集点，勿混入其他垃圾桶。");
        if (objs.size() >= 6)
            tips.push_back(L"目标较密集，分割结果可能存在粘连，可适当提高最小面积阈值以减少碎片。");
        if (tips.empty())
            tips.push_back(L"分割与分类结果稳定，可直接归档作为分类统计样本。");
    }
}

const wchar_t* det::CatName(int i)
{
    return (i >= 0 && i < 4) ? kCatNames[i] : L"其他垃圾";
}

cv::Scalar det::CatColorBGR(int i)
{
    return (i >= 0 && i < 4) ? kCatBGR[i] : kCatBGR[3];
}

int det::CatIndexFromName(const std::wstring& name)
{
    for (int i = 0; i < 4; ++i) if (name == kCatNames[i]) return i;
    if (name.find(L"可回收") != std::wstring::npos) return 0;
    if (name.find(L"厨余") != std::wstring::npos) return 1;
    if (name.find(L"有害") != std::wstring::npos) return 2;
    return 3;
}

bool det::ReadImage(const std::wstring& path, cv::Mat& out)
{
    // 直接用宽字符路径打开文件：中文目录 / 文件名不会因代码页转换而失败
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    std::vector<unsigned char> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (buf.empty()) return false;
    out = cv::imdecode(buf, cv::IMREAD_COLOR);
    return !out.empty();
}

bool det::WriteImage(const std::wstring& path, const cv::Mat& img)
{
    if (img.empty()) return false;
    std::string u8 = W2U8(path);
    size_t dot = u8.find_last_of('.');
    std::string e = dot == std::string::npos ? ".png" : u8.substr(dot);
    for (auto& c : e) c = (char)tolower(c);
    std::vector<unsigned char> buf;
    if (!cv::imencode(e, img, buf)) return false;
    std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write((const char*)buf.data(), (std::streamsize)buf.size());
    return !f.fail();
}

// ---------------------------------------------------------------------------
// 把一个“大块前景”（例如一堆揉在一起的塑料瓶）按颜色聚类 + 分水岭拆成若干子区域，
// 用于“一张图识别多个目标”。返回的每个 Mat 都是全图尺寸的 0/255 掩膜。
// ---------------------------------------------------------------------------
static std::vector<cv::Mat> SplitRegionByColor(const cv::Mat& labRoi,
                                               const cv::Mat& colorRoi,
                                               const cv::Mat& compMask,
                                               int minPiece,
                                               int targetCount)
{
    std::vector<cv::Mat> out;
    int totalPx = cv::countNonZero(compMask);
    if (totalPx < 400) return out;

    // 采样像素（像素多时按步长抽样，kmeans 只用来找聚类的“颜色中心”）
    int step = totalPx > 20000 ? 3 : (totalPx > 5000 ? 2 : 1);
    std::vector<cv::Point> pts;
    pts.reserve((size_t)totalPx / step + 64);
    for (int y = 0; y < compMask.rows; y += step)
    {
        const uchar* mk = compMask.ptr<uchar>(y);
        for (int x = 0; x < compMask.cols; x += step)
            if (mk[x]) pts.push_back(cv::Point(x, y));
    }
    if ((int)pts.size() < 60) return out;

    int K = std::min(6, std::max(2, targetCount));
    cv::Mat data((int)pts.size(), 3, CV_32F);
    for (int i = 0; i < (int)pts.size(); ++i)
    {
        const cv::Vec3b& c = labRoi.at<cv::Vec3b>(pts[i]);
        data.at<float>(i, 0) = c[0];
        data.at<float>(i, 1) = c[1];
        data.at<float>(i, 2) = c[2];
    }

    cv::Mat labels, centers;
    cv::kmeans(data, K, labels,
               cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 10, 1.0),
               2, cv::KMEANS_PP_CENTERS, centers);

    cv::Mat markers(compMask.size(), CV_32S, cv::Scalar(1));   // 1 = 背景
    int seed = 2;
    for (int k = 0; k < K; ++k)
    {
        cv::Mat cluster = cv::Mat::zeros(compMask.size(), CV_8U);
        for (int i = 0; i < (int)pts.size(); ++i)
            if (labels.at<int>(i) == k) cluster.at<uchar>(pts[i]) = 255;
        cv::morphologyEx(cluster, cluster, cv::MORPH_OPEN,
                         cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3)));

        cv::Mat lbl, st, ce;
        int n = cv::connectedComponentsWithStats(cluster, lbl, st, ce, 8);
        for (int j = 1; j < n && seed < 250; ++j)
        {
            if (st.at<int>(j, cv::CC_STAT_AREA) < std::max(18, minPiece / 4)) continue;
            cv::Mat seedMask = (lbl == j);
            cv::Mat er;
            cv::erode(seedMask, er, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3)));
            if (cv::countNonZero(er) < 4) er = seedMask;
            markers.setTo(seed++, er);
        }
    }
    if (seed < 3) return out;   // 只有 1 个种子，说明这块颜色单一，不做拆分

    cv::watershed(colorRoi, markers);   // 边界会被写成 -1
    for (int s = 2; s < seed; ++s)
    {
        cv::Mat reg = ((markers == s) & compMask);
        if (cv::countNonZero(reg) < std::max(20, minPiece / 4)) continue;
        out.push_back(reg);
    }
    return out;
}

DetectResult det::Analyze(const cv::Mat& input, const Config& cfg)
{
    DetectResult res;
    if (input.empty()) { res.summary = L"输入图像为空。"; return res; }

    auto t0 = std::chrono::steady_clock::now();

    cv::Mat src;
    if (input.channels() == 4) cv::cvtColor(input, src, cv::COLOR_BGRA2BGR);
    else if (input.channels() == 1) cv::cvtColor(input, src, cv::COLOR_GRAY2BGR);
    else src = input.clone();

    int maxSide = std::max(480, cfg.maxImageSide);
    if (std::max(src.cols, src.rows) > maxSide)
    {
        double sc = (double)maxSide / (double)std::max(src.cols, src.rows);
        cv::resize(src, src, cv::Size(), sc, sc, cv::INTER_AREA);
    }
    res.width = src.cols;
    res.height = src.rows;

    // ---------- 1. 预处理 ----------
    cv::Mat blurred;
    cv::GaussianBlur(src, blurred, cv::Size(5, 5), 0);
    cv::Mat lab, hsv;
    cv::cvtColor(blurred, lab, cv::COLOR_BGR2Lab);
    cv::cvtColor(blurred, hsv, cv::COLOR_BGR2HSV);

    // ---------- 2. 背景颜色建模（取四周边缘带聚类） ----------
    int band = std::max(3, std::min(src.rows, src.cols) / 14);
    std::vector<cv::Vec3f> samples;
    samples.reserve(6000);
    for (int y = 0; y < src.rows; y += 2)
    {
        const cv::Vec3b* row = lab.ptr<cv::Vec3b>(y);
        if (y < band || y >= src.rows - band)
        {
            for (int x = 0; x < src.cols; x += 2)
                samples.push_back(cv::Vec3f(row[x][0], row[x][1], row[x][2]));
        }
        else
        {
            for (int x = 0; x < band; x += 2)
            {
                samples.push_back(cv::Vec3f(row[x][0], row[x][1], row[x][2]));
                samples.push_back(cv::Vec3f(row[src.cols - 1 - x][0], row[src.cols - 1 - x][1], row[src.cols - 1 - x][2]));
            }
        }
    }

    cv::Mat centers;
    if ((int)samples.size() >= 12)
    {
        cv::Mat data((int)samples.size(), 3, CV_32F);
        for (int i = 0; i < (int)samples.size(); ++i)
        {
            data.at<float>(i, 0) = samples[i][0];
            data.at<float>(i, 1) = samples[i][1];
            data.at<float>(i, 2) = samples[i][2];
        }
        cv::Mat bestLabels;
        int K = std::min(3, std::max(1, (int)samples.size() / 8));
        cv::kmeans(data, K, bestLabels,
                   cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 12, 1.0),
                   2, cv::KMEANS_PP_CENTERS, centers);
    }
    else
    {
        centers = cv::Mat(1, 3, CV_32F, cv::Scalar(128, 128, 128));
    }

    cv::Mat distMap(src.size(), CV_32F, cv::Scalar(0));
    int nc = centers.rows;
    for (int y = 0; y < src.rows; ++y)
    {
        const cv::Vec3b* lr = lab.ptr<cv::Vec3b>(y);
        float* dr = distMap.ptr<float>(y);
        for (int x = 0; x < src.cols; ++x)
        {
            float best = 1e9f;
            for (int k = 0; k < nc; ++k)
            {
                float d0 = lr[x][0] - centers.at<float>(k, 0);
                float d1 = lr[x][1] - centers.at<float>(k, 1);
                float d2 = lr[x][2] - centers.at<float>(k, 2);
                float d = d0 * d0 * 0.55f + d1 * d1 + d2 * d2;
                if (d < best) best = d;
            }
            dr[x] = std::sqrt(best);
        }
    }

    cv::Mat dm8;
    cv::normalize(distMap, dm8, 0, 255, cv::NORM_MINMAX, CV_8U);

    // ---------- 3. 前景掩膜：背景色差 + 局部对比 ----------
    // 用四周像素的颜色做“背景参考”，凡是与背景色差明显、或与局部背景亮度差明显的像素算前景。
    cv::Mat fgColor;
    cv::threshold(distMap, fgColor, 18.0, 255, cv::THRESH_BINARY);
    fgColor.convertTo(fgColor, CV_8U);

    cv::Mat labBg;
    cv::GaussianBlur(lab, labBg, cv::Size(0, 0), 21);
    cv::Mat labDiff;
    cv::absdiff(lab, labBg, labDiff);
    std::vector<cv::Mat> diffCh;
    cv::split(labDiff, diffCh);
    cv::Mat fgContrast;
    cv::threshold(diffCh[0], fgContrast, 14.0, 255, cv::THRESH_BINARY);
    // 纹理极丰富的画面（草地、落叶堆）里局部对比会失效，此时弃用该通道
    if (cv::countNonZero(fgContrast) > 0.45 * (double)(src.rows * src.cols))
        fgContrast.setTo(0);
    // 全局颜色聚类：找出画面四周几乎不出现、且成片出现的颜色簇（通常是目标本身）
    cv::Mat fgGlobal = cv::Mat::zeros(src.size(), CV_8U);
    {
        cv::Mat smallLab;
        cv::resize(lab, smallLab, cv::Size(), 0.30, 0.30, cv::INTER_AREA);
        int sn = smallLab.rows * smallLab.cols;
        if (sn > 400)
        {
            cv::Mat data(sn, 3, CV_32F);
            for (int y = 0; y < smallLab.rows; ++y)
            {
                const cv::Vec3b* sr = smallLab.ptr<cv::Vec3b>(y);
                for (int x = 0; x < smallLab.cols; ++x)
                {
                    int idx = y * smallLab.cols + x;
                    data.at<float>(idx, 0) = sr[x][0];
                    data.at<float>(idx, 1) = sr[x][1];
                    data.at<float>(idx, 2) = sr[x][2];
                }
            }
            int K = 6;
            cv::Mat labels, centers;
            cv::kmeans(data, K, labels,
                       cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::COUNT, 8, 1.0),
                       2, cv::KMEANS_PP_CENTERS, centers);
            cv::Mat lblSmall = labels.reshape(1, smallLab.rows);

            int band2 = std::max(1, std::min(smallLab.rows, smallLab.cols) / 12);
            std::vector<int> borderHits(K, 0);
            int borderTotal = 0;
            for (int y = 0; y < smallLab.rows; ++y)
            {
                const int* lr = lblSmall.ptr<int>(y);
                for (int x = 0; x < smallLab.cols; ++x)
                {
                    if (y < band2 || y >= smallLab.rows - band2 || x < band2 || x >= smallLab.cols - band2)
                    {
                        borderHits[lr[x]]++;
                        borderTotal++;
                    }
                }
            }
            std::vector<uchar> isBg(K, 0);
            for (int k = 0; k < K; ++k)
                if (borderTotal > 0 && (double)borderHits[k] / borderTotal > 0.10) isBg[k] = 1;

            cv::Mat lblSmall32;
            lblSmall.convertTo(lblSmall32, CV_32S);
            cv::Mat lblFull;
            cv::resize(lblSmall32, lblFull, src.size(), 0, 0, cv::INTER_NEAREST);
            for (int y = 0; y < src.rows; ++y)
            {
                const int* lr = lblFull.ptr<int>(y);
                uchar* fr = fgGlobal.ptr<uchar>(y);
                for (int x = 0; x < src.cols; ++x)
                    if (!isBg[lr[x]]) fr[x] = 255;
            }
        }
    }

    cv::Mat fg = fgColor.clone();
    cv::bitwise_or(fg, fgContrast, fg);
    cv::bitwise_or(fg, fgGlobal, fg);
    cv::morphologyEx(fg, fg, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3)));
    cv::morphologyEx(fg, fg, cv::MORPH_CLOSE, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(9, 9)));

    double fgRatio = (double)cv::countNonZero(fg) / (double)(src.rows * src.cols);
    if (fgRatio < 0.012)
    {
        // 背景过于单一：整幅图作为前景，仅去掉外框
        fg = cv::Mat(src.size(), CV_8U, cv::Scalar(255));
        int m = std::max(2, std::min(src.rows, src.cols) / 40);
        fg.rowRange(0, m).setTo(0);
        fg.rowRange(src.rows - m, src.rows).setTo(0);
        fg.colRange(0, m).setTo(0);
        fg.colRange(src.cols - m, src.cols).setTo(0);
    }

#ifdef GS_DEBUG_DUMP
    cv::imwrite("dbg_dm8.png", dm8);
    cv::imwrite("dbg_fg.png", fg);
    fprintf(stderr, "[dbg] fgRatio=%.3f\n", fgRatio);
#endif

    // ---------- 4. 连通域 + 距离变换分水岭（拆分粘连目标） ----------
    res.annotated = src.clone();
    int total = src.rows * src.cols;
    int minArea = std::max(80, (int)(total * (cfg.minAreaPermille / 1000.0)));
    int minPiece = std::max(60, minArea / 3);

    cv::Mat wsColor;
    cv::bilateralFilter(src, wsColor, 7, 45, 45);

    cv::Mat compLbl, compStats, compCent;
    int nComp = cv::connectedComponentsWithStats(fg, compLbl, compStats, compCent, 8);

    std::vector<DetObject> objs;

    for (int ci = 1; ci < nComp; ++ci)
    {
        int compArea = compStats.at<int>(ci, cv::CC_STAT_AREA);
        if (compArea < minPiece) continue;

        cv::Rect cb(compStats.at<int>(ci, cv::CC_STAT_LEFT) - 2,
                    compStats.at<int>(ci, cv::CC_STAT_TOP) - 2,
                    compStats.at<int>(ci, cv::CC_STAT_WIDTH) + 4,
                    compStats.at<int>(ci, cv::CC_STAT_HEIGHT) + 4);
        cb &= cv::Rect(0, 0, src.cols, src.rows);
        if (cb.width < 8 || cb.height < 8) continue;

        cv::Mat compMask = (compLbl(cb) == ci);

        std::vector<cv::Mat> regions;
        {
            // 第一优先：距离变换的“局部极大值”做分水岭，适合粘连但形状清晰的物体
            cv::Mat dist;
            cv::distanceTransform(compMask, dist, cv::DIST_L2, 5);
            double dmn = 0, dmx = 0;
            cv::minMaxLoc(dist, &dmn, &dmx);

            if (dmx >= 4.0)
            {
                cv::Mat peaks;
                cv::threshold(dist, peaks, dmx * 0.5, 255, cv::THRESH_BINARY);
                peaks.convertTo(peaks, CV_8U);
                // 用腐蚀把“平台状”的峰值区打散成多个种子，再略微膨胀回去
                cv::Mat core;
                cv::erode(peaks, core, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5)));
                if (cv::countNonZero(core) == 0) core = peaks;
                cv::dilate(core, core, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5)));

                cv::Mat markers;
                int nSeed = cv::connectedComponents(core, markers, 8);
                if (nSeed >= 3)
                {
                    markers.convertTo(markers, CV_32S);
                    markers += 1;   // 背景 = 1
                    cv::watershed(wsColor(cb), markers);
                    for (int l = 2; l <= nSeed; ++l)
                    {
                        cv::Mat reg = ((markers == l) & compMask);
                        if (cv::countNonZero(reg) < minPiece) continue;
                        regions.push_back(reg);
                    }
                }
            }

            // 第二优先：大块（面积远超单个目标）改用颜色聚类拆分，例如“一堆塑料瓶”
            if (regions.size() < 2 && compArea > 3 * minArea)
            {
                int target = (int)std::lround((double)compArea / (double)minArea);
                target = std::min(6, std::max(3, target));
                std::vector<cv::Mat> byColor = SplitRegionByColor(lab(cb), wsColor(cb), compMask, minPiece, target);
                if (byColor.size() >= 2) regions.swap(byColor);
            }

            if (regions.empty()) regions.push_back(compMask);
#ifdef GS_DEBUG_DUMP
            fprintf(stderr, "[dbg] comp=%d area=%d dmx=%.1f regions=%d\n",
                    ci, compArea, dmx, (int)regions.size());
#endif
        }

        for (auto& reg : regions)
        {
            cv::Mat mask = cv::Mat::zeros(src.size(), CV_8U);
            reg.copyTo(mask(cb));
            int area = cv::countNonZero(mask);
            if (area < minArea) continue;

            double areaRatio = (double)area / total;
            if (areaRatio > 0.998) continue;

        std::vector<std::vector<cv::Point>> cs;
        cv::findContours(mask.clone(), cs, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        if (cs.empty()) continue;

        auto best = std::max_element(cs.begin(), cs.end(),
            [](const std::vector<cv::Point>& a, const std::vector<cv::Point>& b)
            { return cv::contourArea(a) < cv::contourArea(b); });

        cv::Rect box = cv::boundingRect(*best);
        if (box.width < 10 || box.height < 10) continue;
        if ((double)box.width / box.height > 9.0 || (double)box.height / box.width > 9.0) continue;

        double per = cv::arcLength(*best, true);
        double areaCnt = std::max(1.0, cv::contourArea(*best));
        double circ = per > 1.0 ? 4.0 * CV_PI * areaCnt / (per * per) : 0.0;
        circ = Clamp01(circ);

        std::vector<cv::Point> hull;
        cv::convexHull(*best, hull);
        double hullA = std::max(1.0, cv::contourArea(hull));
        double solid = Clamp01(areaCnt / hullA);

        // 主色调（按饱和度加权求圆均值，避免红色跨 0/180 出错）
        double hx = 0, hy = 0, wsum = 0;
        double sSum = 0, vSum = 0;
        int cnt = 0;
        for (int y = box.y; y < box.y + box.height; ++y)
        {
            const cv::Vec3b* hrow = hsv.ptr<cv::Vec3b>(y);
            const uchar* mrow = mask.ptr<uchar>(y);
            for (int x = box.x; x < box.x + box.width; ++x)
            {
                if (!mrow[x]) continue;
                double s = hrow[x][1] / 255.0;
                double ang = hrow[x][0] * 2.0 * CV_PI / 180.0;
                hx += std::cos(ang) * s;
                hy += std::sin(ang) * s;
                wsum += s;
                sSum += hrow[x][1];
                vSum += hrow[x][2];
                ++cnt;
            }
        }
        double hue = -1.0, sat = 0, val = 0;
        if (cnt > 0)
        {
            sat = sSum / cnt;
            val = vSum / cnt;
        }
        if (wsum > 1e-3)
        {
            double ang = std::atan2(hy, hx);
            hue = ang * 180.0 / CV_PI;
            if (hue < 0) hue += 360.0;
        }

        cv::Scalar meanDist = cv::mean(distMap, mask);
        double contrast = Clamp01(meanDist[0] / 45.0);

        double scores[4];
        ScoreCategory(hue, sat, val, circ, solid, areaRatio, scores);
        int bestCat = 0;
        for (int i = 1; i < 4; ++i) if (scores[i] > scores[bestCat]) bestCat = i;
        double s1 = scores[bestCat];
        double s2 = 0;
        int secondCat = -1;
        for (int i = 0; i < 4; ++i)
            if (i != bestCat && scores[i] > s2) { s2 = scores[i]; secondCat = i; }

        double areaScore = Clamp01(1.0 - std::fabs(areaRatio - 0.10) / 0.28);
        double shapeScore = Clamp01(0.5 * circ + 0.5 * solid);
        double quality = 0.30 * solid + 0.25 * areaScore + 0.25 * contrast + 0.20 * shapeScore;
        double marginScore = Clamp01((s1 - s2) / 0.32);
        double conf = Clamp01(0.45 * quality + 0.55 * marginScore);

        DetObject o;
        o.box = box;
        o.contour = *best;
        o.mask = mask;
        o.category = CatName(bestCat);
        o.subtype = GuessSubtype(bestCat, hue, sat / 255.0, val / 255.0, circ, solid);
        o.confidence = conf;
        o.areaRatio = areaRatio;
        o.circularity = circ;
        o.solidity = solid;
        o.meanHue = hue < 0 ? 0 : hue;
        o.meanSat = sat;

        // 抠图（带透明通道）
        {
            int pad = 6;
            cv::Rect pr(box.x - pad, box.y - pad, box.width + pad * 2, box.height + pad * 2);
            pr &= cv::Rect(0, 0, src.cols, src.rows);
            cv::Mat crop = src(pr).clone();
            cv::Mat cmask = mask(pr);
            cv::Mat cut;
            cv::cvtColor(crop, cut, cv::COLOR_BGR2BGRA);
            std::vector<cv::Mat> ch;
            cv::split(cut, ch);
            ch[3] = cmask;
            cv::merge(ch, cut);
            o.cutout = cut;
        }

        // 逐目标分析文字
        {
            wchar_t buf[512];
            const wchar_t* tone = hue < 0 ? L"低饱和(灰白)" :
                hue < 15 ? L"红" : hue < 30 ? L"橙红" : hue < 50 ? L"橙黄" :
                hue < 70 ? L"黄" : hue < 150 ? L"绿" : hue < 190 ? L"青" :
                hue < 265 ? L"蓝" : L"紫红";
            int diffPt = (int)std::lround((s1 - s2) * 100.0);
            if (diffPt >= 22)
                swprintf_s(buf,
                    L"主色为%s(色相%.0f°/饱和%.0f%%)，圆度%.2f、坚实度%.2f，面积占比%.1f%%；"
                    L"与次优类别「%s」分差 %d 个百分点，判定较可靠。",
                    tone, hue < 0 ? 0.0 : hue, sat / 2.55, circ, solid, areaRatio * 100.0,
                    CatName(secondCat), diffPt);
            else
                swprintf_s(buf,
                    L"主色为%s(色相%.0f°/饱和%.0f%%)，圆度%.2f、坚实度%.2f，面积占比%.1f%%；"
                    L"与次优类别「%s」分差仅 %d 个百分点，特征区分度不足，建议人工复核。",
                    tone, hue < 0 ? 0.0 : hue, sat / 2.55, circ, solid, areaRatio * 100.0,
                    CatName(secondCat), diffPt);
            o.analysis = buf;
        }

        objs.push_back(o);
        }
    }

    // 按面积排序、编号、截断
    std::sort(objs.begin(), objs.end(), [](const DetObject& a, const DetObject& b)
              { return a.areaRatio > b.areaRatio; });
    if ((int)objs.size() > cfg.maxObjects) objs.resize(cfg.maxObjects);
    for (int i = 0; i < (int)objs.size(); ++i) objs[i].index = i + 1;

    // ---------- 6. 叠加绘制 ----------
    cv::Mat tint = src.clone();
    for (auto& o : objs)
        tint.setTo(CatColorBGR(CatIndexFromName(o.category)), o.mask);
    cv::Mat vis;
    cv::addWeighted(src, 0.68, tint, 0.32, 0, vis);
    for (auto& o : objs)
    {
        std::vector<std::vector<cv::Point>> one{ o.contour };
        cv::drawContours(vis, one, 0, CatColorBGR(CatIndexFromName(o.category)), 2, cv::LINE_AA);
        cv::rectangle(vis, o.box, CatColorBGR(CatIndexFromName(o.category)), 1, cv::LINE_AA);
    }
    AnnotateLabels(vis, objs, cfg.drawLabels);
    res.annotated = vis;

    // ---------- 7. 汇总分析 ----------
    double sumArea = 0, sumConfArea = 0;
    for (auto& o : objs)
    {
        sumArea += o.areaRatio;
        sumConfArea += o.areaRatio * o.confidence;
    }
    res.overallConf = sumArea > 1e-6 ? sumConfArea / sumArea : 0.0;
    res.objects = objs;
    res.ok = !objs.empty();
    res.elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    int high = 0;
    for (auto& o : objs) if (o.confidence * 100.0 >= cfg.confThreshold) high++;

    wchar_t sbuf[512];
    if (objs.empty())
    {
        swprintf_s(sbuf, L"未分割出满足面积阈值(%d‰)的目标，图像分辨率 %dx%d，耗时 %.0f ms。",
                   cfg.minAreaPermille, src.cols, src.rows, res.elapsedMs);
    }
    else
    {
        swprintf_s(sbuf,
            L"共分割出 %d 个目标，面积加权综合可信度 %.0f%%，其中 %d 个达到置信度阈值 %d%%，"
            L"%d 个需人工复核；耗时 %.0f ms。",
            (int)objs.size(), res.overallConf * 100.0, high, cfg.confThreshold,
            (int)objs.size() - high, res.elapsedMs);
    }
    res.summary = sbuf;
    BuildTips(objs, res.overallConf, cfg.confThreshold, res.tips);

    return res;
}