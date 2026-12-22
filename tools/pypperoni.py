#!/usr/bin/env python3
"""Pypperoni-style ahead-of-time compiler for Cardboard Engine scripting.

Cardboard Engine scripts are written in Python and compiled ahead of time into
a sealed, checksummed bytecode blob (``.pyce``) that the engine loads with
``ce_pyscript_exec_blob()``. There is no upstream Pypperoni fork that supports
Python 3.14, so this tool implements the same idea -- compile Python source to
marshalled code objects, wrap them in a sealed container, and run them inside
the host's embedded CPython with a restricted builtins table -- on top of
CPython 3.14 bytecode.

Blob layout (little endian):

    offset  size  field
    0       8     magic "CEPYPP01"
    8       4     format version (1)
    12      4     flags (0)
    16      4     payload length (plaintext marshalled code object)
    20      4     stored length (obfuscated payload, equal to payload length)
    24      8     FNV-1a 64 checksum of the plaintext payload
    32      N     payload XORed with the xorshift64* keystream

The blob format is tied to the CPython bytecode version used to compile it:
build the script and the engine with the same Python minor version.

Usage:
    python3 tools/pypperoni.py script.py -o script.pyce
    python3 tools/pypperoni.py --inspect script.pyce
    python3 tools/pypperoni.py --check script.pyce
"""
from __future__ import annotations

import argparse
import marshal
import struct
import sys
from pathlib import Path

MAGIC = b"CEPYPP01"
FORMAT_VERSION = 1
FLAG_NONE = 0
HEADER_SIZE = 32
# Static 64-bit keystream seed shared with src/pyscript.c.
STREAM_KEY = 0x43417264626F6172  # "Cardboard"

FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
MASK64 = 0xFFFFFFFFFFFFFFFF


def fnv1a64(data: bytes | bytearray | memoryview) -> int:
    h = FNV_OFFSET
    for b in data:
        h ^= b
        h = (h * FNV_PRIME) & MASK64
    return h


def keystream(length: int) -> bytes:
    """xorshift64* keystream, byte-for-byte identical to src/pyscript.c."""
    state = (STREAM_KEY ^ 0x9E3779B97F4A7C15) & MASK64
    out = bytearray(length)
    for i in range(length):
        state ^= state >> 12
        state ^= (state << 25) & MASK64
        state ^= state >> 27
        state &= MASK64
        out[i] = ((state * 0x2545F4914F6CDD1D) & MASK64) >> 56
    return bytes(out)


def obfuscate(payload: bytes) -> bytes:
    stream = keystream(len(payload))
    return bytes(a ^ b for a, b in zip(payload, stream))


def compile_source(source: str, filename: str = "<script>") -> bytes:
    code = compile(source, filename, "exec", dont_inherit=True, optimize=2)
    return marshal.dumps(code)


def seal(payload: bytes) -> bytes:
    header = struct.pack(
        "<8sIIIIQ",
        MAGIC,
        FORMAT_VERSION,
        FLAG_NONE,
        len(payload),
        len(payload),
        fnv1a64(payload),
    )
    return header + obfuscate(payload)


def compile_file(path: Path) -> bytes:
    source = path.read_text(encoding="utf-8")
    filename = path.name
    return seal(compile_source(source, filename=filename))


def unseal(blob: bytes) -> bytes:
    if len(blob) < HEADER_SIZE:
        raise ValueError("blob is too small")
    magic, version, flags, plain_len, stored_len, checksum = struct.unpack(
        "<8sIIIIQ", blob[:HEADER_SIZE]
    )
    if magic != MAGIC:
        raise ValueError("bad magic (not a Cardboard pypperoni blob)")
    if version != FORMAT_VERSION:
        raise ValueError(f"unsupported blob version {version}")
    if flags != FLAG_NONE:
        raise ValueError(f"unsupported blob flags 0x{flags:x}")
    if plain_len != stored_len:
        raise ValueError("corrupt blob header lengths")
    if len(blob) != HEADER_SIZE + stored_len:
        raise ValueError("blob length does not match header")
    payload = obfuscate(blob[HEADER_SIZE:])
    if fnv1a64(payload) != checksum:
        raise ValueError("checksum mismatch")
    return payload


def load_code(blob: bytes):
    payload = unseal(blob)
    code = marshal.loads(payload)
    if not hasattr(code, "co_code"):
        raise ValueError("payload is not a code object")
    return code


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Compile Python scripts into Cardboard Engine .pyce blobs.")
    ap.add_argument("inputs", nargs="+", help="source .py files or .pyce blobs")
    ap.add_argument("-o", "--output", help="output .pyce path (single input only)")
    ap.add_argument("--inspect", action="store_true",
                    help="verify and describe existing .pyce blobs")
    ap.add_argument("--check", action="store_true",
                    help="verify existing .pyce blobs (exit non-zero if invalid)")
    ap.add_argument("--run", action="store_true",
                    help="unseal a .pyce blob and execute it with the current Python")
    args = ap.parse_args(argv)

    if args.inspect or args.check:
        ok = True
        for item in args.inputs:
            path = Path(item)
            try:
                blob = path.read_bytes()
                code = load_code(blob)
                if args.inspect:
                    print(f"{path}: valid pypperoni blob, {len(blob)} bytes, "
                          f"compiled from {code.co_filename}")
            except (OSError, ValueError, EOFError, TypeError) as exc:
                ok = False
                print(f"{path}: invalid: {exc}", file=sys.stderr)
        return 0 if ok else 1

    if args.run:
        if len(args.inputs) != 1:
            ap.error("--run takes exactly one .pyce blob")
        code = load_code(Path(args.inputs[0]).read_bytes())
        exec(code, {"__name__": "__main__"})
        return 0

    if args.output and len(args.inputs) != 1:
        ap.error("-o/--output requires exactly one input")

    for item in args.inputs:
        path = Path(item)
        if not path.is_file():
            print(f"pypperoni: {path}: no such file", file=sys.stderr)
            return 1
        try:
            blob = compile_file(path)
        except SyntaxError as exc:
            print(f"pypperoni: {path}:{exc.lineno}: {exc.msg}", file=sys.stderr)
            return 1
        out = Path(args.output) if args.output else path.with_suffix(".pyce")
        out.write_bytes(blob)
        print(f"pypperoni: {path} -> {out} ({len(blob)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
