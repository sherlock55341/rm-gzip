# Single-member decode acceptance

Use the 14 supplied ISPD19 gzip-compressed tar archives, starting with the smallest samples. Compare the complete stdout of a C++17 `-dc` implementation with the separately built GNU gzip 1.15 executable. Read the tar listing to confirm the payload type. Keep the original files unchanged and the archive contents local. Do not extract files. Multi-member files and tar extraction are outside this stage.

Use stdin and stdout only. Share the format constants and checksum with the encoder. No external decoder, archive-specific branch, references or captured output may be used by the implementation. Require a clean warning-as-error build. Retest encoding after shared code changes.

Measure wall time with file input and discarded output for both binaries. Exclude file listing, correctness checks and setup. Use one warm-up and at least three rounds with a second reference measurement per round, rotating order. Every candidate median must stay within 2.0 times the corresponding baseline median.

Challenge the result on new stored, fixed and dynamic blocks, overlapping copies, empty input, optional headers and malformed lengths or checksums. Invalid data must terminate with an error. Inspect dependencies and test a sanitizer build. A fresh reviewer must inspect failures before approval.
