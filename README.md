# Trichrome Lab 0.6

**Film digitization for Windows and macOS** · **胶片翻拍与数字化**

Convert a single RAW capture or combine three exposures taken under red, green and blue light. Calibrate your light source, review each frame and batch-export 16-bit TIFFs.

将单张 RAW 转档，或把红、绿、蓝光下分别拍摄的三张原片合成为彩色图像。从光源校准、逐帧预览到批量导出 16 位 TIFF，都可以在同一个工作区完成。

## Download · 下载安装

| Installer · 安装包 | Requirements · 系统要求 | Installation · 安装方式 |
| :--- | :--- | :--- |
| **[Windows x64 · EXE](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/releases/latest/download/Trichrome-Lab-Windows-x64-Setup.exe)** | Windows 10 (1809+) / Windows 11 | Run the installer.<br>运行安装程序，按提示安装。 |
| **[macOS Apple Silicon · DMG](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/releases/latest/download/Trichrome-Lab-macOS-arm64.dmg)** | macOS 14+ · Apple silicon only<br>仅支持 M 系列芯片，不支持 Intel Mac | Drag Trichrome Lab to Applications.<br>打开磁盘映像，将应用拖入“应用程序”。 |
| **[macOS Intel 兼容版 · DMG](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/releases/latest/download/Trichrome-Lab-macOS-Intel-Universal2.dmg)** | macOS 14+ · Universal 2<br>Intel Mac / Apple Silicon | On Intel Macs, choose this DMG and drag the app to Applications.<br>Intel Mac 请选择此包，将应用拖入“应用程序”。 |

[Release notes · 版本说明](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/releases/tag/v0.6)　·　[SHA-256 · 文件校验](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/releases/latest/download/SHA256SUMS.txt)　·　[All releases · 历史版本](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/releases)

## Workspace · 工作区

![Trichrome Lab 0.6 in English with a RAW preview, histogram and filmstrip · 英文工作区、RAW 预览、直方图与缩略图](screenshots/studio-filmnav.png)

*Windows interface with sample images. Switch between English and 中文 at the bottom right.*<br>
*截图来自 Windows 版，使用演示图像。点击右下角的 English 或中文即可切换语言。*

| English | 中文 |
| :--- | :--- |
| **Import** · Choose Single RAW for white or mixed RGB light. For three-shot capture, use the R → G → B sequence. A tether folder can import new files automatically. | **导入** · 白光或 RGB 混光拍摄选单张 RAW；三通道合成按红 → 绿 → 蓝的顺序拍摄。设置联机目录后，新文件会自动导入。 |
| **Calibrate** · Balance the light against the bare panel or film base. Apply a CCM preset or an external DCP or ICC profile. Enable lens and flat-field corrections as needed. | **校准** · 以光源或片基为基准调节灯值。使用 CCM 预设或载入外部 DCP、ICC 配置，按需启用镜头校正和独立平场。 |
| **Export** · Rotate and crop, check the preview and select frames in the filmstrip. Choose **Export selected** to process them together. | **导出** · 旋转、裁切并检查预览，在缩略图栏勾选需要的画面，点击 **导出所选** 批量转档。 |

## RGB lighting · RGB 光源

| Light calibration · 光源校准 | Device control · 设备控制 |
| :---: | :---: |
| ![Calibrating mixed RGB light with one RAW · RGB 混光单张校准](screenshots/studio-panel.png) | ![RGB AIR controls and presets · RGB AIR 控制与预设](screenshots/studio-device.png) |

Control **RGB AIR** over USB. For **RGB PRO**, adjust the light panel manually and enter the levels in Trichrome Lab.

**RGB AIR** 支持 USB 联机控制。使用 **RGB PRO** 时，请在灯板上手动调光，再将实际灯值填入软件。

## Resources · 资料与反馈

[Quick start · 快速上手](docs/RELEASE-0.6.md)　·　[Report an issue · 问题反馈](https://github.com/CuteNewDesign/Trichrome-Lab-Releases/issues)　·　[Build instructions · 源码构建](BUILD.md)

| English | 中文 |
| :--- | :--- |
| [Workspace and three-shot RGB grouping](docs/WORKSPACE-EN.md) | [工作区与三拍配组](STUDIO-0.5-ZH.md) |
| [RGB light calibration](docs/LIGHT-CALIBRATION-EN.md) | [RGB 光源校准指南](docs/LIGHT-CALIBRATION-ZH.md) |

## Source and license · 源码与许可

Trichrome Lab is a modified version of [SoftLoaf-Trichrome](https://github.com/Flemyng1999/SoftLoaf-Trichrome), not an official upstream release. Its application source is distributed under the [GNU GPL v3](LICENSE).

Trichrome Lab 基于 SoftLoaf-Trichrome 修改开发，并非上游官方发行版。应用源码按 GNU GPL v3 发布。

[Source attribution · 源码归属](SOURCE_ATTRIBUTION.md)　·　[Third-party notices · 第三方说明](THIRD_PARTY_NOTICES.md)
