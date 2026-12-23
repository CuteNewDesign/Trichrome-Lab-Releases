# Trichrome Lab 0.6

胶片翻拍与数字化工具，支持单张 RAW 转档、RGB 三色合成、光源校准和批量导出。提供中文与英文界面。

Film digitization for single RAW captures and three-shot RGB composites, with light calibration and batch export. Available in English and Chinese.

| 下载安装 · Download | 系统要求 · Requirements |
| :--- | :--- |
| **[Windows 版 · x64 (.exe)](https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/releases/latest/download/Trichrome-Lab-Windows-x64-Setup.exe)** | Windows 10 (1809+) / Windows 11 · x64 |
| **[Mac 版 · Apple Silicon (.dmg)](https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/releases/latest/download/Trichrome-Lab-macOS-arm64.dmg)** | macOS 14+ · Apple Silicon (M 系列，非 Intel / No Intel support) |

Windows 运行安装程序；Mac 打开磁盘映像，将应用拖入“应用程序”。[0.6 正式版说明](docs/RELEASE-0.6.md#中文--06-正式版)

On Windows, run the installer. On Mac, open the disk image and drag the app to Applications. [0.6 release notes](docs/RELEASE-0.6.md#english--06-stable-release)

[完整发布记录 · Releases](https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/releases) · [校验文件 · SHA-256](https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/releases/latest/download/SHA256SUMS.txt) · [问题反馈 · Issues](https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/issues)

![Trichrome Lab 工作区：预览、缩略图和批量导出 · Workspace with sample images](screenshots/studio-filmnav.png)

## 从拍摄到导出

1. **导入**　白光或 RGB 混光拍摄选单张 RAW；依次用红、绿、蓝光拍摄的三张原片选三通道合成。可设置联机目录自动导入。
2. **校准**　按光源或片基调整灯值。用校准预设或外部 DCP、ICC 配置处理颜色，按需开启镜头校正和独立平场。
3. **导出**　旋转、裁切并检查预览，勾选要转档的画面，批量导出 16 位 TIFF。

## From capture to export

1. **Import.** Choose a single RAW for white or mixed RGB light, or combine three exposures taken in R → G → B order. Set a watched folder to import new captures automatically.
2. **Calibrate.** Balance the light against the bare panel or film base. Apply a calibration preset or an external DCP or ICC profile. Enable lens and flat-field corrections as needed.
3. **Export.** Rotate and crop, check the preview, then select frames to export as 16-bit TIFFs in one batch.

| 光源校准 · Light calibration | 设备控制 · Device control |
| :---: | :---: |
| ![RGB 混光校准](screenshots/studio-panel.png) | ![AIR 设备控制界面](screenshots/studio-device.png) |

RGB AIR 支持联机控制，RGB PRO 请在灯板上手动调节。截图来自 Windows 版，主工作区使用演示图像。

Control RGB AIR from the app or adjust RGB PRO manually on the light panel. Screenshots show the Windows interface with sample images in the workspace.

[工作区与三拍配组](STUDIO-0.5-ZH.md) · [光源校准指南](docs/LIGHT-CALIBRATION-ZH.md) · [源码与构建 · Build instructions](BUILD.md)

## 源码与许可 · Source and license

Trichrome Lab 基于 [SoftLoaf-Trichrome](https://github.com/Flemyng1999/SoftLoaf-Trichrome) 修改开发，并非上游官方发行版。应用源码按 [GNU GPL v3](LICENSE) 发布。详见 [源码归属](SOURCE_ATTRIBUTION.md) 和 [第三方说明](THIRD_PARTY_NOTICES.md)。

Trichrome Lab is a modified version of [SoftLoaf-Trichrome](https://github.com/Flemyng1999/SoftLoaf-Trichrome), not an official upstream release. The application source is available under the [GNU GPL v3](LICENSE). See [source attribution](SOURCE_ATTRIBUTION.md) and [third-party notices](THIRD_PARTY_NOTICES.md).
