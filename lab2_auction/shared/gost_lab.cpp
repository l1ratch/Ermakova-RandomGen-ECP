#include "gost_lab.hpp"

#include <cstdio>
#include <stdexcept>

#include "gost_34_10_94.hpp"
#include "gost_hash.hpp"

namespace auction {

std::string gost_hash_hex(const std::string& text) {
    uint8_t digest[gost94::HASH_SIZE];
    gost94::hash(text, digest);
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    out.reserve(gost94::HASH_SIZE * 2);
    for (size_t i = 0; i < gost94::HASH_SIZE; ++i) {
        out.push_back(digits[digest[i] >> 4]);
        out.push_back(digits[digest[i] & 0xFu]);
    }
    return out;
}

GostSignatureHex gost_sign_text(const std::string& text, const BigInt& x,
                                FastRng& rng) {
    const BigInt h = gost3410_94::message_hash(text);
    const BigInt& q = gost3410_94::group_q();
    const BigInt q_minus_one = BigInt::sub(q, BigInt(1));

    for (int attempt = 0; attempt < 64; ++attempt) {
        const BigInt k = BigInt::add(rng.below(q_minus_one), BigInt(1));
        const gost3410_94::Signature signature =
            gost3410_94::sign_hash(h, x, k);
        if (signature.r.is_zero() || signature.s.is_zero()) {
            continue;
        }
        GostSignatureHex result;
        result.r = signature.r.to_hex();
        result.s = signature.s.to_hex();
        result.k = k.to_hex();
        return result;
    }
    throw std::runtime_error("ГОСТ: не удалось подписать (r или s = 0)");
}

bool gost_verify_text(const std::string& text, const BigInt& y,
                      const std::string& r_hex, const std::string& s_hex) {
    if (r_hex.empty() || s_hex.empty()) {
        return false;
    }
    const BigInt h = gost3410_94::message_hash(text);
    return gost3410_94::verify_hash(h, y, BigInt::from_hex(r_hex),
                                    BigInt::from_hex(s_hex));
}

std::string bid_sign_text(const std::string& participant_id, const BigInt& cipher) {
    return "bid|" + participant_id + "|" + cipher.to_hex();
}

std::string results_sign_text(const std::string& winner,
                              const std::vector<std::pair<std::string, BigInt>>& rows) {
    std::string text = "results|" + winner + "|";
    for (const auto& row : rows) {
        text += row.first + ":" + row.second.to_hex() + ";";
    }
    return text;
}

}  // namespace auction
