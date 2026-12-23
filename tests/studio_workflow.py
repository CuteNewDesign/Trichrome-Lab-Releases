"""Exercise a Studio workflow in a new directory, without user settings or RAWs."""
import argparse
import hashlib
import json
import math
import os
import plistlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def checksums(directory):
    return {p.relative_to(directory): hashlib.sha256(p.read_bytes()).digest()
            for p in directory.rglob("*") if p.is_file()}


def geometry_pixels(file, width, height):
    """Read uncompressed 16-bit strips emitted by the fixture; skip DNG thumbnails."""
    data = file.read_bytes()
    order = {b"II": "<", b"MM": ">"}[data[:2]]

    def read(fmt, offset):
        return struct.unpack_from(order + fmt, data, offset)

    def directory(offset):
        tags = {}
        for i in range(read("H", offset)[0]):
            entry = offset + 2 + 12 * i
            tag, kind, count, value = read("HHII", entry)
            if tag in (256, 257, 258, 259, 273, 274, 277, 279, 330):
                code = {3: "H", 4: "I", 13: "I"}[kind]
                start = entry + 8 if count * struct.calcsize(code) <= 4 else value
                tags[tag] = read(str(count) + code, start)
        return tags

    tags = directory(read("I", 4)[0])
    if 330 in tags:
        if tags.get(274, (1,)) != (1,):
            raise RuntimeError(f"Unexpected DNG thumbnail orientation in {file.name}")
        tags = directory(tags[330][0])
    if (tags[256], tags[257], tags[258], tags[259], tags.get(274, (1,)), tags[277]) != (
            (width,), (height,), (16, 16, 16), (1,), (1,), (3,)):
        raise RuntimeError(f"Unexpected dimensions, orientation or encoding in {file.name}")
    pixels = b"".join(data[pos:pos + size] for pos, size in zip(tags[273], tags[279]))
    if len(pixels) != width * height * 6:
        raise RuntimeError(f"Truncated output {file.name}")
    return pixels


def check_geometry(output):
    # Map each exported sample back to the original 384 x 256 ramp without
    # reusing the application's transform code. Coordinates are pixel indices.
    cases = [
        ("10_1_W", "tif", 64, 144, lambda x, y: (72 + y, 128 + x)),  # CW, crop, H, crop
        ("11_1_W", "tif", 384, 256, lambda x, y: (x, 255 - y)),    # V before queue reset
        ("10_3_R", "dng", 160, 192, lambda x, y: (383 - 48 - y, 64 + x)),  # CCW, crop
    ]
    files = set()
    for name, ext, width, height, source in cases:
        base = output / f"Synthetic_{name}_base.{ext}"
        edit = output / f"Synthetic_{name}_edit.{ext}"
        files.update((base, edit))
        original = geometry_pixels(base, 384, 256)
        edited = geometry_pixels(edit, width, height)
        for y in range(height):
            for x in range(width):
                u, v = source(x, y)
                a, b = (v * 384 + u) * 6, (y * width + x) * 6
                if edited[b:b + 6] != original[a:a + 6]:
                    raise RuntimeError(f"{edit.name} pixel ({x}, {y}) differs from source ({u}, {v})")
    if files != set(output.glob("*.tif")) | set(output.glob("*.dng")):
        raise RuntimeError("Unexpected geometry export")
    print("PASS geometry: TIFF and DNG orientation, nested crop, independent queued pixels")
    return files


