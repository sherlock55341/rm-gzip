"""Check single-member tar streams in bounded memory, without extracting files."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from benchmark import BASE, ENV, build, measure, record, run, write


def check_payload(path, encoder, original):
    actual, expected = hashlib.sha256(), hashlib.sha256()
    size = 0
    with path.open("rb") as a, path.open("rb") as b, \
            subprocess.Popen([encoder, "-dc"], stdin=a, stdout=subprocess.PIPE, env=ENV) as candidate, \
            subprocess.Popen([original, "-dc"], stdin=b, stdout=subprocess.PIPE, env=ENV) as reference, \
            subprocess.Popen(["tar", "-itf", "-"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL) as listing:
        try:
            while True:
                left = candidate.stdout.read(1024 * 1024)
                right = reference.stdout.read(1024 * 1024)
                if left != right:
                    offset = next((i for i, pair in enumerate(zip(left, right)) if pair[0] != pair[1]),
                                  min(len(left), len(right)))
                    raise ValueError(f"{path.name} differs at byte {size + offset}")
                if not left:
                    break
                actual.update(left)
                expected.update(right)
                size += len(left)
                listing.stdin.write(left)
            listing.stdin.close()
            if candidate.wait() or reference.wait() or listing.wait():
                raise ValueError(f"failed decode or tar listing for {path.name}")
        finally:
            for child in (candidate, reference, listing):
                if child.poll() is None:
                    child.kill()
    return (dict(name=path.name, size=size, sha256=actual.hexdigest(), listed=True),
            dict(name=path.name, size=size, sha256=expected.hexdigest(), listed=True))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gzip", type=Path)
    parser.add_argument("archives", nargs="+", type=Path)
    parser.add_argument("--rematch", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--repeats", type=int, default=5)
    args = parser.parse_args()
    cli, original, work = args.rematch.resolve(), args.gzip.resolve(), args.work.resolve()
    if args.repeats < 3 or len({p.name for p in args.archives}) != len(args.archives):
        parser.error("choose at least three trials and distinct archive names")
    if run(original, "--version").splitlines()[0] != b"gzip 1.15":
        parser.error("expected gzip 1.15")
    work.mkdir(mode=0o700, parents=True, exist_ok=True)
    if not (work / "plan.json").exists():
        run(cli, "plan", work, "--case", "tgz", "--stage", "gzip-member", "--key", "name",
            "--fields", "sha256,size,listed", "--baseline", original, "--criteria", BASE / "tests/DECODE.md")
    if (work / "contract.json").exists():
        parser.error("choose a fresh task")
    rows, references, measurements = [], [], []
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        exe = Path(tmp) / "rm-gzip"
        build(exe)
        for path in sorted(args.archives, key=lambda p: p.stat().st_size):
            actual, expected = check_payload(path, exe, original)
            rows.append(actual)
            references.append(expected)

            def timed(program):
                with path.open("rb") as source:
                    subprocess.run([program, "-dc"], stdin=source, stdout=subprocess.DEVNULL,
                                   env=ENV, check=True)

            _, _, samples = measure(original, exe, timed, args.repeats)
            measurements.append(dict(key=[path.name], **samples))
            print(path.name, rows[-1]["size"], "bytes matched, tar listing passed", flush=True)
    reference = write(work, "oracle", references)
    candidate = write(work, "candidate", rows)
    timings = write(work, "timings", measurements)
    summary = record(cli, work, "decode", reference, candidate, timings)
    result = dict(count=len(rows), decoded_bytes=sum(row["size"] for row in rows),
                  seconds=summary["seconds"], runtime=summary["runtime_check"], passed=summary["checks_passed"])
    (work / "summary.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result))
    return int(not result["passed"])


if __name__ == "__main__":
    raise SystemExit(main())
