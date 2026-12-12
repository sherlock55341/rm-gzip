#include "deflate.h"
#include "block.h"

#include <cstring>

namespace gzip_member {
namespace {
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
                // memcpy permits unaligned loads on all targets. Only compare complete words.
                while (count + 8 <= maxLen) {
                    uint64_t a, b;
                    std::memcpy(&a, text.data() + pos + count, 8);
                    std::memcpy(&b, text.data() + candidate + count, 8);
                    if (a != b) break;
                    count += 8;
                }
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
}  // namespace

void deflate(Bytes& output, const Bytes& data, int level) {
    BitStream stream(output);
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
    stream.align();
}
}  // namespace gzip_member
