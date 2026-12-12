# rm-gzip

An independent C++17 encoder for the Linux output of **GNU gzip 1.15, `-n -c`, levels 1–9**. This [ReMatch](https://github.com/sherlock55341/ReMatch) experiment tests entire gzip members, from the ten-byte header to the CRC32 and input length.

```sh
c++ -std=c++17 -O2 src/*.cc -o /tmp/rm-gzip
printf 'one two one two\n' | /tmp/rm-gzip -n -c -6 | gzip -dc
```

[deflate.cc](src/deflate.cc) implements the sliding match search, greedy and lazy parsing, length-limited Huffman codes, block selection, bit packing and checksum. [gzip.cc](src/gzip.cc) handles the header and CRC. [block.h](src/block.h) selects and emits a block with the codebooks in [huffman.h](src/huffman.h). The encoder uses the C++ standard library. It reads stdin, buffers the input and output, and writes one member to stdout. The default level is 6. File metadata, a decoder, streaming memory bounds and the rest of the GNU command line are outside this experiment.

## What matched

The [frozen encoder](https://github.com/sherlock55341/rm-gzip/commit/6a3d913) was pushed before the six reserved archives were decoded. Each payload was recompressed at all nine levels by both programs.

| Input | Levels with identical bytes | Successful round trips |
| --- | ---: | ---: |
| GDB README | 9/9 | 9/9 |
| PostScript reference card | 9/9 | 9/9 |
| UTF-8 character map | 9/9 | 9/9 |
| X11 PCF font | 9/9 | 9/9 |
| Node.js API JSON | 9/9 | 9/9 |
| Valgrind manual PDF | 9/9 | 9/9 |
| **Total** | **54/54** | **54/54** |

The reference is a fresh `gzip -n -c` encoding of each decoded payload. The original archives can carry different timestamps, names and encoder settings. The verifier also flips a CRC bit in each successful candidate and checks that GNU gzip rejects it. [Results and SHA-256 digests](archive-results.json) identify the exact inputs and encoder sources.

## Performance and review

[Acceptance criteria](ACCEPTANCE.md) were committed before optimizing the encoder. The [paired results](results/optimized.json) include seven trials per input and level after warm-up. The sum of candidate medians was 6.546 s against 4.855 s for the original. The largest individual ratio was 1.6002, below the 2.0 limit. Hardware, process launch and I/O affect these measurements.

The independent reviewer compiled the new implementation and compared 90 fresh inputs at all nine levels. All 810 streams matched and decoded. The test suite also passed 108 boundary examples with AddressSanitizer and UndefinedBehaviorSanitizer and 1,200 seeded comparisons in a release build.

## Repeat the comparison

Use an independently built GNU gzip 1.15 executable, Python 3.9+, a C++17 compiler and ReMatch on PATH. Supply local gzip archives with distinct basenames. The verifier limits each archive and decoded payload to 64 MiB. Pick a new work directory for each run.

```bash
rematch start
python3 tests/verify_archives.py /path/to/gzip-1.15 /path/to/archives/*.gz \
    --rematch "$(command -v rematch)" --work .rematch/archives-01
rematch storage .rematch/archives-01 --verify
rematch review .rematch/archives-01 optimized
python3 tests/synthetic.py /path/to/gzip-1.15 /tmp/rm-gzip --random 1200
```

Use `--levels 169` for a quick sample. For an existing executable, replace `--rematch … --work …` with `--candidate /tmp/rm-gzip`. Only the source-build path records a ReMatch report. Inspect `details.jsonl` for the first differing byte, digests, sizes and timings. The production language policy comes from [.rematch.json](.rematch.json).

## How the test was separated

The reference was built from `gzip-1.15.tar.xz`, SHA-256 `9aa0cc780dec156b8282844833b342ab7cb08c25d2cd9a1869cdd0df31deff48`. Development used synthetic payloads, output comparisons and targeted REA/IDA observations of the compiled binary. The reference source tree was kept out of the implementation work. An end-of-input mismatch on synthetic data led to checking when the search compares matches and when it clips the length to available bytes.

Two independent test runs used the frozen binaries in a separate workspace. The first compared all 54 streams. The second checked the header, compressed payload, trailer, decoding and a corrupted CRC at levels 1, 6 and 9. The checked-in verifier now applies the CRC check to all levels. The tests establish the behavior on these inputs. New blind evaluations need fresh inputs and separate access to the reference.

### Earlier header experiment

The initial experiment exposed [five observations](experiments/header/observation.json) to one agent and handed its predictions to another. The [frozen function](https://github.com/sherlock55341/rm-gzip/commit/2b18004) matched all [49 held-out pairs](experiments/header/result.json) for header byte 8. The [original one-byte exercise](https://github.com/sherlock55341/rm-gzip/tree/2b624be) remains available in history. The full-stream check also covers this byte.
