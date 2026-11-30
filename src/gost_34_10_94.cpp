// gost_34_10_94.cpp - выработка ключей, подпись и проверка по ГОСТ Р 34.10-94.
#include "gost_34_10_94.hpp"

#include <stdexcept>

#include "gost_hash.hpp"
#include "trng_gost.hpp"

namespace gost3410_94 {
namespace {

BigInt reduce_hash(const BigInt& h, const BigInt& q) {
    BigInt e = BigInt::mod(h, q);
    if (e.is_zero()) {
        e = BigInt(1);
    }
    return e;
}

}  // namespace

namespace {

// По умолчанию - параметры из приложения к ГОСТ. Могут быть заменены
// сгенерированными по Процедуре A (кнопка в окне «Отправитель»).
BigInt g_p = BigInt::from_hex(
    "EE8172AE8996608FB69359B89EB82A69854510E2977A4D63BC97322CE5DC3386"
    "EA0A12B343E9190F23177539845839786BB0C345D165976EF2195EC9B1C379E3");
BigInt g_q = BigInt::from_hex(
    "98915E7EC8265EDFCDA31E88F24809DDB064BDC7285DD50D7289F0AC6F49DD2D");
BigInt g_a = BigInt::from_hex(
    "9E96031500C8774A869582D4AFDE2127AFAD2538B4B6270A6F7C8837B50D50F2"
    "06755984A49E509304D648BE2AB5AAB18EBE2CD46AC3D8495B142AA6CE23E21C");

}  // namespace

const BigInt& group_p() { return g_p; }
const BigInt& group_q() { return g_q; }
const BigInt& group_a() { return g_a; }

void set_group_parameters(const BigInt& p, const BigInt& q, const BigInt& a) {
    g_p = p;
    g_q = q;
    g_a = a;
}

BigInt message_hash(const std::string& message) {
    uint8_t digest[gost94::HASH_SIZE];
    gost94::hash(message, digest);
    // ГОСТ 34.11-94 выдаёт слова младшими вперёд, поэтому собираем число
    // как little-endian, чтобы получить значение H(M) в обычной записи.
    return BigInt::from_bytes_le(digest, gost94::HASH_SIZE);
}

KeyPair generate_keypair(ThermalTRNG& rng) {
    KeyPair pair;
    pair.x = rng.generate_uniform(group_q());
    pair.y = BigInt::mod_pow(group_a(), pair.x, group_p());
    return pair;
}

Signature sign(const std::string& message, const BigInt& x, ThermalTRNG& rng) {
    const BigInt& p = group_p();
    const BigInt& q = group_q();
    const BigInt& a = group_a();
    const BigInt e = reduce_hash(message_hash(message), q);

    for (;;) {
        BigInt k = rng.generate_uniform(q);  // разовый параметр из физического шума
        // r = (a^k mod p) mod q
        BigInt r = BigInt::mod(BigInt::mod_pow(a, k, p), q);
        if (r.is_zero()) {
            continue;  // r = 0 — берём новый k
        }
        // s = (x*r + k*h~) mod q
        BigInt s = BigInt::mod(
            BigInt::mod_add(BigInt::mod_mul(x, r, q), BigInt::mod_mul(k, e, q), q), q);
        if (s.is_zero()) {
            continue;  // s = 0 — берём новый k
        }
        Signature signature;
        signature.r = r;
        signature.s = s;
        signature.k = k;
        return signature;
    }
}

bool verify(const std::string& message, const BigInt& y, const Signature& signature) {
    return verify_hash(message_hash(message), y, signature.r, signature.s);
}

Signature sign_hash(const BigInt& h, const BigInt& x, const BigInt& k) {
    const BigInt& p = group_p();
    const BigInt& q = group_q();
    const BigInt& a = group_a();
    const BigInt e = reduce_hash(h, q);

    if (k.is_zero() || k >= q) {
        throw std::runtime_error("gost3410_94::sign_hash: k вне диапазона (0, q)");
    }

    Signature signature;
    signature.r = BigInt::mod(BigInt::mod_pow(a, k, p), q);
    signature.s = BigInt::mod(
        BigInt::mod_add(BigInt::mod_mul(x, signature.r, q), BigInt::mod_mul(k, e, q), q), q);
    signature.k = k;
    return signature;
}

bool verify_hash(const BigInt& h, const BigInt& y, const BigInt& r, const BigInt& s) {
    const BigInt& p = group_p();
    const BigInt& q = group_q();
    const BigInt& a = group_a();

    if (r.is_zero() || s.is_zero() || r >= q || s >= q) {
        return false;
    }

    const BigInt e = reduce_hash(h, q);
    const BigInt v = BigInt::mod_inv(e, q);   // v = h~^(-1) mod q (Евклид)
    const BigInt z1 = BigInt::mod_mul(s, v, q);              // z1 = s*v
    const BigInt z2 = BigInt::mod_mul(BigInt::sub(q, r), v, q);  // z2 = (q-r)*v

    // u = ((a^z1 * y^z2) mod p) mod q, подпись верна, если u == r
    BigInt u = BigInt::mod_mul(BigInt::mod_pow(a, z1, p), BigInt::mod_pow(y, z2, p), p);
    u = BigInt::mod(u, q);
    return u == r;
}

}  // namespace gost3410_94
