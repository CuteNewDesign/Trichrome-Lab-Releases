# Trichrome Lab 0.6 · Mac 构建与验证

应用面向 Apple Silicon，最低部署版本为 macOS 14.0。打开独立的 `Trichrome Lab.app` 即可运行。请先退出旧版，避免多个进程同时访问任务、校准记录或 USB 光源。默认构建采用本地 ad hoc 签名，未经 Apple 公证。

## 构建

使用当前分支的完整源码。安装 Apple Command Line Tools，准备能用 venv 和 pip 的 Python 3.10 或更高版本。安装编译依赖时需要联网，运行成品不要求安装开发工具、Homebrew、Qt 或 Adobe DNG Converter。

在仓库根目录执行以下命令。源码路径可以包含空格，独立构建目录使用无空格的绝对路径。若有多个 Python，可先用 `export PYTHON=/absolute/path/to/python3` 指定解释器。

```bash
root="$HOME/Library/Caches/TrichromeLab/mac-06"
bash tools/prepare_macos14.sh "$root"
SOFTLOAF_PACKAGE_APP_ONLY=1 bash tools/build_macos14.sh "$root"
```

- 脚本安装独立的 CMake、Ninja、pkgconf、aqtinstall 和 Qt 6.10.2，包含 Qt Quick、QtQuick.Shapes、Quick Controls、Quick Dialogs、Widgets 和 SerialPort。使用 xcrun 选择 SDK，可用 SOFTLOAF_MACOS_SDK 显式指定。默认采用 arm64、C++20 和 Objective-C++20。
- 八份图像库源码通过 SHA-256 核验。OpenCV 5.0.0、LibRaw 0.22.3、LittleCMS 2.19.1、TIFF 4.7.2、libjpeg-turbo 3.2.0、WebP 1.6.0、XZ 5.8.3 和 Zstandard 1.5.7 编译至独立前缀。Mac 使用线程安全的 raw_r，禁用 OpenMP。
- 从旧版升级时先重新运行 `prepare_macos14.sh`。构建脚本在独立副本中应用与 Windows 相同的哈苏 X2D 四张合成 FFF 解码修复，保留原始源码。可用 `--studio-verify <新建的输出目录> fff <原始FFF绝对路径>` 生成预览截图和 16 位 TIFF，跨平台对照有无横纹。仅返回成功不能排除解码异常。
- 默认应用构建目录为 `$root/app-build-06`。通过 SOFTLOAF_APP_BUILD_DIR 可另选新目录，建议不同分支和 SDK 分开。如果已有同版本依赖，可把 root 指向原依赖目录，并为新版使用独立的应用构建目录。不要复用 Windows 缓存。日志在 `$root/logs`。
- 选择日志中 `package-macos: verified app` 的副本，位于 `packaged.*/Trichrome Lab.app`。同级 CMake 构建原件仍依赖本机工具链。发布副本会检查 arm64、最低系统版本、Qt 插件、非系统依赖和代码签名。
- Qt 工具可能报告可选的 Mimer 驱动缺少运行库。应用只保留 SQLite，排除额外数据库驱动后重新验证整个包。

## 快速复测与打包

```bash
export PATH="$root/venv/bin:$PATH"
build="$root/app-build-06"
cmake --build "$build" --parallel 4
TMPDIR="$root/test-tmp" ctest --test-dir "$build" --output-on-failure
SOFTLOAF_PACKAGE_APP_ONLY=1 bash tools/package_macos_dmg.sh "$build"
```

- 使用 `SOFTLOAF_SKIP_PACKAGE=1` 可以在全流程中只编译和测试。省略 `SOFTLOAF_PACKAGE_APP_ONLY` 时还会生成 DMG。安装可选的 `packaging/macos/requirements.txt` 可获得自定义 Finder 布局。镜像版本取自应用 Info.plist，若显式设置 SOFTLOAF_TRICHROME_VERSION，必须与应用版本一致。打包拒绝覆盖同名镜像。
- `input_icc` 验证 RGB 配置和浮点转换。`export_integration` 另测 DCP 精度、曲线和机型。`studio_synthetic_profiles` 通过工作台验证加载、拒绝、重用、两种三拍 TIFF、单拍 TIFF 和嵌入 DNG。它也会切换左下角的黑灰色、灰色和岩灰，核对默认岩灰、选择状态、设置恢复、预览和直方图数据，并验证底栏布局、自动导出开关和联机目录。升级复查时，确认旧版浅灰色设置回退到岩灰，右栏只有「输出」和「配方」两个页签，且「输出」页包含「文件与命名」。
- `studio_synthetic_titlebar` 检查中英文顶栏、窗口缩放和关闭取消。`studio_synthetic_filmnav` 检查三帧胶片筛选、计数、前后切帧及导出勾选。CTest 默认离屏运行，验证镜像时再使用 Cocoa 实测。AppKit 三色按钮由系统绘制，应用内部截图只显示为其预留的区域。
- `studio_synthetic_tether` 用临时目录验证联机自动接收新图、按需导入已有文件、拒绝使用输出目录以及关闭自动导出时不写出图片。`studio_synthetic_profiles` 同时检查校准和镜头等面板切换不改变预览。
- 独立平场使用带模拟机身与镜头元数据的合成 DNG，检查白光、混白、三拍、过曝拒绝、配方、原生旁路与热目录批量导出。实拍校验继续使用 Studio 文档的 ARW 文件约定。
- `studio_optics` 使用内置镜头库核对自动匹配、手选范围、平场和开关。`studio_synthetic_chartview` 用合成混白 DNG 核对校准预览和文件详情弹窗。`raw_orientation` 用不同拍摄白平衡的合成 DNG 分别检查预览变换和原始线性值。
- CTest 的 `studio_lightguide` 检查两倍缩放、小窗口、双语、相机和拍法选择、灯值预设及设备控制窗口。`studio_lightsim` 使用临时合成 DNG 检查独立复测、存档、平衡及失效。其余合成测试覆盖 TIFF、DNG、联机目录、队列和预览。测试通过独立配置运行，不向设备下发灯值。
- 可用 `bash tools/verify_macos_dmg.sh /path/to/file.dmg /path/to/new-screenshots` 验证镜像中的应用。脚本会挂载镜像，在临时目录复制一份，卸载后打开原生窗口并保存测试截图。
- 原始相机兼容性测试需要 SOFTLOAF_TRICHROME_RAW_FIXTURE_ROOT 指向符合 `tests/fixtures/raw_compat_manifest.tsv` 的本机目录，缺失时明确跳过。实物设备、掉电记忆、真实单色机、外接盘、NAS 和最低支持系统要在对应环境中验收。合成测试不能确定真实色彩精度。
