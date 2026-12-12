"""Measure warm processes with symmetric I/O and alternating program order."""
import os
import subprocess
from time import perf_counter_ns

ENV = {k: v for k, v in os.environ.items() if k != "GZIP"}


def run(*args, data=None):
    return subprocess.run(args, input=data, capture_output=True, check=True, timeout=60, env=ENV).stdout


def measure(target, encoder, data, flags, repeats):
    programs = (encoder, target)
    # The candidate is produced before consulting the reference on this payload.
    outputs = [run(p, *flags, data=data) for p in programs]
    samples = [[], []]
    for trial in range(repeats):
        for i in ((0, 1) if trial % 2 == 0 else (1, 0)):
            start = perf_counter_ns()
            result = run(programs[i], *flags, data=data)
            elapsed = (perf_counter_ns() - start) / 1e9
            if result != outputs[i]:
                raise ValueError(f"unstable output from {programs[i]}")
            samples[i].append(elapsed)
    return outputs[0], outputs[1], {"candidate": samples[0], "baseline": samples[1]}