def check_roll(output):
    # 384 x 256 rotated clockwise then flipped horizontally is a transpose.
    # At +2.5 degrees the inscribed canvas is 240 x 360, with an off-center 75% crop.
    files = set()
    selected = {}
    angle = math.radians(2.5)
    c, s = math.cos(angle), math.sin(angle)
    for i in (10, 11, 12, 13):
        base = output / f"Synthetic_{i}_1_W_base.tif"
        edit = output / f"Synthetic_{i}_1_W_edit.tif"
        files.update((base, edit))
        original = geometry_pixels(base, 384, 256)
        if i == 11:
            if geometry_pixels(edit, 384, 256) != original:
                raise RuntimeError("Unchecked frame was edited")
            continue
        selected[i] = pixels = geometry_pixels(edit, 180, 270)
        # Inverse-map the corners and interior of the output to the original
        # ramp. Allow sub-pixel sampling differences from cubic interpolation.
        for y in (0, 67, 135, 201, 269):
            for x in (0, 45, 90, 135, 179):
                dx, dy = x + 15 - 119.5, y + 45 - 179.5
                u = 191.5 + c * dy - s * dx
                v = 127.5 + c * dx + s * dy
                actual = struct.unpack_from("<3H", pixels, 6 * (y * 180 + x))
                expected = [0., 0., 0.]
                for xx in (int(u), int(u) + 1):
                    for yy in (int(v), int(v) + 1):
                        weight = (1 - abs(u - xx)) * (1 - abs(v - yy))
                        sample = struct.unpack_from("<3H", original, 6 * (yy * 384 + xx))
                        for channel in range(3):
                            expected[channel] += weight * sample[channel]
                if max(abs(a - b) for a, b in zip(actual, expected)) > 72:
                    raise RuntimeError(f"{edit.name} incorrect angle or offset at ({x}, {y})")
    if selected[10] != selected[13] or selected[10] == selected[12]:
        raise RuntimeError("Sync must copy geometry and keep each frame's pixels")
    level = output / "Synthetic_10_3_R_level.dng"
    geometry_pixels(level, 360, 240)
    files.add(level)
    if files != set(output.glob("*.tif")) | set(output.glob("*.dng")):
        raise RuntimeError("Unexpected roll export")
    print("PASS roll: toolbar sync, undo, straighten, crop sync, resync and unchecked pixels")
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    flats = ("flat", "flatmix", "flattri", "flatbatch", "selectedbatch", "rejectflat", "rejectmix", "rejectwhite")
    parser.add_argument("mode", choices=flats + ("white", "mix", "tri", "hot", "resume", "layout", "compact", "chartview",
                                        "titlebar", "filmnav", "profiles", "tether", "alerts", "geometry", "roll"))
    parser.add_argument("--screenshots", type=Path, help="New folder for rendered layout screenshots")
    args = parser.parse_args()
    mode = args.mode
    with TemporaryDirectory(prefix="Studio 测试 #") as temp:
        inputs = Path(temp) / "原片 %20"
        output = Path(temp) / "输出"
        generator = Path(__file__).with_name("generate_studio_samples.py")
        options = ["--flat", mode] if mode in flats else []
        subprocess.run([sys.executable, generator, inputs, *options], check=True)
        if mode == "roll":
            shutil.copyfile(inputs / "Synthetic_10_1_W.dng", inputs / "Synthetic_13_1_W.dng")
        before = checksums(inputs)
        layout = mode in ("layout", "compact")
        if layout:
            # Deliberately different channel gains to exercise the comparison
            # view. These fixtures are confined to a temporary test directory.
            kind = "tri" if mode == "layout" else "white"
            output.mkdir()
            profile = {
                "version": 2, "input_kind": kind, "sensor_mode": "bayer",
                "capture_count": 3 if kind == "tri" else 1,
                "pipeline": "sensor-linear-extract-v1" if kind == "tri" else "single-camera-rgb-v1",
                "matrix_input": "trichrome_native_linear", "target_color_space": "linear_srgb_d65",
                "matrix_3x3_row_major": [0.8, 0, 0, 0, 1, 0, 0, 0, 0.9],
                "fixed_channel_gains": [0.8, 1, 0.9],
                "normalized_matrix": [1, 0, 0, 0, 1, 0, 0, 0, 1],
                "sources": [{"role": role, "available": True, "model": "Synthetic LinearRaw"}
                            for role in ("red", "green", "blue")],
            }
            (output / (kind + "-1.ccm.json")).write_text(json.dumps(profile), encoding="utf-8")

        env = os.environ.copy()
        for key in ("SOFTLOAF_EXPORT_NAS_TARGET", "SOFTLOAF_EXPORT_EXTERNAL_TARGET"):
            env.pop(key, None)
        subprocess.run([args.executable.resolve(), "--studio-verify", output,
                        "synthetic-" + mode, inputs], check=True, timeout=165, env=env)
        if checksums(inputs) != before:
            raise RuntimeError("Studio modified input files")
        reports = list(output.rglob("*.raw-quality.json"))
        if reports:
            raise RuntimeError(f"Unexpected RAW quality sidecars: {reports}")
        if mode == "tether":
            if any(output.glob("*.tif")) or any(output.glob("*.dng")):
                raise RuntimeError("Unexpected export while tethering")
            print("PASS tether: new files only, include existing on request, no exports")
            return
        if mode == "geometry":
            exported = check_geometry(output)
        if mode == "roll":
            exported = check_roll(output)
        if mode == "profiles":
            exported = set(output.glob("*.tif")) | set(output.glob("*.dng"))
            if {f.name for f in exported} != {"Synthetic_10_3_R_icc.tif", "Synthetic_10_3_R_dcp.tif",
                                            "Synthetic_10_3_R_embedded.dng", "Synthetic_10_1_W_single.tif"}:
                raise RuntimeError("Unexpected profile exports")
        if mode in flats:
            exports = list((output / "flat-exports").glob("*.tif"))
            expected = {"flattri": 1, "flatbatch": 3, "selectedbatch": 2}.get(mode, 0)
            if len(exports) != expected:
                raise RuntimeError(f"Expected {expected} flat exports, found {len(exports)}")
            if mode in ("flatbatch", "selectedbatch") or mode.startswith("reject"):
                if mode == "selectedbatch" and {f.name for f in exports} != {
                        "FUJI200_10_2_RGB_flat.tif", "FUJI200_12_2_RGB_flat.tif"}:
                    raise RuntimeError("Wrong export selection or mutated queued suffix")
                print(f"PASS {mode}: {len(exports)} TIFFs, originals unchanged")
                return
        screenshots = {
            "roll": {"studio-roll.png", "studio-straighten.png"},
            "geometry": {"studio-geometry.png", "studio-crop.png"},
            "alerts": {"studio-import-alert.png", "studio-import-alert-en.png", "studio-mode-alert.png",
                       "studio-decode-alert.png", "studio-device-alert.png"},
            "profiles": {"studio-icc.png", "studio-dcp.png", "studio-profile-compact.png",
                         "studio-watch-panel.png", "studio-tone-dark.png", "studio-tone-gray.png",
                         "studio-tone-stone.png", "studio-lens-naming.png"},
            "chartview": {"studio-chartview.png", "studio-chartfiles.png"},
            "titlebar": {"studio-titlebar-zh.png", "studio-titlebar-en.png", "studio-titlebar-confirm.png"},
            "filmnav": {"studio-filmnav.png", "studio-filmnav-filtered.png", "studio-filmnav-single.png"},
        }
        if mode in flats:
            screenshots[mode] = {f"studio-{mode}.png"}
        if layout:
            screenshots[mode] = {f"studio-synthetic-{mode}.png", f"fold-{mode}.png", f"open-{mode}.png"}
        if mode in screenshots:
            expected = screenshots[mode]
            if mode == "profiles":
                # The archived 0.5 app has no inline watch panel to capture.
                plist = args.executable.resolve().parent.parent / "Info.plist"
                if plist.is_file() and plistlib.loads(plist.read_bytes()).get("CFBundleShortVersionString") == "0.5-test.10.1":
                    expected.difference_update({"studio-watch-panel.png", "studio-tone-dark.png",
                                                "studio-tone-gray.png", "studio-tone-stone.png", "studio-lens-naming.png"})
            actual = {p.name for p in output.glob("*.png") if p.stat().st_size}
            if actual != expected:
                raise RuntimeError(f"Expected {expected}, found {actual}")
            if args.screenshots:
                args.screenshots.mkdir(parents=True)
                for screenshot in output.glob("*.png"):
                    shutil.copy2(screenshot, args.screenshots / screenshot.name)
                if mode in ("profiles", "geometry", "roll"):
                    for result in exported:
                        shutil.copy2(result, args.screenshots / result.name)
            print(f"PASS {mode}: {len(expected)} screenshots, originals unchanged")
            return
        files = list(output.glob("*.tif")) + list(output.glob("*.dng"))
        if mode in ("white", "mix"):
            expected = {f"{p.stem}_test_{mode}.tif" for p in inputs.glob("Synthetic_10_*.dng")}
            if len(expected) != 5 or {p.name for p in files if p.stat().st_size} != expected:
                raise RuntimeError(f"Single-shot mode filtered files by name: {files}")
            print(f"PASS {mode}: W, RGB, R, G, B each exported as a single TIFF, originals unchanged")
            return
        if len(files) != 1 or files[0].suffix != (".dng" if mode == "hot" else ".tif"):
            raise RuntimeError(f"Unexpected output: {files}")
        print(f"PASS {mode}: {files[0].name}, originals unchanged")


if __name__ == "__main__":
    main()
