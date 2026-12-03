#include "inflate.hpp"

#include <algorithm>

#include <array>
#include <stdexcept>

namespace skyroads {
namespace {

struct BitReader {
    const std::uint8_t* data;
    std::size_t size;
    std::size_t pos = 0;
    std::uint32_t bitbuf = 0;
    int bitcnt = 0;

    int bits(int need) {
        std::uint32_t val = bitbuf;
        while (bitcnt < need) {
            if (pos >= size) throw std::runtime_error("deflate: truncated input");
            val |= std::uint32_t(data[pos++]) << bitcnt;
            bitcnt += 8;
        }
        bitbuf = val >> need;
        bitcnt -= need;
        return int(val & ((1u << need) - 1u));
    }
};

constexpr int kMaxBits = 15;

struct Huffman {
    std::array<short, kMaxBits + 1> count{};
    std::array<short, 288> symbol{};
};

int decode(BitReader& in, const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
        code |= in.bits(1);
        const int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    throw std::runtime_error("deflate: invalid Huffman code");
}

void construct(Huffman& h, const short* length, int n) {
    h.count.fill(0);
    for (int s = 0; s < n; ++s) h.count[length[s]]++;
    if (h.count[0] == n) return;
    int left = 1;
    for (int len = 1; len <= kMaxBits; ++len) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) throw std::runtime_error("deflate: over-subscribed code");
    }
    std::array<short, kMaxBits + 1> offs{};
    for (int len = 1; len < kMaxBits; ++len) offs[len + 1] = short(offs[len] + h.count[len]);
    for (int s = 0; s < n; ++s) {
        if (length[s] != 0) h.symbol[offs[length[s]]++] = short(s);
    }
}

constexpr short kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                                31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr short kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr short kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                 6145, 8193, 12289, 16385, 24577};
constexpr short kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                  6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

[[noreturn]] void too_much() { throw std::runtime_error("deflate: more data than declared"); }

void codes(BitReader& in, std::vector<std::uint8_t>& out, std::size_t max_output, const Huffman& lencode,
           const Huffman& distcode) {
    for (;;) {
        int symbol = decode(in, lencode);
        if (symbol < 256) {
            if (out.size() >= max_output) too_much();
            out.push_back(std::uint8_t(symbol));
        } else if (symbol == 256) {
            return;
        } else {
            symbol -= 257;
            if (symbol >= 29) throw std::runtime_error("deflate: bad length symbol");
            const int len = kLenBase[symbol] + in.bits(kLenExtra[symbol]);
            const int ds = decode(in, distcode);
            if (ds >= 30) throw std::runtime_error("deflate: bad distance symbol");
            const std::size_t dist = std::size_t(kDistBase[ds] + in.bits(kDistExtra[ds]));
            if (dist > out.size()) throw std::runtime_error("deflate: distance too far");
            const std::size_t from = out.size() - dist;
            if (std::size_t(len) > max_output - out.size()) too_much();
            for (int i = 0; i < len; ++i) out.push_back(out[from + std::size_t(i)]);
        }
    }
}

} // namespace

std::vector<std::uint8_t> inflate_raw(const std::uint8_t* data, std::size_t size,
                                      std::size_t max_output) {
    BitReader in{data, size};
    std::vector<std::uint8_t> out;
    // The declared size is a claim: reserve what this much input could
    // plausibly give, and let the vector grow to the rest.
    out.reserve(std::min(max_output, size * 8 + 4096));
    int last = 0;
    do {
        last = in.bits(1);
        const int type = in.bits(2);
        if (type == 0) {
            in.bitbuf = 0;
            in.bitcnt = 0;
            if (in.pos + 4 > in.size) throw std::runtime_error("deflate: truncated stored block");
            const unsigned len = unsigned(in.data[in.pos]) | (unsigned(in.data[in.pos + 1]) << 8);
            const unsigned nlen = unsigned(in.data[in.pos + 2]) | (unsigned(in.data[in.pos + 3]) << 8);
            in.pos += 4;
            if (len != (~nlen & 0xFFFFu)) throw std::runtime_error("deflate: stored length mismatch");
            if (in.pos + len > in.size) throw std::runtime_error("deflate: truncated stored data");
            if (len > max_output - out.size()) too_much();
            out.insert(out.end(), in.data + in.pos, in.data + in.pos + len);
            in.pos += len;
        } else if (type == 1) {
            static const auto fixed = [] {
                std::pair<Huffman, Huffman> t;
                short lengths[288];
                int s = 0;
                for (; s < 144; ++s) lengths[s] = 8;
                for (; s < 256; ++s) lengths[s] = 9;
                for (; s < 280; ++s) lengths[s] = 7;
                for (; s < 288; ++s) lengths[s] = 8;
                construct(t.first, lengths, 288);
                for (s = 0; s < 30; ++s) lengths[s] = 5;
                construct(t.second, lengths, 30);
                return t;
            }();
            codes(in, out, max_output, fixed.first, fixed.second);
        } else if (type == 2) {
            static constexpr short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                                11, 4, 12, 3, 13, 2, 14, 1, 15};
            const int nlen = in.bits(5) + 257;
            const int ndist = in.bits(5) + 1;
            const int ncode = in.bits(4) + 4;
            if (nlen > 286 || ndist > 30) throw std::runtime_error("deflate: bad counts");
            short lengths[320] = {};
            for (int i = 0; i < ncode; ++i) lengths[order[i]] = short(in.bits(3));
            Huffman lencode, distcode;
            construct(lencode, lengths, 19);
            int index = 0;
            while (index < nlen + ndist) {
                int symbol = decode(in, lencode);
                if (symbol < 16) {
                    lengths[index++] = short(symbol);
                } else {
                    short len = 0;
                    int repeat = 0;
                    if (symbol == 16) {
                        if (index == 0) throw std::runtime_error("deflate: repeat without length");
                        len = lengths[index - 1];
                        repeat = 3 + in.bits(2);
                    } else if (symbol == 17) {
                        repeat = 3 + in.bits(3);
                    } else {
                        repeat = 11 + in.bits(7);
                    }
                    if (index + repeat > nlen + ndist) throw std::runtime_error("deflate: too many lengths");
                    while (repeat--) lengths[index++] = len;
                }
            }
            construct(lencode, lengths, nlen);
            construct(distcode, lengths + nlen, ndist);
            codes(in, out, max_output, lencode, distcode);
        } else {
            throw std::runtime_error("deflate: invalid block type");
        }
    } while (!last);
    return out;
}

} // namespace skyroads
