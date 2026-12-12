"""Exercise DEFLATE boundaries without distributing any sample payloads."""
import argparse
import gzip
import subprocess
import zlib
from pathlib import Path
from random import Random

from benchmark import run


def boundaries():
    rng = Random(747)
    return [
        b"", b"x", b"abcd" * 400, bytes(range(256)), b"ab" * 16384, bytes(65537),
        rng.randbytes(69000), rng.randbytes(400000), bytes(rng.randrange(6) for _ in range(100000)),
        bytes(rng.randrange(65) for _ in range(300000)),
        b"\n".join(f"{k % 333:05} row {k % 77} token {rng.randint(1, 9)}".encode() for k in range(20000)),
        (b"a" * 64 + b"xyz") * 74016,
    ]


def random_case(seed):
    rng = Random(seed * 7 + 4)
    level = rng.randint(1, 9)
    size = rng.choice([rng.randrange(4, 513), 32768 + rng.randrange(-4, 5), 65536 + rng.randrange(-270, 270),
                       98304 + rng.randrange(-300, 300), rng.randrange(10, 140000)])
    symbols = rng.randrange(1, 65)
    parts = [b"a", b"bac", b"abracadabra", b"the quick brown fox jumps over the lazy dog\n",
             bytes(range(256)), rng.randbytes(591)]
    kind = seed % 7
    if kind == 0:
        data = rng.randbytes(size)
    elif kind in (1, 2):
        data = rng.randbytes(size).translate(bytes(i % symbols for i in range(256)))
    elif kind == 3:
        data = (rng.randbytes(18000) + b"Z" * 43000 + rng.randbytes(18829)) * 2
    elif kind == 4:
        data = b"".join(rng.choices(parts, k=size // 97 + 1))
    elif kind == 5:
        chunk = rng.randbytes(1513)
        data = (chunk * 49 + rng.randbytes(950) + chunk[11:114]) * 2
    else:
        data = rng.randbytes(size).translate(bytes(i % 4 for i in range(256))) + b"\0\0"
    return level, data[:size]


def check_decoder(encoder):
    # Generate raw blocks separately to force all three legal block types.
    payload = (b"overlap" * 18000 + bytes(range(256))) * 2
    for level, strategy, kind in [(0, 0, 0), (6, zlib.Z_FIXED, 1), (6, 0, 2)]:
        coder = zlib.compressobj(level, zlib.DEFLATED, -15, 8, strategy)
        block = coder.compress(payload) + coder.flush()
        if (block[0] >> 1) & 3 != kind:
            raise ValueError(f"fixture failed to generate block type {kind}")
        header = b"\x1f\x8b\x08\x1e" + bytes(6) + b"\x02\x00abname\0comment\0"
        header += (zlib.crc32(header) & 65535).to_bytes(2, "little")
        trailer = zlib.crc32(payload).to_bytes(4, "little") + len(payload).to_bytes(4, "little")
        stream = header + block + trailer
        if run(encoder, "-dc", data=stream) != payload:
            raise ValueError(f"failed decoding block type {kind}")
    for bad in (b"", stream[:9], stream[:-1], stream + stream,
                header[:-2] + b"XX" + block + trailer,
                header + b"\x07" + trailer, header + b"\x01\x01\0\0\0" + trailer,
                stream[:-8] + bytes(8), stream[:-4] + bytes(4)):
        proc = subprocess.run([encoder, "-dc"], input=bad, capture_output=True, timeout=10)
        if proc.returncode != 1 or b"AddressSanitizer" in proc.stderr or b"runtime error:" in proc.stderr:
            raise ValueError(f"unexpected failure behavior for {len(bad)}-byte input")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("encoder", type=Path)
    parser.add_argument("--random", type=int, default=0, metavar="COUNT")
    args = parser.parse_args()
    reference, encoder = args.reference.resolve(), args.encoder.resolve()
    if run(reference, "--version").splitlines()[0] != b"gzip 1.15":
        parser.error("expected gzip 1.15")

    def check(name, level, data):
        flags = ("-n", "-c", f"-{level}")
        candidate = run(encoder, *flags, data=data)
        expected = run(reference, *flags, data=data)
        if candidate != expected or gzip.decompress(candidate) != data or run(encoder, "-dc", data=expected) != data:
            offset = next((i for i, (a, b) in enumerate(zip(candidate, expected)) if a != b),
                          min(len(candidate), len(expected)))
            raise ValueError(f"{name}, level {level}, {len(data)} bytes, mismatch at {offset}")

    check_decoder(encoder)
    for index, data in enumerate(boundaries()):
        for level in range(1, 10):
            check(f"boundary {index}", level, data)
    for seed in range(args.random):
        check(f"seed {seed}", *random_case(seed))
    print(f"Passed 108 boundary cases and {args.random} seeded comparisons.")


if __name__ == "__main__":
    main()
