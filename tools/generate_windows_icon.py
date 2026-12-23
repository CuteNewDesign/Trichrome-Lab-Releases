#!/usr/bin/env python3
"""Generate the maximized, fully opaque Windows taskbar/application icon."""

from pathlib import Path

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "resources" / "TrichromeLabIconRounded.png"
WINDOWS_PNG = ROOT / "resources" / "TrichromeLabIconWindows.png"
WINDOWS_ICO = ROOT / "resources" / "AppIcon.ico"


def main() -> None:
    source = Image.open(SOURCE).convert("RGBA")
    alpha_bounds = source.getchannel("A").getbbox()
    if alpha_bounds is None:
        raise RuntimeError(f"Icon source is fully transparent: {SOURCE}")

    cropped = source.crop(alpha_bounds)
    side = max(cropped.size)
    square = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    square.alpha_composite(
        cropped,
        ((side - cropped.width) // 2, (side - cropped.height) // 2),
    )
    square = square.resize((1024, 1024), Image.Resampling.LANCZOS)

    # Windows taskbar: no transparent margin or transparent rounded corners.
    # The artwork reaches every canvas edge, so Windows cannot shrink it again
    # because of asset-side padding.
    opaque = Image.alpha_composite(
        Image.new("RGBA", square.size, (0, 0, 0, 255)), square
    )
    opaque.save(WINDOWS_PNG, "PNG", optimize=True)
    opaque.save(
        WINDOWS_ICO,
        "ICO",
        sizes=[
            (16, 16),
            (20, 20),
            (24, 24),
            (32, 32),
            (40, 40),
            (48, 48),
            (64, 64),
            (96, 96),
            (128, 128),
            (256, 256),
        ],
        bitmap_format="png",
    )
    print(f"Windows PNG: {WINDOWS_PNG}")
    print(f"Windows ICO: {WINDOWS_ICO}")


if __name__ == "__main__":
    main()
