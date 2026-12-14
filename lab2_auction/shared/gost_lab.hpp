// gost_lab.hpp - обёртки ГОСТ 34.11-94 и 34.10-94 для протокола торгов.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "bigint.hpp"
#include "rng_fast.hpp"

namespace auction {

struct GostSignatureHex {
    std::string r;
    std::string s;
    std::string k;  // только для журнала
};

std::string gost_hash_hex(const std::string& text);

// Подпись текста закрытым ключом x; k берётся из быстрого генератора,
// инициализированного тепловым TRNG.
GostSignatureHex gost_sign_text(const std::string& text, const BigInt& x,
                                FastRng& rng);

bool gost_verify_text(const std::string& text, const BigInt& y,
                      const std::string& r_hex, const std::string& s_hex);

// Подписываемые тексты (одинаково у участника и организатора).
std::string bid_sign_text(const std::string& participant_id, const BigInt& cipher);
std::string results_sign_text(const std::string& winner,
                              const std::vector<std::pair<std::string, BigInt>>& rows);

}  // namespace auction
