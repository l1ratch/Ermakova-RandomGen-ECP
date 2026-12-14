#include "rsa_lab.hpp"

#include <stdexcept>

namespace auction {
namespace {

BigInt candidate_from_seed(int bits, uint64_t seed) {
    FastRng rng(seed);
    BigInt value(0);
    const int words = (bits + 15) / 16;
    for (int i = 0; i < words; ++i) {
        const uint16_t chunk = static_cast<uint16_t>(rng.next64() & 0xFFFFu);
        value = BigInt::add(value, BigInt::shl(BigInt(chunk), 16 * i));
    }
    // Старший бит задаёт длину, младший делает число нечётным.
    value = BigInt::add(value, BigInt::shl(BigInt(1), static_cast<size_t>(bits - 1)));
    if (!value.is_odd()) {
        value = BigInt::add(value, BigInt(1));
    }
    return value;
}

}  // namespace

BigInt procedure_a_prime(int bits, uint64_t seed, const LogFn& log) {
    if (bits < 32) {
        throw std::runtime_error("процедура A: длина простого меньше 32 бит");
    }
    BigInt candidate = candidate_from_seed(bits, seed);

    const int limit = 400000;
    for (int attempt = 0; attempt < limit; ++attempt) {
        if (BigInt::is_prime_mr(candidate, 8)) {
            if (log) {
                log("процедура A: простое " + std::to_string(candidate.bit_length()) +
                    " бит найдено после " + std::to_string(attempt) + " проверок");
            }
            return candidate;
        }
        candidate = BigInt::add(candidate, BigInt(2));
    }
    throw std::runtime_error("процедура A: простое число не найдено");
}

RsaKeys rsa_generate(int bits, FastRng& rng, const LogFn& log) {
    RsaKeys keys;
    if (log) {
        log("RSA: два запуска процедуры A по " + std::to_string(bits) + " бит");
    }

    keys.p = procedure_a_prime(bits, rng.next64(), log);
    if (log) {
        log("p = " + keys.p.to_hex());
    }

    int attempts = 0;
    do {
        keys.q = procedure_a_prime(bits, rng.next64(), log);
        ++attempts;
    } while (keys.q == keys.p && attempts < 8);
    if (keys.q == keys.p) {
        throw std::runtime_error("RSA: q совпало с p");
    }
    if (log) {
        log("q = " + keys.q.to_hex());
    }

    keys.n = BigInt::mul(keys.p, keys.q);
    keys.phi = BigInt::mul(BigInt::sub(keys.p, BigInt(1)),
                           BigInt::sub(keys.q, BigInt(1)));
    if (log) {
        log("n = p*q (" + std::to_string(keys.n.bit_length()) + " бит) = " +
            keys.n.to_hex());
        log("phi(n) = (p-1)(q-1) = " + keys.phi.to_hex());
    }

    BigInt e(65537);
    while (BigInt::gcd(e, keys.phi) != BigInt(1)) {
        e = BigInt::add(e, BigInt(2));
    }
    keys.e = e;
    keys.d = BigInt::mod_inv(e, keys.phi);
    keys.valid = true;

    if (log) {
        log("e = " + e.to_hex() + ", d = e^-1 mod phi(n) = " + keys.d.to_hex());
        log("проверка: e*d mod phi(n) = " +
            BigInt::mod(BigInt::mul(e, keys.d), keys.phi).to_hex() + " (должно быть 1)");
    }
    return keys;
}

BigInt rsa_encrypt(const BigInt& value, const BigInt& e, const BigInt& n) {
    if (value >= n) {
        throw std::runtime_error("RSA: ставка больше модуля n");
    }
    return BigInt::mod_pow(value, e, n);
}

BigInt rsa_decrypt(const BigInt& cipher, const BigInt& d, const BigInt& n) {
    return BigInt::mod_pow(cipher, d, n);
}

}  // namespace auction
