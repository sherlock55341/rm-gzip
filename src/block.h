#pragma once

#include "huffman.h"

namespace gzip_member {
constexpr unsigned lengthBase[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
                                   35,43,51,59,67,83,99,115,131,163,195,227,258};
constexpr unsigned distanceBase[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
                                     257,385,513,769,1025,1537,2049,3073,4097,
                                     6145,8193,12289,16385,24577};
constexpr unsigned alphabet[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
constexpr unsigned lengthExtra(unsigned i) { return i < 8 || i == 28 ? 0 : i / 4 - 1; }
constexpr unsigned distanceExtra(unsigned i) { return i < 4 ? 0 : i / 2 - 1; }

// Distance codes above 256 have boundaries aligned to groups of 128.
// Two small tables replace the binary searches on every match.
template <size_t N, size_t M>
constexpr auto codeIndices(const unsigned (&base)[M], unsigned initial, unsigned step) {
    std::array<unsigned char, N> result{};
    for (unsigned i = 0, code = 0; i < N; ++i) {
        while (code + 1 < M && base[code + 1] <= initial + i * step) ++code;
        result[i] = static_cast<unsigned char>(code);
    }
    return result;
}
constexpr auto lengths = codeIndices<259>(lengthBase, 0, 1);
constexpr auto nearDistances = codeIndices<256>(distanceBase, 1, 1);
constexpr auto farDistances = codeIndices<256>(distanceBase, 1, 128);

struct Repeat {
    unsigned symbol, value, extra;
};

// Encode length runs separately for the literal and distance alphabets.
inline void runs(const Bytes& sizes, std::vector<Repeat>& codes) {
    for (size_t i = 0; i < sizes.size();) {
        unsigned n = sizes[i];
        size_t end = i + 1;
        while (end < sizes.size() && sizes[end] == n) ++end;
        unsigned left = static_cast<unsigned>(end - i);
        i = end;
        if (n) {
            codes.push_back({n, 0, 0});
            --left;
        }
        while (left >= 3) {
            unsigned count = std::min(left, n ? 6u : 138u);
            if (n) codes.push_back({16, count - 3, 2});
            else if (count <= 10) codes.push_back({17, count - 3, 3});
            else codes.push_back({18, count - 11, 7});
            left -= count;
        }
        for (unsigned j = 0; j < left; ++j) codes.push_back({n, 0, 0});
    }
}

struct Token {
    unsigned symbol, distance, lengthTail, distanceTail;
};

class Block {
    std::vector<Token> tokens;
    Counts literal = Counts(286), distance = Counts(30);
    unsigned matches = 0, lengthBits = 0, distanceBits = 0;
    size_t start = 0;
    BitStream& output;
    const Bytes& input;
    int level;

    void encode(const Codebook& ll, const Codebook& dd) {
        for (const auto& t : tokens) {
            ll.send(output, t.symbol);
            if (t.symbol < 257) continue;
            output.emit(t.lengthTail, lengthExtra(t.symbol - 257));
            dd.send(output, t.distance);
            output.emit(t.distanceTail, distanceExtra(t.distance));
        }
        ll.send(output, 256);
    }
public:
    Block(BitStream& out, const Bytes& data, int lev) : output(out), input(data), level(lev) {
        tokens.reserve(32767);
    }
    void byte(unsigned b) {
        ++literal[b];
        tokens.push_back({b, 0, 0, 0});
    }
    void copy(unsigned count, unsigned back) {
        const unsigned l = lengths[count];
        const unsigned d = back <= 256 ? nearDistances[back - 1] : farDistances[(back - 1) >> 7];
        tokens.push_back({257 + l, d, count - lengthBase[l], back - distanceBase[d]});
        lengthBits += lengthExtra(l);
        distanceBits += distanceExtra(d);
        ++literal[257 + l];
        ++distance[d];
        ++matches;
    }
    void boundary(size_t cursor, size_t end, size_t windowStart) {
        size_t n = tokens.size();
        bool early = level > 2 && n % 4096 == 0 && matches < n / 2 &&
                     n + (matches * 5 + distanceBits) / 8 < (cursor - start) / 2;
        if (early || n == 32767) finish(end, windowStart, false);
    }
    void finish(size_t end, size_t windowStart, bool final) {
        static const Codebook fixedLiterals([] {
            Bytes b(288, 8);
            std::fill(b.begin() + 144, b.begin() + 256, 9);
            std::fill(b.begin() + 256, b.begin() + 280, 7);
            return b;
        }());
        static const Codebook fixedDistances(Bytes(32, 5));
        ++literal[256];
        const Codebook ll(widths(literal, 15)), dd(widths(distance, 15));
        std::vector<Repeat> schedule;
        runs(ll.bits, schedule);
        runs(dd.bits, schedule);
        Counts counts(19);
        unsigned metaBits = 14;
        for (auto r : schedule) {
            ++counts[r.symbol];
            metaBits += r.extra;
        }
        auto sizes = widths(counts, 7);
        sizes.resize(19);
        unsigned h = 19;
        while (h > 4 && !sizes[alphabet[h-1]]) --h;
        Codebook meta(sizes);
        metaBits += 3 * h + meta.cost(counts);
        const unsigned shared = lengthBits + distanceBits + 3 + 7;
        const unsigned fixed = (shared + fixedLiterals.cost(literal) + fixedDistances.cost(distance)) / 8;
        const unsigned dynamic = (shared + metaBits + ll.cost(literal) + dd.cost(distance)) / 8;
        size_t raw = end - start;
        output.emit(final, 1);
        if (start >= windowStart && raw <= 65535 && raw + 4 <= std::min(fixed, dynamic)) {
            output.emit(0, 2);
            output.align();
            output.emit(raw, 16);
            output.emit(65535u - raw, 16);
            output.bytes.insert(output.bytes.end(), input.begin() + start, input.begin() + end);
        } else if (fixed <= dynamic) {
            output.emit(1, 2);
            encode(fixedLiterals, fixedDistances);
        } else {
            output.emit(2, 2);
            output.emit(ll.bits.size() - 257, 5);
            output.emit(dd.bits.size() - 1, 5);
            output.emit(h - 4, 4);
            for (unsigned j = 0; j < h; ++j) output.emit(sizes[alphabet[j]], 3);
            for (auto r : schedule) {
                meta.send(output, r.symbol);
                output.emit(r.value, r.extra);
            }
            encode(ll, dd);
        }
        tokens.clear();
        std::fill(literal.begin(), literal.end(), 0);
        std::fill(distance.begin(), distance.end(), 0);
        matches = lengthBits = distanceBits = 0;
        start = end;
    }
};
}  // namespace gzip_member
