# Development and testing

The target is Linux GNU gzip 1.15. The original was built separately from `gzip-1.15.tar.xz` with SHA-256 `9aa0cc780dec156b8282844833b342ab7cb08c25d2cd9a1869cdd0df31deff48`. The program under test receives only the requested flags and input bytes. All reference data, analyzer observations and intermediate outputs stay outside the executable.

## Implementation

- [gzip.cc](../src/gzip.cc) parses the stdin/stdout options and frames an encoded member.
- [deflate.cc](../src/deflate.cc) finds matches in a sliding dictionary and chooses greedy or lazy traversal. Near EOF, the search ranks matches before clipping to available bytes.
- [block.h](../src/block.h) chooses stored, fixed or dynamic blocks. [huffman.h](../src/huffman.h) computes length-limited codes and writes bits.
- [inflate.cc](../src/inflate.cc) parses a member, decodes blocks and reconstructs overlapping matches in a bounded output window. [format.h](../src/format.h) and [crc32.cc](../src/crc32.cc) are shared by both directions.

## Reproduce the tests

Use a standalone GNU gzip 1.15 executable, a C++17 compiler, Python 3.9+, GNU tar and [ReMatch](https://github.com/sherlock55341/ReMatch) on PATH. Run from the project root after [building the executable](../README.md#build). Pick new task directories for repeat runs.

```bash
ref=/path/to/gzip-1.15
python3 tests/synthetic.py "$ref" build/rm-gzip --random 1200
python3 tests/verify_archives.py "$ref" /path/to/inputs/*.gz \
    --repeats 6 --rematch "$(command -v rematch)" --work .rematch/encode-trial
timeout 360 python3 tests/verify_tgz.py "$ref" /path/to/archives/*.tgz \
    --repeats 6 --rematch "$(command -v rematch)" --work .rematch/decode-trial
```

The compression test decodes the original archives and compares fresh encodings of the payloads. Original filenames, timestamps and compression settings may differ. Choose distinct basenames. The encoding harness limits each archive and decoded input to 64 MiB. The decoding harness compares stdout against the original byte by byte in chunks, checks a tar listing and never extracts members. It supports larger archives.

For a sanitizer run, build the same sources with `-O2 -g -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie`. Run the synthetic suite with `ASAN_OPTIONS=halt_on_error=1` and `UBSAN_OPTIONS=halt_on_error=1`. Keep instrumented binaries outside performance tests.

## Scope of the results

| Check | Outcome |
| --- | --- |
| Encode six payloads at all nine levels | 54 identical members, 54 successful decodes and 54 corrupted CRCs rejected by GNU gzip |
| Decode 14 ISPD19 `.tgz` files | 2,124,779,520 identical tar bytes and 14 readable listings |
| Synthetic checks | 108 boundary cases under sanitizers and 1,200 seeded cases in the release build |

The final combined executable was measured using six rounds per workload, with one baseline, one repeat of the original and one candidate in rotating order after warm-up. For compression the entire process reads and writes pipes. For decompression both programs read files and discard stdout. Byte comparison, integrity tests and listing are separate. A blocking wait for process exit avoids short-duration rounding from polling. A timeout applies to the overall harness.

For compression, the sum of candidate medians was 1.37 times the sum of baseline medians, with a maximum individual ratio of 1.64. For decompression the ratios were 1.15 and 1.27. Each workload passed the inclusive 2.0 limit. These figures describe this machine and workload. The [encoding](../ACCEPTANCE.md) and [decoding](../tests/DECODE.md) plans define the acceptance boundaries.

## Earlier experiments

The [initial header experiment](https://github.com/sherlock55341/rm-gzip/tree/2b624be) exposed [five observations](../experiments/header/observation.json) before checking [49 reserved pairs](../experiments/header/result.json). The [first complete encoder](https://github.com/sherlock55341/rm-gzip/commit/6a3d913) was frozen before the six source archives were decoded. See the [archive fingerprints](../archive-results.json). Subsequent optimizations reused these inputs for regression tests. The [encoder-only summary](../results/optimized.json) covers the earlier seven-pair run and its independent challenge. The combined build adds the decoder and shared checksum code.
