// bigint.cpp - unsigned big integer arithmetic (base 2^32).
#include "bigint.hpp"

#include <stdexcept>

BigInt::BigInt(uint64_t value) {
    set_uint64(value);
}

void BigInt::set_uint64(uint64_t value) {
    limbs_.clear();
    if (value != 0) {
        limbs_.push_back(static_cast<uint32_t>(value));
        uint32_t high = static_cast<uint32_t>(value >> 32);
        if (high != 0) {
            limbs_.push_back(high);
        }
    }
}

void BigInt::trim() {
    while (!limbs_.empty() && limbs_.back() == 0) {
        limbs_.pop_back();
    }
}

void BigInt::set_bit(size_t index) {
    size_t limb = index / 32;
    while (limbs_.size() <= limb) {
        limbs_.push_back(0);
    }
    limbs_[limb] |= (1u << (index % 32));
}

bool BigInt::bit(size_t index) const {
    size_t limb = index / 32;
    if (limb >= limbs_.size()) {
        return false;
    }
    return (limbs_[limb] >> (index % 32)) & 1u;
}

size_t BigInt::bit_length() const {
    if (limbs_.empty()) {
        return 0;
    }
    size_t bits = limbs_.size() * 32;
    uint32_t top = limbs_.back();
    while ((top & 0x80000000u) == 0) {
        top <<= 1;
        bits--;
    }
    return bits;
}

int BigInt::compare(const BigInt& other) const {
    if (limbs_.size() != other.limbs_.size()) {
        return limbs_.size() < other.limbs_.size() ? -1 : 1;
    }
    for (size_t i = limbs_.size(); i-- > 0;) {
        if (limbs_[i] != other.limbs_[i]) {
            return limbs_[i] < other.limbs_[i] ? -1 : 1;
        }
    }
    return 0;
}

BigInt BigInt::add(const BigInt& a, const BigInt& b) {
    BigInt result;
    const size_t size = a.limbs_.size() > b.limbs_.size() ? a.limbs_.size() : b.limbs_.size();
    result.limbs_.resize(size);
    uint64_t carry = 0;
    for (size_t i = 0; i < size; ++i) {
        uint64_t sum = carry;
        if (i < a.limbs_.size()) {
            sum += a.limbs_[i];
        }
        if (i < b.limbs_.size()) {
            sum += b.limbs_[i];
        }
        result.limbs_[i] = static_cast<uint32_t>(sum);
        carry = sum >> 32;
    }
    if (carry != 0) {
        result.limbs_.push_back(static_cast<uint32_t>(carry));
    }
    return result;
}

BigInt BigInt::sub(const BigInt& a, const BigInt& b) {
    if (a.compare(b) < 0) {
        throw std::runtime_error("BigInt::sub: отрицательный результат");
    }
    BigInt result;
    result.limbs_.resize(a.limbs_.size());
    int64_t borrow = 0;
    for (size_t i = 0; i < a.limbs_.size(); ++i) {
        int64_t diff = static_cast<int64_t>(a.limbs_[i]) - borrow;
        if (i < b.limbs_.size()) {
            diff -= b.limbs_[i];
        }
        if (diff < 0) {
            diff += (int64_t(1) << 32);
            borrow = 1;
        } else {
            borrow = 0;
        }
        result.limbs_[i] = static_cast<uint32_t>(diff);
    }
    result.trim();
    return result;
}

BigInt BigInt::mul(const BigInt& a, const BigInt& b) {
    BigInt result;
    if (a.is_zero() || b.is_zero()) {
        return result;
    }
    result.limbs_.assign(a.limbs_.size() + b.limbs_.size(), 0);
    for (size_t i = 0; i < a.limbs_.size(); ++i) {
        uint64_t carry = 0;
        for (size_t j = 0; j < b.limbs_.size(); ++j) {
            uint64_t cur = static_cast<uint64_t>(a.limbs_[i]) * b.limbs_[j] + result.limbs_[i + j] + carry;
            result.limbs_[i + j] = static_cast<uint32_t>(cur);
            carry = cur >> 32;
        }
        size_t k = i + b.limbs_.size();
        while (carry != 0) {
            uint64_t cur = static_cast<uint64_t>(result.limbs_[k]) + carry;
            result.limbs_[k] = static_cast<uint32_t>(cur);
            carry = cur >> 32;
            ++k;
        }
    }
    result.trim();
    return result;
}

BigInt BigInt::shl(const BigInt& a, size_t bits) {
    if (a.is_zero() || bits == 0) {
        return a;
    }
    const size_t limb_shift = bits / 32;
    const size_t bit_shift = bits % 32;
    BigInt result;
    result.limbs_.assign(a.limbs_.size() + limb_shift + 1, 0);
    for (size_t i = 0; i < a.limbs_.size(); ++i) {
        uint64_t cur = static_cast<uint64_t>(a.limbs_[i]) << bit_shift;
        result.limbs_[i + limb_shift] |= static_cast<uint32_t>(cur);
        result.limbs_[i + limb_shift + 1] |= static_cast<uint32_t>(cur >> 32);
    }
    result.trim();
    return result;
}

void BigInt::div_mod(const BigInt& a, const BigInt& b, BigInt& quotient, BigInt& remainder) {
    if (b.is_zero()) {
        throw std::runtime_error("BigInt::div_mod: деление на ноль");
    }
    quotient = BigInt();
    remainder = BigInt();
    if (a.compare(b) < 0) {
        remainder = a;
        return;
    }
    // Двоичное деление "в столбик": сдвигаем остаток и вычитаем делитель.
    const size_t bits = a.bit_length();
    for (size_t i = bits; i-- > 0;) {
        remainder = shl(remainder, 1);
        if (a.bit(i)) {
            remainder = add(remainder, BigInt(1));
        }
        if (remainder.compare(b) >= 0) {
            remainder = sub(remainder, b);
            quotient.set_bit(i);
        }
    }
}

