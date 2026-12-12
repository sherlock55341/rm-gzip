#pragma once

#include <vector>

namespace gzip_member {
using Bytes = std::vector<unsigned char>;

// Append one raw DEFLATE stream to a byte-aligned gzip header.
void deflate(Bytes& output, const Bytes& input, int level);
}  // namespace gzip_member
