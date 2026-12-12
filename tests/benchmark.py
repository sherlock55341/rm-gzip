"""Measure paired trials and bind portable test observations to a ReMatch task."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
from time import perf_counter_ns

BASE = Path(__file__).resolve().parents[1]
SOURCES = sorted((BASE / "src").glob("*.cc"))
DELIVERABLES = SOURCES + sorted((BASE / "src").glob("*.h"))
TESTS = sorted((BASE / "tests").glob("*.py"))

ENV = {k: v for k, v in os.environ.items() if k != "GZIP"}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def run(*args, data=None):
    return subprocess.run(args, input=data, capture_output=True, check=True, timeout=60, env=ENV).stdout


def build(exe):
    run("c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror", *SOURCES, "-o", exe)


def measure(target, candidate, execute, repeats):
    # Produce the candidate before consulting the reference on this payload.
    outputs = [execute(p) for p in (candidate, target)]
    programs = [candidate, target, target]
    samples = [[], [], []]
    for trial in range(repeats):
        for slot in range(3):
            i = (trial + slot) % 3
            start = perf_counter_ns()
            result = execute(programs[i])
            elapsed = (perf_counter_ns() - start) / 1e9
            if result != outputs[min(i, 1)]:
                raise ValueError(f"unstable output from {programs[i]}")
            samples[i].append(elapsed)
    return outputs[0], outputs[1], dict(candidate=samples[0], baseline=samples[1], control=samples[2])


def write(work, name, values):
    out = work / (name + ".jsonl")
    with out.open("x", encoding="utf-8") as stream:
        for x in values:
            stream.write(json.dumps(x, separators=(",", ":")) + "\n")
    return out


def record(cli, work, label, expected, candidate, timings):
    run(cli, "init", work, "--reference", expected)
    files = [part for path in DELIVERABLES for part in ("--source", path)]
    files += [part for path in TESTS for part in ("--test-source", path)]
    report = subprocess.run([cli, "check", work, label, candidate, "--timings", timings, *files],
                            capture_output=True, timeout=60)
    if report.returncode not in (0, 1):
        raise RuntimeError(report.stderr.decode())
    return json.loads(report.stdout)