BigInt BigInt::mod(const BigInt& a, const BigInt& m) {
    BigInt q;
    BigInt r;
    div_mod(a, m, q, r);
    return r;
}

BigInt BigInt::mod_add(const BigInt& a, const BigInt& b, const BigInt& m) {
    BigInt sum = add(mod(a, m), mod(b, m));
    if (sum.compare(m) >= 0) {
        sum = sub(sum, m);
    }
    return sum;
}

BigInt BigInt::mod_sub(const BigInt& a, const BigInt& b, const BigInt& m) {
    BigInt x = mod(a, m);
    BigInt y = mod(b, m);
    if (x.compare(y) >= 0) {
        return sub(x, y);
    }
    return sub(add(x, m), y);
}

BigInt BigInt::mod_mul(const BigInt& a, const BigInt& b, const BigInt& m) {
    return mod(mul(mod(a, m), mod(b, m)), m);
}

// Возведение в степень по модулю: «квадраты и умножения» по битам показателя.
BigInt BigInt::mod_pow(const BigInt& base, const BigInt& exponent, const BigInt& modulus) {
    if (modulus.is_zero()) {
        throw std::runtime_error("BigInt::mod_pow: нулевой модуль");
    }
    BigInt result(1);
    BigInt b = mod(base, modulus);
    // Оба сомножителя уже меньше modulus, поэтому хватает одного деления.
    for (size_t i = exponent.bit_length(); i-- > 0;) {
        result = mod(mul(result, result), modulus);
        if (exponent.bit(i)) {
            result = mod(mul(result, b), modulus);
        }
    }
    return result;
}

BigInt BigInt::mod_inv(const BigInt& a, const BigInt& modulus) {
    // Расширенный алгоритм Евклида с коэффициентами по модулю modulus:
    // коэффициенты не уходят в отрицательные числа.
    BigInt r0 = modulus;
    BigInt r1 = mod(a, modulus);
    BigInt t0(0);
    BigInt t1(1);
    while (!r1.is_zero()) {
        BigInt q;
        BigInt r2;
        div_mod(r0, r1, q, r2);
        BigInt t2 = mod_sub(t0, mod_mul(q, t1, modulus), modulus);
        r0 = r1;
        r1 = r2;
        t0 = t1;
        t1 = t2;
    }
    if (r0.compare(BigInt(1)) != 0) {
        throw std::runtime_error("BigInt::mod_inv: элемент необратим");
    }
    return mod(t0, modulus);
}

BigInt BigInt::gcd(BigInt a, BigInt b) {
    while (!b.is_zero()) {
        const BigInt r = mod(a, b);
        a = b;
        b = r;
    }
    return a;
}

bool BigInt::is_prime_mr(const BigInt& n, int rounds) {
    if (n < BigInt(2)) {
        return false;
    }
    if (n == BigInt(2) || n == BigInt(3)) {
        return true;
    }
    if (!n.is_odd()) {
        return false;
    }

    // n - 1 = d * 2^s
    BigInt d = sub(n, BigInt(1));
    int s = 0;
    while (!d.is_odd()) {
        BigInt q, r;
        div_mod(d, BigInt(2), q, r);
        d = q;
        ++s;
    }

    static const uint64_t bases[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    const int count = rounds < 12 ? rounds : 12;

    for (int i = 0; i < count; ++i) {
        BigInt witness = mod_pow(BigInt(bases[i]), d, n);
        if (witness == BigInt(1) || witness == sub(n, BigInt(1))) {
            continue;
        }
        bool composite = true;
        for (int r = 1; r < s; ++r) {
            witness = mod_mul(witness, witness, n);
            if (witness == sub(n, BigInt(1))) {
                composite = false;
                break;
            }
            if (witness == BigInt(1)) {
                return false;
            }
        }
        if (composite) {
            return false;
        }
    }
    return true;
}

bool BigInt::is_carmichael(const BigInt& n) {
    if (n < BigInt(3) || is_prime_mr(n)) {
        return false;  // Кармайкл должен быть составным
    }
    // Проверяем маленькие основания, взаимно простые с n.
    for (uint64_t a = 2; a <= 50; ++a) {
        if (gcd(BigInt(a), n) != BigInt(1)) {
            continue;
        }
        if (mod_pow(BigInt(a), sub(n, BigInt(1)), n) != BigInt(1)) {
            return false;
        }
    }
    return true;
}

BigInt BigInt::from_hex(const std::string& hex) {
    BigInt result;
    for (char c : hex) {
        uint32_t digit;
        if (c >= '0' && c <= '9') digit = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
        else continue;  // пропускаем "0x", пробелы и разделители
        result = add(shl(result, 4), BigInt(digit));
    }
    return result;
}

std::string BigInt::to_hex() const {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (size_t i = limbs_.size(); i-- > 0;) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            const uint32_t digit = (limbs_[i] >> shift) & 0xFu;
            if (out.empty() && digit == 0) {
                continue;  // ведущие нули не печатаем
            }
            out.push_back(digits[digit]);
        }
    }
    return out.empty() ? "0" : out;
}

BigInt BigInt::from_bytes_le(const uint8_t* data, size_t size) {
    BigInt result;
    for (size_t i = size; i-- > 0;) {
        result = shl(result, 8);
        result = add(result, BigInt(data[i]));
    }
    return result;
}
