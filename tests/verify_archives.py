"""Compare complete gzip -n streams, without depending on input archive metadata."""
import argparse
import gzip
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tempfile

from benchmark import ENV, measure, run

BASE = Path(__file__).resolve().parents[1]
SOURCES = sorted((BASE / "src").glob("*.cc"))
DELIVERABLES = SOURCES + sorted((BASE / "src").glob("*.h"))
TESTS = sorted((BASE / "tests").glob("*.py"))
LIMIT = 64 * 1024 * 1024


def sha(data):
    return hashlib.sha256(data).hexdigest()


def payload(path):
    if path.stat().st_size > LIMIT:
        raise ValueError("compressed input exceeds the 64 MiB experiment limit")
    raw = path.read_bytes()
    if not raw.startswith(b"\x1f\x8b\x08"):
        raise ValueError(f"expected a gzip archive: {path.name}")
    with gzip.GzipFile(fileobj=io.BytesIO(raw)) as stream:
        body = stream.read(LIMIT + 1)
    if len(body) > LIMIT:
        raise ValueError("decoded input exceeds the 64 MiB experiment limit")
    return raw, body


def difference(a, b):
    if a == b:
        return None
    return next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))


def trial(exe, target, paths, levels, repeats):
    version = run(target, "--version").decode().splitlines()[0]
    if version != "gzip 1.15":
        raise ValueError("expected gzip 1.15")
    rows, cases = [], []
    for path in paths:
        archive, data = payload(path)
        run(target, "-t", data=archive)
        if run(target, "-dc", data=archive) != data:
            raise ValueError(f"decoder disagreement on {path.name}")
        item = dict(name=path.name, compressed=len(archive), decoded=len(data), archive_sha256=sha(archive),
                    decoded_sha256=sha(data), matches=0, roundtrips=0, crc_rejections=0)
        for level in levels:
            flags = ("-n", "-c", f"-{level}")
            candidate, reference, samples = measure(target, exe, data, flags, repeats)
            offset = difference(reference, candidate)
            try:
                valid = run(target, "-dc", data=candidate) == data
            except subprocess.CalledProcessError:
                valid = False
            rejected = False
            if valid and len(candidate) >= 18:
                damaged = bytearray(candidate)
                damaged[-8] ^= 1
                rejected = subprocess.run([target, "-t"], input=damaged, capture_output=True,
                                          timeout=60, env=ENV).returncode == 1
            item["crc_rejections"] += int(rejected)
            item["matches"] += int(offset is None)
            item["roundtrips"] += int(valid)
            rows.append(dict(name=path.name, level=level, candidate_sha256=sha(candidate),
                             expected_sha256=sha(reference), candidate_size=len(candidate),
                             expected_size=len(reference), first_difference=offset, roundtrip=valid, bad_crc_rejected=rejected,
                             samples=samples))
        cases.append(item)
    result = dict(target=version, scope="gzip -n -c, complete member", levels=levels,
                  repeats=repeats, cases=cases, total=len(rows), exact=sum(x["matches"] for x in cases),
                  restored=sum(x["roundtrips"] for x in cases),
                  crc_rejections=sum(x["crc_rejections"] for x in cases))
    return result, rows


def check(work, cli, result, rows):
    def write(name, values):
        out = work / (name + ".jsonl")
        with out.open("x", encoding="utf-8") as stream:
            for x in values:
                stream.write(json.dumps(x, separators=(",", ":")) + "\n")
        return out

    write("details", rows)
    timings = write("timings", (dict(key=[r["name"], r["level"]], **r["samples"]) for r in rows))

    def observations(side):
        for row in rows:
            yield dict(name=row["name"], level=row["level"], sha256=row[side+"_sha256"],
                       size=row[side+"_size"], restored=side == "expected" or row["roundtrip"],
                       bad_crc_rejected=side == "expected" or row["bad_crc_rejected"])
    expected = write("oracle", observations("expected"))
    candidate = write("candidate", observations("candidate"))
    run(cli, "init", work, "--reference", expected)
    files = [part for path in DELIVERABLES for part in ("--source", path)]
    files += [part for path in TESTS for part in ("--test-source", path)]
    report = subprocess.run([cli, "check", work, "optimized", candidate, "--timings", timings, *files],
                            capture_output=True, timeout=60)
    if report.returncode not in (0, 1):
        raise RuntimeError(report.stderr.decode())
    summary = json.loads(report.stdout)
    result["language_check"] = summary["language_check"]["passed"]
    result["passed"] = summary["checks_passed"] and result["exact"] == result["total"]
    result["sources"] = {str(p.relative_to(BASE)): sha(p.read_bytes()) for p in DELIVERABLES}
    result["runtime"] = summary["runtime_check"]
    result["candidate_seconds"] = summary["seconds"]
    (work / "summary.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gzip", type=Path)
    parser.add_argument("archives", nargs="+", type=Path)
    parser.add_argument("--repeats", type=int, default=5, help="paired timing trials per level, minimum 3")
    parser.add_argument("--levels", default="123456789", help="distinct levels, e.g. 169")
    parser.add_argument("--candidate", type=Path, help="probe an already built binary, no files written")
    parser.add_argument("--work", type=Path, help="new task directory for comparison records")
    parser.add_argument("--rematch", type=Path)
    args = parser.parse_args()
    if args.repeats < 3:
        parser.error("use at least three paired trials")
    if not args.levels or set(args.levels) - set("123456789") or len(set(args.levels)) != len(args.levels):
        parser.error("choose distinct levels from 1 through 9")
    if len({p.name for p in args.archives}) != len(args.archives):
        parser.error("choose archives with distinct names")
    levels = list(map(int, args.levels))
    if args.candidate:
        if args.work or args.rematch:
            parser.error("--candidate cannot certify a source build, omit --work and --rematch")
        result, rows = trial(args.candidate.resolve(), args.gzip.resolve(), args.archives, levels, args.repeats)
    else:
        if not args.work or not args.rematch:
            parser.error("provide --work and --rematch for a source build")
        work = args.work.resolve()
        work.mkdir(mode=0o700, parents=True, exist_ok=False)
        run(args.rematch.resolve(), "plan", work, "--case", "archives", "--stage", "complete-member",
            "--key", "name,level", "--fields", "sha256,size,restored,bad_crc_rejected",
            "--baseline", args.gzip.resolve(), "--criteria", BASE / "ACCEPTANCE.md")
        with tempfile.TemporaryDirectory(dir=work) as tmp:
            exe = Path(tmp) / "encode"
            run("c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
                *SOURCES, "-o", exe)
            result, rows = trial(exe, args.gzip.resolve(), args.archives, levels, args.repeats)
        check(work, args.rematch.resolve(), result, rows)
    for item in result["cases"]:
        print(item["name"], item["decoded"], item["matches"], item["roundtrips"])
    print("total", result["total"], "exact", result["exact"], "restored", result["restored"],
          "CRC errors rejected", result["crc_rejections"])
    if "runtime" in result:
        perf = result["runtime"]
        print("aggregate ratio", round(perf["ratio"], 3), "worst", perf["worst"],
              "over limit", perf["over_limit"])
    failures = [r for r in rows if r["first_difference"] is not None or not r["roundtrip"] or not r["bad_crc_rejected"]]
    for r in failures[:4]:
        print("mismatch", r["name"], r["level"], r["first_difference"])
    return int(bool(failures) or not result.get("passed", True))


if __name__ == "__main__":
    raise SystemExit(main())
