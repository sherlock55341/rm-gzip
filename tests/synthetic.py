"""Exercise DEFLATE boundaries without distributing any sample payloads."""
import argparse
import gzip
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
        if candidate != expected or gzip.decompress(candidate) != data:
            offset = next((i for i, (a, b) in enumerate(zip(candidate, expected)) if a != b),
                          min(len(candidate), len(expected)))
            raise ValueError(f"{name}, level {level}, {len(data)} bytes, mismatch at {offset}")

    for index, data in enumerate(boundaries()):
        for level in range(1, 10):
            check(f"boundary {index}", level, data)
    for seed in range(args.random):
        check(f"seed {seed}", *random_case(seed))
    print(f"Passed 108 boundary cases and {args.random} seeded comparisons.")


if __name__ == "__main__":
    main()
