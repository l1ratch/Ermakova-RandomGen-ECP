// rng_fast.hpp - быстрый генератор для раундов FFS и параметра k подписи.
// Один тепловой цикл TRNG даёт seed, дальше миллионы чисел без нагрева CPU.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "bigint.hpp"

namespace auction {

class FastRng {
public:
    explicit FastRng(uint64_t seed = 0x9E3779B97F4A7C15ull);

    uint64_t next64();
    uint32_t next32();
    int next_bit() { return static_cast<int>(next64() & 1u); }

    // Равномерное число в [0, q). Для q <= 1 возвращает 0.
    BigInt below(const BigInt& q);

private:
    uint64_t state_;
};

// Один тепловой цикл lab1 -> 64-битный seed. Если Core Temp недоступен,
// используется программный источник и used_thermal = false (видно в журнале).
uint64_t thermal_seed(const std::function<void(const std::string&)>& log,
                      bool& used_thermal);

}  // namespace auction
