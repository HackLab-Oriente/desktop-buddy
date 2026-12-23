"""Compresses a web page to embed it. Without the date, so builds repeat."""
import gzip
import pathlib
import sys

source, packed = map(pathlib.Path, sys.argv[1:])
packed.write_bytes(gzip.compress(source.read_bytes(), 9, mtime=0))
