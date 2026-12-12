# rm-gzip

A small C++17 command-line tool that compresses data into a gzip file and decompresses a single gzip member. It reads standard input and writes standard output. You can use it in pipelines or with shell redirection. The executable needs no external compression library.

## Build

Use a C++17 compiler on Linux. From the project root, run

```sh
mkdir -p build
c++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror src/*.cc -o build/rm-gzip
```

## Compress and decompress a file

```sh
printf 'Hello from rm-gzip\n' > message.txt
build/rm-gzip -n -c -6 < message.txt > message.txt.gz
build/rm-gzip -dc < message.txt.gz > restored.txt
cmp message.txt restored.txt
```

Use different input and output paths. The shell truncates a redirected output file before the program starts.

## Work with a .tgz archive

A `.tgz` or `.tar.gz` file is a tar archive compressed with gzip. To list its contents without extracting any files, pipe the decompressed data to `tar`.

```sh
build/rm-gzip -dc < archive.tgz | tar -tf -
```

To keep the uncompressed tar archive or compress it again, use

```sh
build/rm-gzip -dc < archive.tgz > archive.tar
build/rm-gzip -n -c -9 < archive.tar > repacked.tgz
```

## Options and limits

| Option | Behavior |
| --- | --- |
| `-1` through `-9` | Choose the compression level. The default is `-6`. |
| `-d`, `-dc` or `-cd` | Decode one member and verify its CRC32 and uncompressed size. |
| `-n` | Omit the filename and timestamp. This is always enabled for compression. |
| `-c` | Write to stdout. This is the default. |

The tool buffers the input. Compression also buffers the output. Decompression keeps a sliding output window. A corrupt stream can produce partial output before the integrity check fails. Check the exit status before using the result. Success returns 0, data or I/O errors return 1, and unsupported options return 2.

There is no in-place file replacement, tar extraction, recursive mode or concatenated-member support. See [development and testing](docs/testing.md) for the implementation, compatibility scope, performance measurements and [ReMatch](https://github.com/sherlock55341/ReMatch) workflow.
