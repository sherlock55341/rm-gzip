# Acceptance criteria for the optimized encoder

Set before changing the frozen full-stream implementation in `6a3d913`. The six archive payloads have already been used for evaluation. They are regression inputs for this optimization.

## Scope and independence

- Encode one Linux gzip member from stdin at levels 1 through 9 with `-n -c`. The default level is 6. Preserve the single-member memory model.
- Runtime inputs are the payload and flags. Use C++17 and the standard library. No reference binary, compression library, traces, saved answers, archive-specific rules or reference source at runtime.
- Keep the encoder separate from the verifier. Organize framing, match selection, block coding and prefix codes by responsibility. Compile with warnings as errors and remove unused experiments.

## Behavior

- Compare every byte against GNU gzip 1.15 on the six archived payloads identified in `archive-results.json`. All 54 archive/level pairs must match. Decode every result and reject a flipped CRC bit with the reference tool.
- Check empty inputs, single bytes, repetitive data, incompressible bytes, 32 KiB window boundaries and short suffixes. Include a deterministic randomized sweep and a sanitizer build.
- Keep the first mismatching byte and the complete failing input description. A new mismatch blocks acceptance.

## Performance

Time both prebuilt binaries on the same machine using the same bytes, flags, I/O and process boundary. Exclude build, archive decoding, verification, hashing and reporting. Use a warm-up and at least three paired trials with alternating execution order. For **every** archive and level, candidate median wall time must be at most **2.0 times** the original median. Report both the largest ratio and the sum of medians. Averages cannot excuse an individual violation.

## Independent challenge

A reviewer should try to invalidate these claims using fresh inputs, check the input and dependency boundary, inspect the timing method and look for unneeded code. Bind findings to the tested source revision and keep unresolved failures visible.
