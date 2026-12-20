# 生活垃圾分类可视化系统

C++ + OpenCV 4/5 + Win32 + GDI+ 的 Windows 桌面程序：上传图片或视频，自动分割出多个生活垃圾目标、给出四分类结果与综合可信度，并提供日志记录、数据图表与参数配置四个页面；日志、参数、处理后图片按日期分目录持久化。

## 快速开始

1. **依赖**：Visual Studio（MSVC v145 / C++20）、OpenCV 5.1.0（默认 `E:\opencv`，可在 `WindowsProject1\WindowsProject1.vcxproj` 的 `<OpenCVRoot>` 修改）。
2. **编译**：

   ```powershell
   Stop-Process -Name WindowsProject1 -ErrorAction SilentlyContinue
   & "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" `
     ".\WindowsProject1\WindowsProject1.vcxproj" /p:Configuration=Debug /p:Platform=x64 /m /v:m /nologo
   ```

3. **运行**：

   ```
   WindowsProject1\x64\Debug\WindowsProject1.exe              常规启动
   WindowsProject1\x64\Debug\WindowsProject1.exe "D:\photo.jpg"   带图启动，自动识别
   ```

4. **数据位置**：`WindowsProject1\x64\Debug\GarbageData\<yyyy-MM-dd>\{images,segments,logs,params}`。

## 文档

| 文档 | 内容 |
|---|---|
| [docs/README.md](docs/README.md) | 总览、环境、编译、运行、文档索引 |
| [docs/01_用户使用文档.md](docs/01_用户使用文档.md) | 四页面操作说明、鼠标手势、常见问题 |
| [docs/02_项目结构文档.md](docs/02_项目结构文档.md) | 源码结构、模块职责、数据目录与文件格式 |
| [docs/03_代码帮助文档.md](docs/03_代码帮助文档.md) | API 参考（结构体 / 类 / 函数） |
| [docs/04_代码使用示例.md](docs/04_代码使用示例.md) | 脱离界面的复用示例与编译命令 |
| [docs/05_算法说明.md](docs/05_算法说明.md) | 分割流水线、特征与打分、调参、已知局限 |
| [docs/06_开发维护指南.md](docs/06_开发维护指南.md) | 编码/注释规范、扩展步骤、踩坑清单 |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 版本记录 |
| [docs/Doxyfile](docs/Doxyfile) | `doxygen docs\Doxyfile` 生成 HTML 代码文档 |

## 目录

```
WindowsProject1\                工程根
├─ README.md                    本文件
├─ docs\                        全部文档
└─ WindowsProject1\             源码工程（12 个源文件 + vcxproj）
```

> 检测为经典图像处理 + 规则打分，不含深度学习模型；界面上的分数标注为「综合可信度」。
