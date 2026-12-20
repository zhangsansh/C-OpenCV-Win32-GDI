// =============================================================================
//  Detector.h  --  生活垃圾检测引擎对外接口
// -----------------------------------------------------------------------------
//  项目 : 生活垃圾分类可视化系统（C++ / OpenCV / Win32 + GDI+）
//  职责 : 声明"单张图片 -> 多个垃圾目标"的分割与分类结果结构，
//         以及 det 命名空间下对外的分析 / 图像读写 / 类别工具函数。
//  实现 : Detector.cpp
//  依赖 : OpenCV（core / imgproc / imgcodecs）、AppState.h 中的 Config
//
//  说明 : 本工程使用"经典图像处理 + 规则打分"实现检测，不含深度学习模型；
//         对外暴露的分数称为"综合可信度"，不等同于神经网络模型精度。
// =============================================================================
#pragma once
#include <opencv2/opencv.hpp>
#include <string>
#include <vector>
#include "AppState.h"

// -----------------------------------------------------------------------------
// 单个被分割出的生活垃圾目标
// 由 det::Analyze() 填充，供界面展示（标注框、分割画廊、逐目标分析）与持久化使用。
// -----------------------------------------------------------------------------
struct DetObject
{
    int          index = 0;          // 目标序号，1 开始（按面积从大到小）
    cv::Rect     box;                // 外接矩形（原图坐标）
    std::vector<cv::Point> contour;  // 轮廓点（原图坐标）
    cv::Mat      mask;               // 前景掩膜，整图尺寸 CV_8U（0 / 255）
    cv::Mat      cutout;             // 抠图，BGRA 四通道（A = mask），用于分割画廊与落盘
    std::wstring category;           // 类别：可回收物 / 厨余垃圾 / 有害垃圾 / 其他垃圾
    std::wstring subtype;            // 细分猜测，如"塑料瓶""易拉罐""纸张/纸盒"
    double       confidence = 0;     // 综合可信度 0..1
    double       areaRatio  = 0;     // 面积占整图比例 0..1
    double       circularity = 0;    // 圆度 4*pi*A/P^2（0..1，越接近 1 越圆）
    double       solidity    = 0;    // 坚实度 A/凸包面积（0..1，越接近 1 越方整）
    double       meanHue     = 0;    // 主色相 0..360（按饱和度加权的圆均值）
    double       meanSat     = 0;    // 平均饱和度 0..255
    std::wstring analysis;           // 逐目标中文分析文字（含与次优类别的分差）
};

// -----------------------------------------------------------------------------
// 一次识别的完整结果
// -----------------------------------------------------------------------------
struct DetectResult
{
    bool         ok = false;         // 是否至少得到一个目标
    cv::Mat      annotated;          // 叠加图（BGR）：掩膜着色 + 轮廓 + 中文标签
    std::vector<DetObject> objects;  // 目标列表（已按面积降序、按 maxObjects 截断）
    double       overallConf = 0;    // 面积加权综合可信度 0..1
    double       elapsedMs   = 0;    // 本次分析耗时（毫秒）
    int          width = 0, height = 0;   // 参与分析的分辨率
    std::wstring summary;            // 整体分析文字
    std::vector<std::wstring> tips;  // 调参 / 复核建议
};

// -----------------------------------------------------------------------------
// 检测引擎命名空间
// -----------------------------------------------------------------------------
namespace det
{
    /// @brief  对单张 BGR 图执行"前景分割 + 多特征分类"。
    /// @param  bgr 输入图像（cv::COLOR_BGR2xxx 之前的 8UC3 BGR）。
    /// @param  cfg 识别参数（最小面积、置信度阈值、最大目标数、处理分辨率上限等）。
    /// @return 识别结果；无目标时 ok=false，summary 中给出原因。
    /// @note   内部会将长边缩放到 cfg.maxImageSide（不小于 480）后处理。
    ///         算法步骤见 docs/05_算法说明.md。
    DetectResult Analyze(const cv::Mat& bgr, const Config& cfg);

    /// @brief  以宽字符路径读取图片（内部按二进制读入再 imdecode）。
    /// @param  path 支持中文路径的绝对 / 相对路径。
    /// @param  out  输出 BGR 图（失败时为空 Mat）。
    /// @return 成功返回 true。
    bool ReadImage(const std::wstring& path, cv::Mat& out);

    /// @brief  以宽字符路径写出图片（按扩展名选编码，默认 PNG）。
    /// @param  path 目标路径，目录需已存在；中文文件名安全。
    /// @param  img  8UC3 或 8UC4 图像。
    /// @return 成功返回 true。
    bool WriteImage(const std::wstring& path, const cv::Mat& img);

    /// @brief 取类别对应的 BGR 颜色（用于掩膜着色与轮廓）。
    /// @param catIndex 0=可回收物 1=厨余垃圾 2=有害垃圾 3=其他垃圾，越界按 3 处理。
    cv::Scalar CatColorBGR(int catIndex);

    /// @brief 取类别的中文名（宽字符常量，勿释放）。
    const wchar_t* CatName(int catIndex);

    /// @brief 由中文类别名反查下标；未知名称返回 3（其他垃圾）。
    int CatIndexFromName(const std::wstring& name);
}
