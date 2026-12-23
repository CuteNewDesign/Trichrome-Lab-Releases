#!/usr/bin/env python3
"""Create synthetic LinearRaw DNGs for Studio workflows and flat-field checks.

    python3 tests/generate_studio_samples.py /tmp/new-studio-input
    python3 tests/generate_studio_samples.py /tmp/new-flat-input --flat flattri

These ramps exercise grouping, preview and export. They cannot validate camera
demosaicing, real exposure metadata, lens correction or calibration accuracy.
"""

import argparse
from pathlib import Path
from struct import pack


WIDTH, HEIGHT = 384, 256


def samples(role):
    # Three overlapping exposures have identical primary-channel samples
    # to the W reference, with attenuation in the two other channels.
    pixels = bytearray()
    for y in range(HEIGHT):
        for x in range(WIDTH):
            r = 6000 + x * 120
            g = 8000 + y * 160
            b = 14000 + (WIDTH - x) * 60 + (HEIGHT - y) * 40
            if role in ("R", "G", "B"):
                r, g, b = (v if c == role else v // 4
                           for c, v in zip("RGB", (r, g, b)))
            elif role == "RGB":
                r, g, b = r * 4 // 5, g * 3 // 4, b * 9 // 10
            elif role == "W2":
                r, b = b, r
            elif role == "W3":
                r, g = g, r
            pixels.extend(pack("<HHH", r, g, b))
    return pixels


