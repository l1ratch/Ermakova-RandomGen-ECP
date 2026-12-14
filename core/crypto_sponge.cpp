// crypto_sponge.cpp - постобработка энтропии: фон Нейман + ARX-пул на 512 бит.
#include "crypto_sponge.hpp"

#include <stdexcept>

std::vector<uint8_t> von_neumann(const std::vector<uint8_t>& input) {
    std::vector<uint8_t> output;
    uint8_t out_byte = 0;
    int out_bits = 0;
    int previous = -1;

    for (uint8_t byte : input) {
        for (int bit_index = 0; bit_index < 8; ++bit_index) {
            const int bit = (byte >> bit_index) & 1;
            if (previous < 0) {
                previous = bit;
                continue;
            }
            if (previous != bit) {
                // 01 -> 0 (previous == 0), 10 -> 1 (previous == 1)
                out_byte |= static_cast<uint8_t>(previous) << out_bits;
                if (++out_bits == 8) {
                    output.push_back(out_byte);
                    out_byte = 0;
                    out_bits = 0;
                }
            }
            previous = -1;
        }
    }

    if (out_bits > 0) {
        output.push_back(out_byte);
    }
    return output;
}

namespace {

uint64_t rotl(uint64_t value, int bits) {
    return (value << bits) | (value >> (64 - bits));
}

}  // namespace

CryptoSponge::CryptoSponge()
    : buffer_(0), buffered_bits_(0), absorb_index_(0) {
    // Начальное состояние фиксированное: оно нужно лишь как рабочая память,
    // настоящая энтропия приходит с датчиков при каждом обращении.
    static const uint64_t seed[8] = {
        0x243F6A8885A308D3ull, 0x13198A2E03707344ull,
        0xA4093822299F31D0ull, 0x082EFA98EC4E6C89ull,
        0x452821E638D01377ull, 0xBE5466CF34E90C6Cull,
        0xC0AC29B7C97C50DDull, 0x3F84D5B5B5470917ull,
    };
    for (int i = 0; i < 8; ++i) {
        state_[i] = seed[i];
    }
}

void CryptoSponge::mix() {
    // 20 раундов ARX (сложение, вращение, XOR).
    for (int round = 0; round < 20; ++round) {
        const uint64_t constant = 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(round);
        for (int i = 0; i < 8; ++i) {
            uint64_t& a = state_[i];
            uint64_t& b = state_[(i + 1) % 8];
            uint64_t& c = state_[(i + 3) % 8];
            a += b + constant;
            a = rotl(a, 13) ^ c;
            c = rotl(c, 7) + a;
            b ^= rotl(a, 17);
        }
    }
}

void CryptoSponge::absorb_u64(uint64_t value) {
    state_[absorb_index_] ^= value;
    absorb_index_ = (absorb_index_ + 1) % 8;
    mix();
}

void CryptoSponge::absorb(const uint8_t* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        buffer_ |= static_cast<uint64_t>(data[i]) << buffered_bits_;
        buffered_bits_ += 8;
        if (buffered_bits_ == 64) {
            absorb_u64(buffer_);
            buffer_ = 0;
            buffered_bits_ = 0;
        }
    }
}

void CryptoSponge::flush() {
    if (buffered_bits_ > 0) {
        absorb_u64(buffer_);
        buffer_ = 0;
        buffered_bits_ = 0;
    }
}

void CryptoSponge::squeeze(uint8_t* out, size_t size) {
    size_t written = 0;
    while (written < size) {
        mix();
        for (int word = 0; word < 8 && written < size; ++word) {
            for (int byte = 0; byte < 8 && written < size; ++byte) {
                out[written++] = static_cast<uint8_t>(state_[word] >> (byte * 8));
            }
        }
    }
}

// Равномерное число в [1, q-1]: берём ровно столько бит, сколько у q,
// и отбрасываем кандидатов вне диапазона (rejection sampling).
BigInt CryptoSponge::squeeze_uniform(const BigInt& q) {
    if (q <= BigInt(2)) {
        throw std::runtime_error("CryptoSponge::squeeze_uniform: модуль слишком мал");
    }

    const size_t bits = q.bit_length();
    const size_t bytes = (bits + 7) / 8;
    std::vector<uint8_t> buffer(bytes);
    const BigInt mask_modulus = BigInt::shl(BigInt(1), bits);  // 2^bits

    for (;;) {
        squeeze(buffer.data(), buffer.size());
        BigInt value = BigInt::mod(BigInt::from_bytes_le(buffer.data(), buffer.size()), mask_modulus);
        if (!value.is_zero() && value < q) {
            return value;
        }
    }
}
