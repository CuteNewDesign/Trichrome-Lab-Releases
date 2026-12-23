"""Create a renamed Trichrome DCP copy without changing its color payload.

Python 3, standard library only; compatible with Windows and macOS.
Never overwrites an existing output. Only supports the documented legacy name.
"""
import argparse
from pathlib import Path
import re
import struct


def migrate(source: Path, destination: Path, camera: str) -> None:
    original = source.read_bytes()
    if len(original) < 8 or original[:2] not in (b"II", b"MM"):
        raise ValueError("Not a DCP header")
    endian = "<" if original[:2] == b"II" else ">"
    magic, ifd = struct.unpack_from(endian + "HI", original, 2)
    if magic != 0x4352 or ifd < 8 or ifd + 2 > len(original):
        raise ValueError("Unsupported DCP header")
    count = struct.unpack_from(endian + "H", original, ifd)[0]
    if ifd + 2 + count * 12 + 4 > len(original):
        raise ValueError("Truncated profile directory")
    matches = []
    for index in range(count):
        pos = ifd + 2 + index * 12
        tag, kind, size, offset = struct.unpack_from(endian + "HHII", original, pos)
        if tag == 50708:
            if kind != 2 or size <= 4 or offset + size > len(original):
                raise ValueError("Invalid camera restriction")
            matches.append((pos, original[offset:offset + size]))
    if len(matches) != 1:
        raise ValueError("Expected exactly one camera restriction")
    pos, old_bytes = matches[0]
    match = re.fullmatch(rb"Trichrome Lab RGB DCP v1 ([0-9a-f]{20})\x00", old_bytes)
    if not match:
        raise ValueError("Not a supported legacy Trichrome identity")
    camera = " ".join(camera.split())
    if not camera or any(ord(c) < 32 for c in camera) or "[" in camera or "]" in camera:
        raise ValueError("Provide the actual source camera make/model")
    name = camera + " [Trichrome RGB v1 " + match[1].decode("ascii") + "]"
    payload = name.encode("utf-8") + b"\x00"
    result = bytearray(original)
    if len(result) % 2:
        result.append(0)
    new_offset = len(result)
    result.extend(payload)
    struct.pack_into(endian + "II", result, pos + 4, len(payload), new_offset)
    # The restriction entry is the only changed original byte range. Matrices,
    # LUTs, profile name, tone curve and all other data stay byte-for-byte intact.
    if result[:pos + 4] != original[:pos + 4] or result[pos + 12:len(original)] != original[pos + 12:]:
        raise ValueError("Unexpected change outside camera restriction")
    with destination.open("xb") as output:
        output.write(result)
    print(name)
    print(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--camera", required=True)
    args = parser.parse_args()
    migrate(args.source, args.destination, args.camera)
