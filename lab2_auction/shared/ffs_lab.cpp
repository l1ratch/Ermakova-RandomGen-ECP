#include "ffs_lab.hpp"

#include <stdexcept>

namespace auction {
namespace {

BigInt random_unit(const BigInt& n, FastRng& rng) {
    // s в [2, n-2], взаимно прост с n.
    const BigInt limit = BigInt::sub(n, BigInt(3));
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const BigInt candidate = BigInt::add(rng.below(limit), BigInt(2));
        if (BigInt::gcd(candidate, n) == BigInt(1)) {
            return candidate;
        }
    }
    throw std::runtime_error("FFS: не удалось выбрать секрет s");
}

}  // namespace

FfsKeys ffs_make_keys(const BigInt& n, FastRng& rng) {
    if (n <= BigInt(4)) {
        throw std::runtime_error("FFS: модуль слишком мал");
    }
    FfsKeys keys;
    keys.n = n;
    keys.s = random_unit(n, rng);
    // Открытый ключ: v = (s^2)^-1 mod n, как в таблице 3.1 учебника.
    const BigInt square = BigInt::mod_mul(keys.s, keys.s, n);
    keys.v = BigInt::mod_inv(square, n);
    return keys;
}

BigInt ffs_commit(const BigInt& r, const BigInt& n) {
    return BigInt::mod_mul(r, r, n);
}

BigInt ffs_response(const BigInt& r, const BigInt& s, int bit, const BigInt& n) {
    if (bit == 0) {
        return BigInt::mod(r, n);
    }
    return BigInt::mod_mul(r, s, n);
}

bool ffs_verify(const BigInt& z, const BigInt& y, const BigInt& v, int bit,
                const BigInt& n) {
    BigInt value = BigInt::mod_mul(y, y, n);
    if (bit == 1) {
        value = BigInt::mod_mul(value, v, n);  // z = y^2 * v mod n
    }
    return value == BigInt::mod(z, n);
}

}  // namespace auction
