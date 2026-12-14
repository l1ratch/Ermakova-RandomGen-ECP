// gost_34_10_94.hpp - ЭЦП по ГОСТ Р 34.10-94.
#pragma once

#include <string>

#include "bigint.hpp"

class ThermalTRNG;

namespace gost3410_94 {

struct KeyPair {
    BigInt x;  // закрытый ключ
    BigInt y;  // открытый ключ
};

struct Signature {
    BigInt r;
    BigInt s;
    BigInt k;  // разовый параметр, только для вывода/самопроверки
};

// Параметры группы из приложения к ГОСТ Р 34.10-94 (тестовые).
const BigInt& group_p();
const BigInt& group_q();
const BigInt& group_a();

// Замена группы на сгенерированную по ГОСТ (Процедура A).
void set_group_parameters(const BigInt& p, const BigInt& q, const BigInt& a);

// H(M) как 256-битное число.
BigInt message_hash(const std::string& message);

// Ключевая пара: x из (0, q), y = a^x mod p.
KeyPair generate_keypair(ThermalTRNG& rng);

// Подпись сообщения. k берётся из TRNG; при r = 0 или s = 0 — повтор.
Signature sign(const std::string& message, const BigInt& x, ThermalTRNG& rng);

// Проверка подписи.
bool verify(const std::string& message, const BigInt& y, const Signature& signature);

// Те же формулы без обращения к датчикам — нужны для самопроверки.
Signature sign_hash(const BigInt& h, const BigInt& x, const BigInt& k);
bool verify_hash(const BigInt& h, const BigInt& y, const BigInt& r, const BigInt& s);

}  // namespace gost3410_94
