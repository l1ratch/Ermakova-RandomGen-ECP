// gost_params.cpp - Процедура A ГОСТ Р 34.10-94 на собственном BigInt.
// Математика по открытой реализации 2-H4RD/University (num_generator.py),
// но энтропия comes from ThermalTRNG (температуры CPU), а не из time/LCG.
#include "gost_params.hpp"

#include <cstdlib>
#include <stdexcept>
#include <vector>

#include "trng_gost.hpp"

namespace {

uint64_t to_u64(const BigInt& value) {
    return std::strtoull(value.to_hex().c_str(), nullptr, 16);
}

BigInt div_quotient(const BigInt& a, const BigInt& b) {
    BigInt q, r;
    BigInt::div_mod(a, b, q, r);
    return q;
}

// Процедура A требует, чтобы 2 был первообразным корнем по модулю
// стартового простого ps, иначе цепочка p_i не строится.
bool is_two_primitive_root(const BigInt& prime) {
    BigInt group = BigInt::sub(prime, BigInt(1));
    BigInt remaining = group;

    for (uint64_t factor = 2; factor <= 65536; ++factor) {
        if (BigInt::mod(remaining, BigInt(factor)) != BigInt(0)) {
            continue;
        }
        while (BigInt::mod(remaining, BigInt(factor)) == BigInt(0)) {
            remaining = div_quotient(remaining, BigInt(factor));
        }
        if (BigInt::mod_pow(BigInt(2), div_quotient(group, BigInt(factor)), prime) ==
            BigInt(1)) {
            return false;
        }
    }
    if (remaining > BigInt(1)) {
        if (BigInt::mod_pow(BigInt(2), div_quotient(group, remaining), prime) == BigInt(1)) {
            return false;
        }
    }
    return true;
}

}  // namespace

GostParameters generate_gost_parameters(int t0) {
    if (t0 < 32) {
        throw std::runtime_error("ГОСТ: t0 должно быть не менее 32 бит");
    }

    // Один тепловой цикл даёт 256-битный seed; из него выводим x0, c и
    // стартовое простое - без дополнительных обращений к времени.
    ThermalTRNG trng;
    const BigInt seed = trng.generate_uniform(BigInt::shl(BigInt(1), 256));

    const uint64_t x0 = 1 + to_u64(BigInt::mod(BigInt::add(seed, BigInt(1)),
                                              BigInt(65535)));
    uint64_t c = 1 + to_u64(BigInt::mod(BigInt::mul(BigInt(3), seed),
                                       BigInt(65535)));
    if ((c & 1u) == 0) {
        ++c;
    }

    // Шаг 2: цепочка t0, t1 = floor(t0/2), ..., ts <= 17.
    std::vector<int> chain;
    for (int current = t0;;) {
        chain.push_back(current);
        if (current <= 17) {
            break;
        }
        current /= 2;
    }
    const int s = static_cast<int>(chain.size()) - 1;
    const int ts = chain[s];

    // Шаг 3: исходное простое ps длины ts.
    BigInt small = BigInt::add(
        BigInt::shl(BigInt(1), ts - 1),
        BigInt::mod(BigInt::mul(BigInt(7), seed), BigInt::shl(BigInt(1), ts - 1)));
    if (!small.is_odd()) {
        small = BigInt::add(small, BigInt(1));
    }
    while (!BigInt::is_prime_mr(small, 8) || !is_two_primitive_root(small)) {
        small = BigInt::add(small, BigInt(2));
    }

    std::vector<BigInt> primes(static_cast<size_t>(s) + 1);
    primes[s] = small;
    uint64_t y0 = x0;

    // Шаги 4-14: поднимаемся по цепочке от ps к p0.
    for (int m = s - 1; m >= 0; --m) {
        const int tm = chain[m];
        const BigInt& next = primes[m + 1];
        int r = tm / 16;
        if (r < 1) {
            r = 1;
        }

        bool found = false;
        for (int outer = 0; outer < 200 && !found; ++outer) {
            uint64_t yi = y0 & 0xFFFFu;
            BigInt Y(0);
            for (int i = 0; i < r; ++i) {
                yi = (19381ull * yi + c) & 0xFFFFu;
                Y = BigInt::add(Y, BigInt::shl(BigInt(yi), 16 * i));
            }
            const uint64_t y_next = to_u64(BigInt::mod(Y, BigInt(65536))) & 0xFFFFu;

            const BigInt two_pow = BigInt::shl(BigInt(1), tm - 1);
            const BigInt denominator =
                BigInt::mul(next, BigInt::shl(BigInt(1), 16 * r));
            BigInt N = BigInt::add(div_quotient(two_pow, next),
                                   div_quotient(BigInt::mul(two_pow, Y), denominator));
            if (N.is_odd()) {
                N = BigInt::add(N, BigInt(1));
            }

            for (int k = 0; k < 10000; ++k) {
                const BigInt Nk = BigInt::add(N, BigInt(2 * k));
                const BigInt candidate = BigInt::add(BigInt::mul(next, Nk), BigInt(1));
                if (candidate > BigInt::shl(BigInt(1), tm)) {
                    break;  // переход к шагу 6 с новым y0
                }
                const BigInt first = BigInt::mod_pow(BigInt(2), BigInt::mul(next, Nk),
                                                     candidate);
                if (first != BigInt(1)) {
                    continue;
                }
                const BigInt second = BigInt::mod_pow(BigInt(2), Nk, candidate);
                if (second == BigInt(1)) {
                    continue;
                }
                primes[m] = candidate;
                y0 = y_next;
                found = true;
                break;
            }

            y0 = y_next;  // новый x0 для повторного шага 6
        }

        if (!found) {
            throw std::runtime_error("ГОСТ: не удалось построить p_m для t = " +
                                     std::to_string(tm));
        }
    }

    GostParameters result;
    result.p = primes[0];
    result.q = primes[1];

    // Процедура C: a = h^((p-1)/q) mod p.
    const BigInt exponent = div_quotient(BigInt::sub(result.p, BigInt(1)), result.q);
    BigInt h = BigInt::add(
        BigInt(2),
        BigInt::mod(BigInt::mul(BigInt(11), seed), BigInt::sub(result.p, BigInt(3))));
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const BigInt candidate = BigInt::mod_pow(h, exponent, result.p);
        if (candidate > BigInt(1) && candidate < result.p &&
            BigInt::mod_pow(candidate, result.q, result.p) == BigInt(1)) {
            result.a = candidate;
            return result;
        }
        h = BigInt::add(h, BigInt(1));
    }

    throw std::runtime_error("ГОСТ: не удалось найти параметр a");
}


