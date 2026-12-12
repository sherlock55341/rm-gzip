# rm-gzip

An independent C++17 encoder for the Linux output of **GNU gzip 1.15, `-n -c`, levels 1–9**. This [ReMatch](https://github.com/sherlock55341/ReMatch) experiment tests entire gzip members, from the ten-byte header to the CRC32 and input length.

```sh
c++ -std=c++17 -O2 predict.cc deflate.cc -o /tmp/rm-gzip
printf 'one two one two\n' | /tmp/rm-gzip -n -c -6 | gzip -dc
```

[deflate.cc](deflate.cc) implements the sliding match search, greedy and lazy parsing, length-limited Huffman codes, block selection, bit packing and checksum. [predict.cc](predict.cc) provides the level-dependent header byte. The encoder uses the C++ standard library. It reads stdin, buffers the input and output, and writes one member to stdout. The default level is 6. File metadata, a decoder, streaming memory bounds and the rest of the GNU command line are outside this experiment.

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

## Repeat the comparison

Use an independently built GNU gzip 1.15 executable, Python 3.9+, a C++17 compiler and ReMatch on PATH. Supply local gzip archives with distinct basenames. The verifier limits each archive and decoded payload to 64 MiB. Pick a new work directory for each run.

```bash
rematch start
python3 verify_archives.py /path/to/gzip-1.15 /path/to/archives/*.gz \
    --rematch "$(command -v rematch)" --work .rematch/archives-01
rematch storage .rematch/archives-01 --verify
```

Use `--levels 169` for a quick sample. For an existing executable, replace `--rematch … --work …` with `--candidate /tmp/rm-gzip`. Only the source-build path records a ReMatch report. Inspect `details.jsonl` for the first differing byte, digests, sizes and timings. The production language policy comes from [.rematch.json](.rematch.json).

## How the test was separated

The reference was built from `gzip-1.15.tar.xz`, SHA-256 `9aa0cc780dec156b8282844833b342ab7cb08c25d2cd9a1869cdd0df31deff48`. Development used synthetic payloads, output comparisons and targeted REA/IDA observations of the compiled binary. The reference source tree was kept out of the implementation work. An end-of-input mismatch on synthetic data led to checking when the search compares matches and when it clips the length to available bytes.

Two independent test runs used the frozen binaries in a separate workspace. The first compared all 54 streams. The second checked the header, compressed payload, trailer, decoding and a corrupted CRC at levels 1, 6 and 9. The checked-in verifier now applies the CRC check to all levels. The tests establish the behavior on these inputs. New blind evaluations need fresh inputs and separate access to the reference.

### Earlier header experiment

The initial experiment exposed [five observations](observation.json) to one agent and handed its predictions to another. The [frozen function](https://github.com/sherlock55341/rm-gzip/commit/2b18004) matched all [49 held-out pairs](result.json) for header byte 8. This is a separate, narrower test.

```bash
python3 verify.py /path/to/gzip-1.15 --rematch "$(command -v rematch)" --work .rematch/header-01
```
