# 生活垃圾分类可视化系统（C++ / OpenCV）

基于 **C++ + OpenCV + Win32 + GDI+** 的桌面程序，用于对生活垃圾图片/视频做**多目标分割与四分类**，并提供识别工作台、日志记录、数据分析、参数配置四个页面。日志、参数、处理后图片全部**按日期分目录持久化**。

> 检测部分为**经典图像处理 + 规则打分**（不含深度学习模型），界面上展示的分数如实标注为「综合可信度 / 多特征分类」。

---

## 1. 功能总览

| 页面 | 主要能力 |
|---|---|
| ① 识别工作台 | 上传图片/视频；一张图识别多个垃圾目标；逐目标分割图展示（透明底抠图）；显示置信度并自动生成准确率分析；鼠标滚轮缩放、左键拖动平移、右键旋转、双击复位 |
| ② 日志与记录 | 按级别过滤的运行日志；今日识别记录列表（点击直达处理后图片）；4 个统计指标 |
| ③ 数据分析 | 今日分类柱状图、累计占比环形图、近 7 日折线、置信度直方图；页内可直接改参数并保存/重跑 |
| ④ 参数配置 | 数据根目录、日志子目录、图片子目录；保存行为开关；识别参数；目录结构预览 |

**持久化**：`<数据根>\<yyyy-MM-dd>\{images,segments,logs,params}` + 当日 `records.csv`、`objects.csv`。

---

## 2. 环境要求

| 项 | 版本 / 说明 |
|---|---|
| 操作系统 | Windows 10 / 11（x64） |
| 编译器 | Visual Studio 2022/2026（MSVC，toolset v145），C++20 |
| OpenCV | 5.1.0，默认安装于 `E:\opencv`（Windows 预编译包，**不含 contrib**） |
| 其他 | 无第三方 UI 库；界面为 Win32 + GDI+ 自绘 |

OpenCV 路径在 `WindowsProject1.vcxproj` 的属性 `<OpenCVRoot>` 中配置，换机器时只改这一处。

---

## 3. 编译

在“Developer PowerShell for VS”中，或直接用完整路径调用 MSBuild：

```powershell
# 先结束正在运行的实例，否则链接会报 LNK1168（exe 被占用）
Stop-Process -Name WindowsProject1 -ErrorAction SilentlyContinue

& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
  "C:\Users\zjl15\Desktop\C#\opencv\WindowsProject1\WindowsProject1\WindowsProject1.vcxproj" `
  /p:Configuration=Debug /p:Platform=x64 /m /v:m /nologo
```

产物路径（注意是**嵌套**的 `WindowsProject1\x64\Debug`）：

```
C:\Users\zjl15\Desktop\C#\opencv\WindowsProject1\WindowsProject1\x64\Debug\WindowsProject1.exe
```

编译后事件会自动把 `opencv_world510(d).dll`、`opencv_videoio_ffmpeg510_64.dll`、`opencv_videoio_msmf510_64(d).dll` 拷到 exe 同目录，可直接双击运行。

---

## 4. 运行

```powershell
# 常规启动
.\WindowsProject1.exe

# 带图启动：直接进入识别页并自动识别（便于批处理 / 联调）
.\WindowsProject1.exe "D:\photo.jpg"
```

数据默认写到 **exe 同目录** 的 `GarbageData\`；可在「参数配置」页修改数据根目录、日志子目录、图片子目录，配置保存在 exe 同目录的 `garbage_config.ini`。

---

## 5. 文档目录

| 文档 | 内容 |
|---|---|
| [01_用户使用文档.md](01_用户使用文档.md) | 四个页面的逐项操作说明、鼠标手势、常见问题 |
| [02_项目结构文档.md](02_项目结构文档.md) | 源码结构、模块职责、数据目录与文件格式、运行时序 |
| [03_代码帮助文档.md](03_代码帮助文档.md) | 结构体 / 类 / 函数的 API 参考（含参数与返回值说明） |
| [04_代码使用示例.md](04_代码使用示例.md) | 复用检测引擎与数据层的示例代码（含独立控制台程序） |
| [05_算法说明.md](05_算法说明.md) | 分割流水线、特征与打分公式、参数含义、调参与已知局限 |
| [06_开发维护指南.md](06_开发维护指南.md) | 编码与注释规范、扩展新页面/新分类/接入 DNN 的步骤、踩坑清单 |
| [CHANGELOG.md](CHANGELOG.md) | 版本与修改记录 |
| [Doxyfile](Doxyfile) | Doxygen 配置，可一键生成 HTML 代码文档 |

---

## 6. 源码一览（12 个文件）

```
WindowsProject1/
├─ WindowsProject1.cpp      程序入口 / 主窗口 / 画布缩放 / 命令分发 / 定时器
├─ Pages.h                  页面枚举、控件 id、DetectView / VideoState / App 类声明
├─ Ui.h / Ui.cpp            自绘控件与图表库（GDI+）
├─ AppState.h / .cpp        配置 / 日志 / CSV / 历史统计 / 按日期持久化
├─ Detector.h / .cpp        分割 + 分类引擎
├─ PageDetect.cpp           识别工作台页面
├─ PageLogs.cpp             日志与记录页面
├─ PageCharts.cpp           数据分析页面
└─ PageSettings.cpp         参数配置页面 + 文件夹选择
```
