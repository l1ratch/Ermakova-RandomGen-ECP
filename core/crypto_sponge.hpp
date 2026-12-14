// crypto_sponge.hpp - экстрактор фон Неймана и 512-битный пул состояния.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "bigint.hpp"

// Экстрактор фон Неймана: пары 01 -> 0, 10 -> 1, пары 00 и 11 отбрасываются.
std::vector<uint8_t> von_neumann(const std::vector<uint8_t>& input);

class CryptoSponge {
public:
    CryptoSponge();

    void absorb(const uint8_t* data, size_t size);
    void absorb_u64(uint64_t value);

    // Выдаёт байты из состояния (состояние при этом перемешивается).
    void squeeze(uint8_t* out, size_t size);

    // Дописывает в состояние неполное последнее слово (если осталось).
    void flush();

    // Равномерное число в [1, q-1] методом отбраковки.
    BigInt squeeze_uniform(const BigInt& q);

private:
    uint64_t state_[8];
    uint64_t buffer_;
    int buffered_bits_;
    int absorb_index_;

    void mix();
};
