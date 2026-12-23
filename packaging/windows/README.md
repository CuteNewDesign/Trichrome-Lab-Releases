# Windows 安装包

安装包使用 Inno Setup 7 生成。先完成 Windows Release 构建并使用
`windeployqt` 准备完整运行目录，然后执行以下准备工作：

1. 在本目录旁准备 `app` 文件夹，放入 `Trichrome Lab.exe`、Qt/OpenCV/LibRaw
   运行库、QML 插件、`charts` 色卡目录、许可证、来源说明及对应源码压缩包。
   OpenCV 必须复制 `deps-windows-mingw-cache/bin` 下的完整发布版 DLL 集合，不能只依赖
   `windeployqt`；否则程序会在启动时报告 `libopencv_core4.dll` 等组件缺失。
2. 将 `resources/AppIcon.ico` 复制为本目录的 `AppIcon.ico`。
3. 根据输出目录调整 `Trichrome-Lab-Setup.iss` 中的 `OutputDir`，使用
   Inno Setup 7 的 `ISCC.exe` 编译该脚本。

0.6 正式版默认安装到 `%LOCALAPPDATA%\Programs\Trichrome Lab 0.6`，不要求管理员权限，
提供开始菜单入口、可选桌面快捷方式和标准卸载程序。运行库只在安装时释放，日常
启动直接运行已安装的程序，不再临时解压。
