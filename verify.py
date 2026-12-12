"""Check one byte of gzip -n streams. Generate predictions before querying the oracle."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

BASE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("gzip", type=Path, help="local executable built independently from the 1.15 release")
parser.add_argument("--rematch", type=Path, required=True)
parser.add_argument("--work", type=Path, default=BASE / ".rematch" / "validation")
args = parser.parse_args()
gzip, cli, work = args.gzip.resolve(), args.rematch.resolve(), args.work.resolve()
work.mkdir(mode=0o700, parents=True, exist_ok=False)


def call(*cmd, data=None):
    return subprocess.run(cmd, input=data, stdout=subprocess.PIPE, check=True, timeout=30).stdout


def store(name, rows):
    path = work / name
    with path.open("x", encoding="utf-8") as out:
        for row in rows:
            out.write(json.dumps(row, separators=(",", ":")) + "\n")
    return path


payloads = (b"ReMatch\n", b"", b"x", bytes(range(256)), b"abc" * 1024, bytes(65537))
cases = [(index, n) for index in range(len(payloads)) for n in range(1, 10)]
with tempfile.TemporaryDirectory(dir=work) as d:
    impl = Path(d) / "predict"
    call("c++", "-std=c++17", "-O2", BASE / "predict.cc", BASE / "runner.cc", "-o", impl)
    pred = dict(map(int, line.split()) for line in call(impl).splitlines())
actual = store("candidate.jsonl", [dict(payload=i, setting=n, byte=pred[n]) for i, n in cases])
version = call(gzip, "--version").decode().splitlines()[0]
if version != "gzip 1.15":
    raise ValueError("expected gzip 1.15")
output = []
for i, n in cases:
    result = call(gzip, "-n", "-c", f"-{n}", data=payloads[i])
    if not result.startswith(bytes([31, 139, 8])) or len(result) < 10:
        raise ValueError("unexpected output format")
    output.append(dict(payload=i, setting=n, byte=result[8]))
reference = store("oracle.jsonl", output)
call(cli, "init", work, "--case", "header", "--stage", "byte8", "--key", "payload,setting",
     "--fields", "byte", "--group", "payload", "--reference", reference)
run = subprocess.run([cli, "check", work, "frozen", actual, "--source", BASE / "predict.cc",
                      "--source", BASE / "runner.cc", "--test-source", Path(__file__).resolve()],
                     capture_output=True, text=True, timeout=30)
if run.returncode not in (0, 1):
    raise RuntimeError(run.stderr)
summary = json.loads(run.stdout)
seen = {n for n, _ in json.loads((BASE / "observation.json").read_text())["seen"]}
held = [r for r in output if r["payload"] or r["setting"] not in seen]
print(json.dumps(dict(version=version, implementation=hashlib.sha256((BASE/"predict.cc").read_bytes()).hexdigest(),
                      scope="gzip -n -c, zero-based header byte 8", known=len(seen), held_out=len(held),
                      held_out_exact=sum(pred[r["setting"]] == r["byte"] for r in held),
                      exact=summary["exact"], total=summary["expected"], passed=summary["checks_passed"]), indent=2))
raise SystemExit(run.returncode)
