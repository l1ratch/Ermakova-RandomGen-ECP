// rsa_lab.hpp - RSA для закрытых заявок: ключи, шифрование, расшифровка.
// Простые p и q вырабатываются двумя запусками процедуры A (ГОСТ Р 34.10-94,
// упрощённая реализация: seeded LCG -> кандидат -> тест Миллера-Рабина).
#pragma once

#include <functional>
#include <string>

#include "bigint.hpp"
#include "rng_fast.hpp"

namespace auction {

using LogFn = std::function<void(const std::string&)>;

struct RsaKeys {
    BigInt p;
    BigInt q;
    BigInt n;    // модуль
    BigInt phi;  // функция Эйлера
    BigInt e;    // открытая экспонента
    BigInt d;    // закрытая экспонента
    bool valid = false;
};

// Процедура A: простое число заданной длины из seed (один запуск).
BigInt procedure_a_prime(int bits, uint64_t seed, const LogFn& log);

// Пара ключей: два запуска процедуры A, затем e и d = e^-1 mod phi(n).
RsaKeys rsa_generate(int bits, FastRng& rng, const LogFn& log);

BigInt rsa_encrypt(const BigInt& value, const BigInt& e, const BigInt& n);
BigInt rsa_decrypt(const BigInt& cipher, const BigInt& d, const BigInt& n);

}  // namespace auction
