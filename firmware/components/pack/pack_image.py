"""Packs packs/zero into one file for the app: "path\\nsize\\n" and the bytes,
for each file. pack_store.cpp reads it."""
import pathlib
import sys

source, image = map(pathlib.Path, sys.argv[1:])
out = b""
for path in sorted(p for p in source.rglob("*") if p.is_file() and not p.name.startswith(".")):
    name = path.relative_to(source).as_posix()
    if not name.isascii():
        sys.exit(f"{name}: file names in a pack have no accents, see docs/pack-format.md")
    data = path.read_bytes()
    out += f"{name}\n{len(data)}\n".encode() + data
image.write_bytes(out)