def flat_samples(role):
    """Smooth radial falloff with a selectable dominant or clipped channel."""
    pixels = bytearray()
    for y in range(HEIGHT):
        for x in range(WIDTH):
            radius_squared = (x / (WIDTH - 1) - .5)**2 + (y / (HEIGHT - 1) - .5)**2
            v = int(28500 * (1 - radius_squared * .49))
            if role == "reject":
                pixel = v, 65535, v
            elif role in ("R", "G", "B"):
                pixel = tuple(v if c == role else v // 5 for c in "RGB")
            else:
                pixel = v, v * 11 // 10, v * 9 // 10
            pixels.extend(pack("<HHH", *pixel))
    return pixels


def ifd(tags, start):
    """Serialize one TIFF directory with absolute offsets for long values."""
    sizes = {1: 1, 2: 1, 3: 2, 4: 4, 5: 8, 10: 8}
    header = bytearray(pack("<H", len(tags)))
    extra_start = start + 6 + len(tags) * 12
    extra = bytearray()
    for tag, (kind, value) in sorted(tags.items()):
        header.extend(pack("<HHI", tag, kind, len(value) // sizes[kind]))
        if len(value) <= 4:
            header.extend(value.ljust(4, b"\0"))
        else:
            header.extend(pack("<I", extra_start + len(extra)))
            extra.extend(value)
            if len(extra) % 2:
                extra.append(0)
    return header + bytes(4) + extra


def dng(role, *, flat=False, optics=False, unknown_lens=False, captured=None):
    """Write a linear image with optional simulated camera and lens metadata."""
    pixels = flat_samples(role) if flat else samples(role)
    tags = {
        254: (4, pack("<I", 0)),
        256: (4, pack("<I", WIDTH)),
        257: (4, pack("<I", HEIGHT)),
        258: (3, pack("<3H", 16, 16, 16)),
        259: (3, pack("<H", 1)),
        262: (3, pack("<H", 34892)),  # LinearRaw
        270: (2, b"Synthetic Studio test ramp\0"),
        271: (2, b"Trichrome Test\0"),
        272: (2, b"Synthetic LinearRaw\0"),
        273: (4, pack("<I", 0)),  # Single strip, offset patched below.
        274: (3, pack("<H", 1)),
        277: (3, pack("<H", 3)),
        278: (4, pack("<I", HEIGHT)),
        279: (4, pack("<I", len(pixels))),
        284: (3, pack("<H", 1)),
        50706: (1, bytes((1, 4, 0, 0))),
        50707: (1, bytes((1, 1, 0, 0))),
        50708: (2, b"Trichrome Test Synthetic LinearRaw\0"),
        50714: (3, pack("<3H", 0, 0, 0)),
        50717: (4, pack("<3I", 65535, 65535, 65535)),
        # A fictitious XYZ sensor with an identity matrix and unit WB.
        50721: (10, b"".join(pack("<ii", int(i == j), 1)
                             for i in range(3) for j in range(3))),
        50728: (5, pack("<II", 1, 1) * 3),
        50730: (10, pack("<ii", 0, 1)),
        50778: (3, pack("<H", 21)),  # D65
    }
    exif = b""
    fields = {}
    if optics:
        # Match the embedded profile used by the optics test. No camera data.
        tags.update({271: (2, b"SONY\0"), 272: (2, b"ILCE-7RM5\0"),
                     50708: (2, b"SONY ILCE-7RM5\0")})
        fields.update({
            33434: (5, pack("<II", 1, 125)), 33437: (5, pack("<II", 56, 10)),
            34855: (3, pack("<H", 100)), 37386: (5, pack("<II", 105, 1)),
            42035: (2, b"SIGMA\0"),
            42036: (2, b"Unknown macro\0" if unknown_lens else b"105mm F2.8 DG DN MACRO | Art 020\0"),
        })
    if captured is not None:
        fields[36867] = 2, captured.strftime("%Y:%m:%d %H:%M:%S").encode("ascii") + b"\0"
        if captured.microsecond:
            fields[37521] = 2, f"{captured.microsecond // 1000:03d}".encode("ascii") + b"\0"
    if fields:
        tags[34665] = 4, bytes(4)
        offset = 8 + len(ifd(tags, 8))
        tags[34665] = 4, pack("<I", offset)
        exif = ifd(fields, offset)
    tags[273] = 4, pack("<I", 8 + len(ifd(tags, 8)) + len(exif))
    return pack("<2sHI", b"II", 42, 8) + ifd(tags, 8) + exif + pixels


FLAT_MODES = ("flat", "flatmix", "flattri", "flatbatch", "selectedbatch", "rejectflat", "rejectmix", "rejectwhite")


def generate_flat(directory, mode):
    def write(name, role, flat=False):
        dest = directory / (name + ".dng")
        dest.parent.mkdir(exist_ok=True, parents=True)
        with dest.open("xb") as f:
            f.write(dng(role, flat=flat, optics=True, unknown_lens=mode=="selectedbatch"))

    if mode == "flattri":
        for i, channel in enumerate("RGB", start=1):
            write(f"色卡采样/三合一/Flatfield_{i}_{channel}", channel, True)
            write(f"FUJI200_10_{i+2}_{channel}", channel)
    elif mode.startswith("reject"):
        name = {"rejectflat": "色卡采样/Flatfield_White", "rejectmix": "色卡采样/Flatfield_RGB",
                "rejectwhite": "0_1_W"}[mode]
        write(name, "reject", True)
    elif mode == "flat":
        write("0_1_W", "W", True)
        write("FUJI200_10_1_W", "W")
    else:
        write("0_2_RGB", "RGB", True)
        write("FUJI200_10_2_RGB", "RGB")
        if mode in ("flatbatch", "selectedbatch"):
            write("FUJI200_11_2_RGB", "W2")
            write("FUJI200_12_2_RGB", "W3")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="New directory under an existing parent")
    parser.add_argument("--flat", choices=FLAT_MODES)
    args = parser.parse_args()
    try:
        args.directory.mkdir(mode=0o700)
        if args.flat:
            generate_flat(args.directory, args.flat)
            return
        for index, role in enumerate(("W", "RGB", "R", "G", "B"), 1):
            name = f"Synthetic_10_{index}_{role}.dng"
            with (args.directory / name).open("xb") as f:
                f.write(dng(role))
        for index in (11, 12):
            with (args.directory / f"Synthetic_{index}_1_W.dng").open("xb") as f:
                f.write(dng(f"W{index - 9}"))
    except OSError as error:
        parser.error(str(error))
    print(args.directory.resolve())


if __name__ == "__main__":
    main()
