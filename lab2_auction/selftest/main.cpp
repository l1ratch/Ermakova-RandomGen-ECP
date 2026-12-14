// auction_selftest.cpp - проверка криптографии торгов без окон и сети.
#include <cstdio>
#include <string>

#include <windows.h>

#include "../shared/ffs_lab.hpp"
#include "../shared/gost_lab.hpp"
#include "../shared/rng_fast.hpp"
#include "../shared/rsa_lab.hpp"
#include "gost_34_10_94.hpp"

using namespace auction;

namespace {

int g_failures = 0;

void check(bool condition, const std::string& name) {
    std::printf("%s  %s\n", condition ? "[ OK ]" : "[FAIL]", name.c_str());
    if (!condition) {
        ++g_failures;
    }
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::printf("=== Самопроверка криптографии торгов ===\n");

    FastRng rng(0x123456789ABCDEFull);

    // 1. Процедура A.
    const BigInt prime = procedure_a_prime(128, rng.next64(), nullptr);
    check(prime.bit_length() == 128, "процедура A: простое 128 бит");
    check(BigInt::is_prime_mr(prime, 8), "процедура A: число простое");

    // 2. RSA.
    const RsaKeys keys = rsa_generate(128, rng, nullptr);
    check(keys.valid, "RSA: ключи выработаны");
    check(BigInt::mod(BigInt::mul(keys.e, keys.d), keys.phi) == BigInt(1),
          "RSA: e*d = 1 mod phi(n)");
    for (uint64_t bid : {1ull, 8ull, 640ull, 850ull, 999999ull}) {
        const BigInt f = rsa_encrypt(BigInt(bid), keys.e, keys.n);
        const BigInt back = rsa_decrypt(f, keys.d, keys.n);
        check(back == BigInt(bid), "RSA: ставка " + std::to_string(bid) + " восстановлена");
    }

    // 3. FFS, 16 раундов.
    FfsKeys ffs = ffs_make_keys(keys.n, rng);
    check(BigInt::mod(BigInt::mod_mul(ffs.v, BigInt::mod_mul(ffs.s, ffs.s, keys.n),
                                      keys.n),
                      keys.n) == BigInt(1),
          "FFS: v * s^2 = 1 mod n (v = s^-2)");

    // Числовой пример из учебника (табл. 3.1-3.2): n = 35, v = 16, s = 9, r = 8.
    const BigInt n35(35);
    const BigInt v16(16);
    const BigInt s9(9);
    const BigInt r8(8);
    const BigInt z35 = ffs_commit(r8, n35);
    check(z35 == BigInt(29), "FFS учебник: z = 8^2 mod 35 = 29");
    check(ffs_verify(z35, ffs_response(r8, s9, 0, n35), v16, 0, n35),
          "FFS учебник: бит 0, ответ r = 8");
    check(ffs_response(r8, s9, 1, n35) == BigInt(2),
          "FFS учебник: бит 1, y = 8*9 mod 35 = 2");
    check(ffs_verify(z35, ffs_response(r8, s9, 1, n35), v16, 1, n35),
          "FFS учебник: z = 2^2 * 16 mod 35 = 29");

    bool honest = true;
    for (int round = 0; round < 16; ++round) {
        const BigInt r = BigInt::add(rng.below(BigInt::sub(keys.n, BigInt(1))), BigInt(1));
        const BigInt x = ffs_commit(r, keys.n);
        const int bit = rng.next_bit();
        const BigInt y = ffs_response(r, ffs.s, bit, keys.n);
        if (!ffs_verify(x, y, ffs.v, bit, keys.n)) {
            honest = false;
        }
    }
    check(honest, "FFS: 16 раундов честного доказывающего");

    bool cheater_caught = false;
    for (int round = 0; round < 16 && !cheater_caught; ++round) {
        const BigInt r = BigInt::add(rng.below(BigInt::sub(keys.n, BigInt(1))), BigInt(1));
        const BigInt x = ffs_commit(r, keys.n);
        const int bit = 1;
        const BigInt y = BigInt::add(r, BigInt(1));  // без секрета s
        if (!ffs_verify(x, y, ffs.v, bit, keys.n)) {
            cheater_caught = true;
        }
    }
    check(cheater_caught, "FFS: нарушитель без s пойман");

    // 4. ГОСТ-подпись заявки.
    const BigInt x = BigInt::add(rng.below(BigInt::sub(gost3410_94::group_q(), BigInt(1))),
                                 BigInt(1));
    const BigInt y = BigInt::mod_pow(gost3410_94::group_a(), x, gost3410_94::group_p());
    const std::string text = bid_sign_text("P1", BigInt(777));
    const GostSignatureHex signature = gost_sign_text(text, x, rng);
    check(gost_verify_text(text, y, signature.r, signature.s), "ГОСТ: подпись верна");
    check(!gost_verify_text(bid_sign_text("P2", BigInt(777)), y, signature.r, signature.s),
          "ГОСТ: подпись не подходит другой заявке");
    check(!gost_verify_text(bid_sign_text("P1", BigInt(778)), y, signature.r, signature.s),
          "ГОСТ: изменение заявки ломает подпись");

    std::printf("=== Итог: %s (%d ошибок) ===\n",
                g_failures == 0 ? "ВСЁ ПРОШЛО" : "ЕСТЬ ОШИБКИ", g_failures);
    return g_failures == 0 ? 0 : 1;
}
