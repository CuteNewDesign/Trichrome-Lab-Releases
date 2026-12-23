#!/usr/bin/env python3
"""Build a drag-install DMG with instructions visible before the app can run.

Install packaging/macos/requirements.txt for the custom Finder layout.
The fallback uses only the macOS tools and the Python standard library.
"""
import argparse
import os
import pathlib
import plistlib
import subprocess
import tempfile


def cjk_font():
    override = os.environ.get("SOFTLOAF_DMG_FONT")
    if override:
        return override
    candidates = [pathlib.Path("/System/Library/Fonts/PingFang.ttc")]
    candidates += sorted(pathlib.Path("/System/Library/AssetsV2").glob(
        "com_apple_MobileAsset_Font*/*.asset/AssetData/PingFang.ttc"))
    for path in candidates:
        if path.is_file():
            return str(path)
    raise RuntimeError("Chinese font missing; set SOFTLOAF_DMG_FONT to a CJK font file")


def make_background(path, version, font_path):
    from PIL import Image, ImageDraw, ImageFont

    # Render at 2x and downsample for smooth text in Finder's 840x710-point view.
    canvas = Image.new("RGB", (1680, 1420), "#f4f3ef")
    draw = ImageDraw.Draw(canvas)

    def label(x, y, text, size=19, fill="#292a2d"):
        font = ImageFont.truetype(font_path, size * 2)
        draw.text((x * 2, y * 2), text, font=font, fill=fill)

    label(36, 25, f"Trichrome Lab {version}", 32)
    label(37, 75, "Apple Silicon · macOS 14+", 17, "#6b6c70")
    # App and Applications icons are placed here by Finder, not rasterized.
    draw.line([(370 * 2, 167 * 2), (464 * 2, 167 * 2)], fill="#c95d49", width=7)
    draw.line([(447 * 2, 151 * 2), (464 * 2, 167 * 2), (447 * 2, 183 * 2)],
              fill="#c95d49", width=7)
    label(36, 277, "1  将 App 拖入 Applications，再从应用程序中打开。", 21)
    label(60, 311, "Drag the app into Applications, then open it from there.", 17, "#6b6c70")
    draw.rounded_rectangle((36 * 2, 361 * 2, 804 * 2, 534 * 2), radius=26,
                           fill="#ffffff", outline="#dedbd5", width=2)
    label(54, 374, "2  若首次打开被系统阻止，请确认来源后前往：", 20)
    label(78, 410, "系统设置 → 隐私与安全性 → 仍要打开", 23, "#b44430")
    label(78, 449, "System Settings → Privacy & Security → Open Anyway", 17, "#b44430")
    label(78, 483, "先尝试打开 App，再按系统提示允许运行。", 17, "#6b6c70")
    label(36, 586, "详细步骤见右侧《安装说明》", 19)
    label(36, 620, "Open the installation guide for detailed steps.", 16, "#6b6c70")
    canvas.resize((840, 710), Image.Resampling.LANCZOS).save(path)


def simple_dmg(output, volume, app, guide):
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        stage = pathlib.Path(temp)
        subprocess.run(["ditto", app, stage / app.name], check=True)
        (stage / guide.name).write_bytes(guide.read_bytes())
        (stage / "Applications").symlink_to("/Applications")
        subprocess.run(["hdiutil", "create", "-format", "UDZO", "-fs", "HFS+",
                        "-volname", volume, "-srcfolder", stage, output], check=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("app", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("version")
    args = parser.parse_args()
    app = args.app.resolve(strict=True)
    output = args.output.resolve()
    if output.exists():
        raise FileExistsError(f"Refusing to overwrite {output}")
    with (app / "Contents/Info.plist").open("rb") as stream:
        info = plistlib.load(stream)
    if info["CFBundleShortVersionString"] != args.version:
        raise ValueError("DMG version does not match the application")
    repo = pathlib.Path(__file__).resolve().parent.parent
    assets = app.parent / "installer-assets"
    assets.mkdir(exist_ok=True)
    guide_name = "安装说明 · Install.html"
    guide = assets / guide_name
    text = (repo / "packaging/macos/Install.html").read_text(encoding="utf-8")
    text = text.replace("Trichrome Lab", app.stem)
    if os.environ.get("SOFTLOAF_CODESIGN_IDENTITY", "-") not in ("", "-"):
        text = text.replace("此版本采用本地 Ad Hoc 签名，未经过 Apple 公证。", "")
        text = text.replace(" This version is ad hoc signed and is not notarized by Apple.", "")
    guide.write_text(text, encoding="utf-8")
    volume = f"Trichrome Lab {args.version}"
    try:
        import dmgbuild
        font = cjk_font()
        background = assets / "installation-background.png"
        make_background(background, args.version, font)
    except (ImportError, RuntimeError, OSError) as error:
        print(f"Custom Finder layout unavailable ({error}). Using hdiutil.")
        simple_dmg(output, volume, app, guide)
        return
    dmgbuild.build_dmg(str(output), volume, settings={
        "format": "UDZO",
        "filesystem": "HFS+",
        "files": [str(app), str(guide)],
        "symlinks": {"Applications": "/Applications"},
        "background": str(background),
        "window_rect": ((120, 120), (840, 710)),
        "default_view": "icon-view",
        "show_toolbar": False,
        "show_status_bar": False,
        "show_sidebar": False,
        "show_pathbar": False,
        "show_tab_view": False,
        "show_icon_preview": False,
        "icon_size": 100,
        "text_size": 14,
        "arrange_by": None,
        "icon_locations": {app.name: (220, 167), "Applications": (620, 167),
                           guide_name: (719, 604)},
    })


if __name__ == "__main__":
    main()
