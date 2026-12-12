// Independent single-member gzip encoder for standard input, no name or timestamp.
// All bit counts below are for DEFLATE, excluding the outer header and trailer.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <utility>
#include <vector>

int predict(int level);

namespace {
using Bytes = std::vector<unsigned char>;
using Counts = std::vector<unsigned>;

class BitStream {
    unsigned buffer = 0;
    int used = 0;
public:
    Bytes bytes;

    void emit(unsigned value, int width) {
        buffer |= value << used;
        used += width;
        while (used >= 8) {
            bytes.push_back(static_cast<unsigned char>(buffer));
            buffer >>= 8;
            used -= 8;
        }
    }
    void align() {
        if (used) emit(0, 8 - used);
    }
    void word(uint32_t x) {
        emit(x & 65535u, 16);
        emit(x >> 16, 16);
    }
};

// Resolve equal weights by subtree height. A tie between children goes to
// the right, while the entry already at the parent wins an equal comparison.
Bytes widths(const Counts& frequency, unsigned limit) {
    struct Node { unsigned weight, height = 0, parent = 0, bits = 0; };
    std::vector<Node> nodes;
    Counts heap{0}, removed;
    int highest = -1;
    for (unsigned id = 0; id < frequency.size(); ++id) {
        nodes.push_back({frequency[id]});
        if (frequency[id]) {
            highest = static_cast<int>(id);
            heap.push_back(id);
        }
    }
    while (heap.size() < 3) {
        const unsigned id = highest <= 1 ? ++highest : 0;
        heap.push_back(id);
        nodes[id].weight = 1;
    }
    auto first = [&](unsigned a, unsigned b) {
        return nodes[a].weight != nodes[b].weight ? nodes[a].weight < nodes[b].weight
                                                  : nodes[a].height <= nodes[b].height;
    };
    auto sink = [&](unsigned index) {
        unsigned current = heap[index];
        for (unsigned child = 2 * index; child < heap.size(); child = 2 * index) {
            if (child + 1 < heap.size() && first(heap[child + 1], heap[child])) ++child;
            if (first(current, heap[child])) break;
            heap[index] = heap[child];
            index = child;
        }
        heap[index] = current;
    };
    for (unsigned i = (heap.size() - 1) / 2; i; --i) sink(i);
    while (heap.size() > 2) {
        const unsigned left = heap[1];
        heap[1] = heap.back();
        heap.pop_back();
        sink(1);
        const unsigned right = heap[1];
        removed.insert(removed.end(), {left, right});
        heap[1] = nodes[left].parent = nodes[right].parent = static_cast<unsigned>(nodes.size());
        nodes.push_back({nodes[left].weight + nodes[right].weight,
                         std::max(nodes[left].height, nodes[right].height) + 1});
        sink(1);
    }
    Bytes result(highest + 1);
    Counts population(limit + 1);
    int overflow = 0;
    for (auto it = removed.rbegin(); it != removed.rend(); ++it) {
        auto& node = nodes[*it];
        node.bits = nodes[node.parent].bits + 1;
        if (node.bits > limit) {
            node.bits = limit;
            ++overflow;
        }
        if (*it < result.size()) {
            result[*it] = static_cast<unsigned char>(node.bits);
            ++population[node.bits];
        }
    }
    if (overflow) {
        // Split a shorter leaf and free one slot at the maximum length.
        while (overflow > 0) {
            unsigned i = limit - 1;
            while (!population[i]) --i;
            --population[i];
            population[i + 1] += 2;
            --population[limit];
            overflow -= 2;
        }
        unsigned bits = limit;
        for (auto id : removed) {
            if (id >= result.size()) continue;
            while (!population[bits]) --bits;
            result[id] = static_cast<unsigned char>(bits);
            --population[bits];
        }
    }
    return result;
}

class Codebook {
    Counts reversed;
public:
    Bytes bits;
    explicit Codebook(Bytes lengths) : reversed(lengths.size()), bits(std::move(lengths)) {
        std::array<unsigned, 16> histogram{}, next{};
        for (auto n : bits) if (n) ++histogram[n];
        for (unsigned i = 1; i < 16; ++i)
            next[i] = 2 * (next[i-1] + histogram[i-1]);
        for (unsigned i = 0; i < bits.size(); ++i) {
            if (!bits[i]) continue;
            unsigned code = next[bits[i]]++;
            for (unsigned j = 0; j < bits[i]; ++j) {
                reversed[i] = (reversed[i] << 1) | (code & 1);
                code >>= 1;
            }
        }
    }
    void send(BitStream& stream, unsigned symbol) const {
        stream.emit(reversed[symbol], bits[symbol]);
    }
    unsigned cost(const Counts& freq) const {
        unsigned total = 0;
        for (unsigned i = 0; i < std::min(bits.size(), freq.size()); ++i)
            total += bits[i] * freq[i];
        return total;
    }
};

constexpr unsigned lengthBase[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
                                   35,43,51,59,67,83,99,115,131,163,195,227,258};
constexpr unsigned distanceBase[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
                                     257,385,513,769,1025,1537,2049,3073,4097,
                                     6145,8193,12289,16385,24577};
constexpr unsigned alphabet[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
constexpr unsigned lengthExtra(unsigned i) { return i < 8 || i == 28 ? 0 : i / 4 - 1; }
constexpr unsigned distanceExtra(unsigned i) { return i < 4 ? 0 : i / 2 - 1; }

struct Repeat {
    unsigned symbol, value, extra;
};

// Encode length runs separately for the literal and distance alphabets.
void runs(const Bytes& sizes, std::vector<Repeat>& codes) {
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
        unsigned l = std::upper_bound(std::begin(lengthBase), std::end(lengthBase), count) - lengthBase - 1;
        unsigned d = std::upper_bound(std::begin(distanceBase), std::end(distanceBase), back) - distanceBase - 1;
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

struct Tuning { unsigned good, defer, nice, probes; };
constexpr Tuning levels[] = {
    {}, {4,4,8,4}, {4,5,16,8}, {4,6,32,32}, {4,4,16,16},
    {8,16,32,32}, {8,16,128,128}, {8,32,128,256}, {32,128,258,1024}, {32,258,258,4096}
};

struct Match {
    unsigned length = 2;
    unsigned distance = 0;
};

class Dictionary {
    static constexpr size_t span = 32768;
    static constexpr size_t reach = span - 262;
    std::vector<size_t> heads = std::vector<size_t>(span);
    std::vector<size_t> older = std::vector<size_t>(span);
    const Bytes& text;
    const Tuning tuning;
    const size_t size;
    bool exhausted = false;

    // The search ranks matches before the caller clips to the remaining input.
    // After the two EOF bytes, the second half of a reused window still holds
    // the preceding 32 KiB. Model those bytes without reading past the input.
    unsigned look(size_t index) const {
        if (index < size) return text[index];
        if (index < size + 2 || index < 2 * span) return 0;
        return text[index - span];
    }
public:
    size_t base = 0;

    Dictionary(const Bytes& data, int level) : text(data), tuning(levels[level]), size(data.size()) {}

    // Positions are absolute. The first position of each slid window aliases
    // the empty-chain marker and must not be selected as a match.
    void advance(size_t pos) {
        if (exhausted || pos + 262 <= std::min(size, base + 2 * span)) return;
        exhausted = size <= base + 2 * span;
        if (pos >= base + span + reach) base += span;
    }

    size_t record(size_t pos) {
        if (pos + 2 >= size) return 0;
        unsigned h = ((text[pos] << 10) ^ (text[pos+1] << 5) ^ text[pos+2]) & (span - 1);
        size_t prev = heads[h];
        heads[h] = pos;
        older[pos % span] = prev;
        return prev;
    }

    Match search(size_t pos, unsigned threshold) {
        size_t candidate = record(pos);
        if (candidate <= base || pos - candidate > reach || pos - base > reach + span ||
            threshold >= tuning.defer) return {};
        const unsigned maxLen = static_cast<unsigned>(std::min<size_t>(258, size - pos));
        if (maxLen <= threshold) return {};
        unsigned probes = tuning.probes;
        if (threshold >= tuning.good) probes /= 4;
        Match result;
        do {
            if (threshold >= maxLen || text[pos + threshold] == text[candidate + threshold]) {
                unsigned count = 0;
                while (count < maxLen && text[pos + count] == text[candidate + count]) ++count;
                if (count == maxLen)
                    while (count < 258 && look(pos + count) == look(candidate + count)) ++count;
                if (count > threshold) {
                    result = {std::min(count, maxLen), static_cast<unsigned>(pos - candidate)};
                    threshold = count;
                    if (count >= tuning.nice) break;
                }
            }
            candidate = older[candidate % span];
        } while (candidate > base && pos - candidate < reach && --probes);
        return result;
    }
};

void deflate(BitStream& stream, const Bytes& data, int level) {
    Dictionary dict(data, level);
    Block block(stream, data, level);
    const bool fast = level <= 3;
    size_t pos = 0;
    bool pending = false;
    Match previous;
    while (pos < data.size()) {
        const size_t at = pos;
        auto current = dict.search(pos, previous.length);
        if (fast) {
            if (current.distance) {
                block.copy(current.length, current.distance);
                pos += current.length;
                if (current.length <= levels[level].defer)
                    for (size_t i = at + 1; i < pos; ++i) dict.record(i);
            } else {
                block.byte(data[pos++]);
            }
            block.boundary(at, pos, dict.base);
        } else {
            // A three-byte copy at a long distance is too expensive on the lazy path.
            if (current.length == 3 && current.distance > 4096) current = {};
            if (previous.distance && !current.distance) {
                block.copy(previous.length, previous.distance);
                pos = at - 1 + previous.length;
                for (size_t i = at + 1; i < pos; ++i) dict.record(i);
                block.boundary(at, pos, dict.base);
                previous = {};
                pending = false;
            } else {
                if (pending) {
                    block.byte(data[at - 1]);
                    block.boundary(at, at, dict.base);
                }
                previous = current;
                pending = true;
                ++pos;
            }
        }
        dict.advance(pos);
    }
    if (pending) block.byte(data.back());
    block.finish(pos, dict.base, true);
}

uint32_t crc32(const Bytes& input) {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < table.size(); ++i) {
        uint32_t x = i;
        for (int bit = 0; bit < 8; ++bit)
            x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0);
        table[i] = x;
    }
    uint32_t crc = 0xffffffffu;
    for (unsigned char b : input) crc = table[(crc ^ b) & 255] ^ (crc >> 8);
    return ~crc;
}

Bytes compress(const Bytes& input, int level) {
    BitStream stream;
    stream.bytes = {31, 139, 8, 0, 0, 0, 0, 0, static_cast<unsigned char>(predict(level)), 3};
    deflate(stream, input, level);
    stream.align();
    stream.word(crc32(input));
    stream.word(static_cast<uint32_t>(input.size()));
    return std::move(stream.bytes);
}
}  // namespace

int main(int argc, char** argv) {
    int level = 6;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!std::strcmp(arg, "-n") || !std::strcmp(arg, "-c")) continue;
        if (arg[0] == '-' && arg[1] >= '1' && arg[1] <= '9' && !arg[2]) level = arg[1] - '0';
        else {
            std::fprintf(stderr, "usage: rm-gzip [-n] [-c] [-1..-9] < input > output.gz\n");
            return 2;
        }
    }
    try {
        Bytes input;
        unsigned char buf[65536];
        while (const auto got = std::fread(buf, 1, sizeof buf, stdin))
            input.insert(input.end(), buf, buf + got);
        if (std::ferror(stdin)) return 1;
        auto output = compress(input, level);
        return std::fwrite(output.data(), 1, output.size(), stdout) == output.size() &&
               std::fflush(stdout) == 0 ? 0 : 1;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "rm-gzip: %s\n", ex.what());
        return 1;
    }
}
