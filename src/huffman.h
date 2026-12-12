#pragma once

#include "deflate.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace gzip_member {
using Counts = std::vector<unsigned>;

class BitStream {
    unsigned buffer = 0;
    int used = 0;
public:
    Bytes& bytes;

    explicit BitStream(Bytes& output) : bytes(output) {}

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
};

// Resolve equal weights by subtree height. A tie between children goes to
// the right, while the entry already at the parent wins an equal comparison.
inline Bytes widths(const Counts& frequency, unsigned limit) {
    struct Node { unsigned weight, height = 0, parent = 0, bits = 0; };
    std::vector<Node> nodes;
    Counts heap{0}, removed;
    nodes.reserve(2 * frequency.size());
    heap.reserve(frequency.size() + 1);
    removed.reserve(2 * frequency.size());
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
}  // namespace gzip_member
