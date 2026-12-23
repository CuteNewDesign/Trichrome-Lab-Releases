#!/usr/bin/env python3
"""Read-only, fail-closed audit of the shipped Apple Silicon/macOS 14 bundle."""
import collections
import os
import pathlib
import plistlib
import re
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True, stderr=subprocess.STDOUT)


def version(value):
    return (tuple(int(x) for x in value.split(".")) + (0, 0, 0))[:3]


def macho_paths(app):
    """Walk real files only. Framework symlinks lead back to the same binaries."""
    for path in sorted((app / "Contents").rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as stream:
            magic = stream.read(4).hex()
        if magic in ("cffaedfe", "feedfacf", "cafebabe", "bebafeca",
                     "cafebabf", "bfbafeca", "cefaedfe", "feedface"):
            yield path


def audit(app):
    app = app.resolve(strict=True)
    limit = (14, 0, 0)
    if version(os.environ.get("SOFTLOAF_MACOS_MINOS_MAX", "14.0")) != limit:
        raise ValueError("the macOS 14.0 release gate cannot be relaxed")
    with (app / "Contents/Info.plist").open("rb") as stream:
        info = plistlib.load(stream)
    errors = []
    minimum = info.get("LSMinimumSystemVersion")
    if not minimum or version(minimum) > limit:
        errors.append("Info.plist minimum macOS is " + str(minimum))
    minimum = info.get("LSMinimumSystemVersionByArchitecture", {}).get("arm64")
    if minimum and version(minimum) > limit:
        errors.append("arm64 Info.plist minimum macOS is " + minimum)
    executable = app / "Contents/MacOS" / info["CFBundleExecutable"]
    if not executable.is_file():
        raise ValueError("missing main executable")
    records = {}
    # Inspect deployment targets, not SDK version: a new SDK may target old macOS.
    for path in macho_paths(app):
        archs = run("lipo", "-archs", str(path)).strip().split()
        if archs != ["arm64"]:
            errors.append(str(path.relative_to(app)) + ": expected arm64 only, got " + str(archs))
        if "arm64" not in archs:
            continue
        commands = run("otool", "-arch", "arm64", "-l", str(path))
        floors, rpaths, deps = [], [], []
        for block in re.split(r"Load command \d+\n", commands):
            if re.search(r"cmd LC_BUILD_VERSION\b", block):
                match = re.search(r"\bminos ([\d.]+)", block)
                platform = re.search(r"\bplatform (\S+)", block)
                if not platform or platform.group(1) not in ("1", "MACOS", "macos"):
                    errors.append(str(path) + ": non-macOS platform")
                if match:
                    floors.append(match.group(1))
            elif re.search(r"cmd LC_VERSION_MIN_MACOSX\b", block):
                match = re.search(r"\bversion ([\d.]+)", block)
                if match:
                    floors.append(match.group(1))
            if re.search(r"cmd LC_RPATH\b", block):
                match = re.search(r"\bpath (.+?) \(offset", block)
                if match:
                    rpaths.append(match.group(1))
            if re.search(r"cmd LC_(?:LOAD_DYLIB|LOAD_WEAK_DYLIB|REEXPORT_DYLIB|LOAD_UPWARD_DYLIB)\b", block):
                match = re.search(r"\bname (.+?) \(offset", block)
                if not match:
                    errors.append(str(path) + ": unreadable dependency")
                else:
                    deps.append(match.group(1))
        if not floors or any(version(f) > limit for f in floors):
            errors.append(str(path.relative_to(app)) + ": incompatible/unknown minos " + str(floors))
        records[path] = (floors, rpaths, deps)
    if executable not in records:
        errors.append("main executable was not audited")
    executable_rpaths = records.get(executable, ([], [], []))[1]
    for path, (_, rpaths, deps) in records.items():
        def expand(value, loader):
            return pathlib.Path(value.replace("@loader_path", str(loader.parent))
                                .replace("@executable_path", str(executable.parent)))
        search = []
        for p in rpaths:
            if p.startswith(("/System/Library/", "/usr/lib/")):
                continue
            directory = expand(p, path).resolve()
            if not p.startswith(("@loader_path", "@executable_path")) or app not in directory.parents:
                errors.append(str(path.relative_to(app)) + " -> non-portable rpath: " + p)
            else:
                search.append(directory)
        search += [expand(p, executable) for p in executable_rpaths]
        for dep in deps:
            if dep.startswith(("/System/Library/", "/usr/lib/")):
                continue  # System libraries may live only in the dyld shared cache.
            if dep.startswith("@rpath/"):
                candidates = [p / dep[len("@rpath/"):] for p in search]
            elif dep.startswith(("@loader_path/", "@executable_path/")):
                candidates = [expand(dep, path)]
            else:
                errors.append(str(path.relative_to(app)) + " -> non-portable dependency: " + dep)
                continue
            if not any(p.resolve() in records for p in candidates):
                errors.append(str(path.relative_to(app)) + " -> missing bundled dependency: " + dep)
    counts = collections.Counter(f for floors, _, _ in records.values() for f in floors)
    print("Audited", len(records), "Mach-O files; minimum-system histogram:", dict(counts))
    if errors:
        for error in errors:
            print("FAIL:", error)
        return 1
    print("PASS: arm64 only; Info.plist and all Mach-O minos <= 14.0; dependencies resolve inside bundle")
    return 0


if __name__ == "__main__":
    try:
        if sys.argv[1:2] == ["--list0"]:
            for binary in macho_paths(pathlib.Path(sys.argv[2]).resolve(strict=True)):
                sys.stdout.buffer.write(os.fsencode(binary) + b"\0")
            sys.exit(0)
        sys.exit(audit(pathlib.Path(sys.argv[1])))
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print("FAIL:", error, file=sys.stderr)
        sys.exit(1)
