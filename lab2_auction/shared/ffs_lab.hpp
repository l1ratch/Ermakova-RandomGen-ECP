// ffs_lab.hpp - упрощённая схема Фейге-Фиата-Шамира (взаимная аутентификация).
// По учебнику Ермаковой/Лебедева: v = (s^2)^-1 mod n - открытый ключ,
// s - секретный, проверка z = y^2 * v mod n при бите b = 1.
#pragma once

#include "bigint.hpp"
#include "rng_fast.hpp"

namespace auction {

struct FfsKeys {
    BigInt s;  // секрет
    BigInt v;  // v = (s^2)^-1 mod n (публикуется)
    BigInt n;  // общий модуль
};

FfsKeys ffs_make_keys(const BigInt& n, FastRng& rng);

// Первый шаг: r случайно, z = r^2 mod n.
BigInt ffs_commit(const BigInt& r, const BigInt& n);

// Ответ на бит b: при b = 0 отдаём r, при b = 1 отдаём y = r * s mod n.
BigInt ffs_response(const BigInt& r, const BigInt& s, int bit, const BigInt& n);

// Проверка по таблице 3.2: b = 0 -> z == r^2; b = 1 -> z == y^2 * v (mod n).
bool ffs_verify(const BigInt& z, const BigInt& y, const BigInt& v, int bit,
                const BigInt& n);

}  // namespace auction
