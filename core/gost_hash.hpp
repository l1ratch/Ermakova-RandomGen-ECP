// gost_hash.hpp - ГОСТ Р 34.11-94, 256-битная хеш-функция.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace gost94 {

constexpr size_t HASH_SIZE = 32;

class GostHash {
public:
    GostHash();

    void update(const uint8_t* data, size_t size);
    void final(uint8_t digest[HASH_SIZE]);

private:
    uint32_t hash_[8];
    uint32_t sum_[8];
    uint32_t len_[8];
    uint8_t partial_[32];
    uint32_t partial_bytes_;

    void compress(const uint32_t m[8]);
    void process_block(const uint8_t block[32], uint32_t bits);
};

// Удобные обёртки.
void hash(const std::string& data, uint8_t digest[HASH_SIZE]);
std::string hash_hex(const std::string& data);

}  // namespace gost94
