// bigint.hpp - unsigned big integers (base 2^32), written from scratch for the project.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class BigInt {
public:
    BigInt(uint64_t value = 0);

    static BigInt from_hex(const std::string& hex);
    static BigInt from_bytes_le(const uint8_t* data, size_t size);

    std::string to_hex() const;

    bool is_zero() const { return limbs_.empty(); }
    bool is_odd() const { return !limbs_.empty() && (limbs_[0] & 1u) != 0; }
    size_t bit_length() const;
    bool bit(size_t index) const;

    int compare(const BigInt& other) const;

    bool operator==(const BigInt& other) const { return compare(other) == 0; }
    bool operator!=(const BigInt& other) const { return compare(other) != 0; }
    bool operator<(const BigInt& other) const { return compare(other) < 0; }
    bool operator<=(const BigInt& other) const { return compare(other) <= 0; }
    bool operator>(const BigInt& other) const { return compare(other) > 0; }
    bool operator>=(const BigInt& other) const { return compare(other) >= 0; }

    // a + b
    static BigInt add(const BigInt& a, const BigInt& b);
    // a - b, требует a >= b
    static BigInt sub(const BigInt& a, const BigInt& b);
    static BigInt mul(const BigInt& a, const BigInt& b);
    // a = q * b + r, 0 <= r < b
    static void div_mod(const BigInt& a, const BigInt& b, BigInt& quotient, BigInt& remainder);
    static BigInt mod(const BigInt& a, const BigInt& m);

    static BigInt shl(const BigInt& a, size_t bits);

    // Модулярная арифметика
    static BigInt mod_add(const BigInt& a, const BigInt& b, const BigInt& m);
    static BigInt mod_sub(const BigInt& a, const BigInt& b, const BigInt& m);
    static BigInt mod_mul(const BigInt& a, const BigInt& b, const BigInt& m);
    static BigInt mod_pow(const BigInt& base, const BigInt& exponent, const BigInt& modulus);
    // Обратный элемент через расширенный алгоритм Евклида. Бросает исключение, если его нет.
    static BigInt mod_inv(const BigInt& a, const BigInt& modulus);

    // Проверки чисел для отчёта и тестов.
    static BigInt gcd(BigInt a, BigInt b);
    static bool is_prime_mr(const BigInt& n, int rounds = 8);
    static bool is_carmichael(const BigInt& n);

private:
    // Младшие разряды первыми, без старших нулей. Пустой вектор - это ноль.
    std::vector<uint32_t> limbs_;

    void trim();
    void set_bit(size_t index);
    void set_uint64(uint64_t value);
};
