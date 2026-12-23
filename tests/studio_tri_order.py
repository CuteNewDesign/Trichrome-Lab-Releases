"""Verify automatic three-shot grouping using the actual Studio export path."""
import argparse
from datetime import datetime, timedelta
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from generate_studio_samples import HEIGHT, WIDTH, dng
from studio_workflow import checksums, geometry_pixels


def exercise(executable, folder, names, times, *, hold=False):
    source, output = folder / "input", folder / "output"
    source.mkdir(parents=True)
    for i, name in enumerate(names):
        # Deliberately different ramps for consecutive frames detect cross-pairing.
        captured = None if times is None else datetime(2026, 7, 31) + timedelta(milliseconds=times[i])
        file = source / f"Synthetic_10_{name}.dng"
        file.write_bytes(dng("RGB"[i % 3], flat=i >= 3, captured=captured))
        # File modification order must not override the camera clock.
        modified = 1700000000 - i
        os.utime(file, (modified, modified))

    before = checksums(source)
    env = os.environ.copy()
    for key in ("SOFTLOAF_EXPORT_NAS_TARGET", "SOFTLOAF_EXPORT_EXTERNAL_TARGET"):
        env.pop(key, None)
    run = subprocess.run([executable, "--studio-verify", output, "synthetic-tri", source],
                         timeout=60, env=env)
    if checksums(source) != before:
        raise RuntimeError(f"{folder.name}: originals changed")
    state_file, = output.glob("run-*/studio05.json")
    state = json.loads(state_file.read_text(encoding="utf-8"))
    pending = {Path(p).name for p in state["pending"]}
    tiffs = sorted(output.glob("*.tif"))
    if hold:
        # The generic synthetic-tri verifier returns 1 if no frame was exported.
        if (run.returncode != 1 or tiffs or state["completed"] or state["jobs"]
                or pending != {p.name for p in before}):
            raise RuntimeError(f"{folder.name}: expected all inputs pending, got {pending}, {tiffs}")
        return []
    run.check_returncode()
    if pending or len(tiffs) != len(names) // 3:
        raise RuntimeError(f"{folder.name}: incomplete import: {pending}, {tiffs}")
    return [geometry_pixels(path, WIDTH, HEIGHT) for path in tiffs]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    executable = parser.parse_args().executable.resolve()
    with TemporaryDirectory(prefix="Studio RGB #") as temp:
        root = Path(temp)
        # Explicit tags take precedence even if the embedded clock runs backwards.
        reference = exercise(executable, root / "tagged",
                             ["01_R", "01_G", "01_B", "02_R", "02_G", "02_B"],
                             [5000, 4000, 3000, 2000, 1000, 0])
        if reference[0] == reference[1]:
            raise RuntimeError("Expected distinct reference frames")
        for case, names, times in (
            ("two-groups", [1, 2, 3, 4, 5, 6], [0, 1000, 2000, 60000, 61000, 62000]),
            ("reversed", [3, 2, 1], [0, 1000, 2000]),
            ("burst", [3, 2, 1], [15, 125, 240]),
            ("same-second", [9, 10, 11], [0, 0, 0]),
            ("no-clock", [9, 10, 11], None),
        ):
            if exercise(executable, root / case, names, times) != reference[:len(names) // 3]:
                raise RuntimeError(f"{case}: RGB pixels do not match the tagged reference")
        exercise(executable, root / "missing", [1, 2, 4], [0, 1000, 2000], hold=True)
        exercise(executable, root / "long-gap", [1, 2, 3], [0, 1000, 60000], hold=True)
    print("PASS tri order: RGB pixels, EXIF burst, natural numbering, missing files and time gaps")


if __name__ == "__main__":
    main()
