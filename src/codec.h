#pragma once

#include <vector>

namespace gzip_member {
using Bytes = std::vector<unsigned char>;

// Append one raw DEFLATE stream to a byte-aligned gzip header.
void deflate(Bytes& output, const Bytes& input, int level);

// Decode one gzip member to stdout and validate its length and checksum.
void decompress(const Bytes& input);
}  // namespace gzip_member
