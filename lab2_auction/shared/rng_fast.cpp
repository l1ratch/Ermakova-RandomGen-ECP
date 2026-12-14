#include "rng_fast.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <random>
#include <stdexcept>

#include "trng_gost.hpp"

namespace auction {
namespace {

// Есть ли уже запущенная Core Temp с общей памятью. Без неё тепловой цикл
// всё равно не получит температур, а попытка автозапуска показывает UAC.
bool core_temp_running() {
    const wchar_t* names[] = {L"Global\\CoreTempMappingObjectEx",
                              L"CoreTempMappingObjectEx"};
    for (const wchar_t* name : names) {
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
        if (mapping) {
            CloseHandle(mapping);
            return true;
        }
    }
    return false;
}

}  // namespace

FastRng::FastRng(uint64_t seed) : state_(seed ? seed : 0x9E3779B97F4A7C15ull) {}

uint64_t FastRng::next64() {
    // xorshift64* - быстрый и достаточный для учебной демонстрации.
    state_ ^= state_ >> 12;
    state_ ^= state_ << 25;
    state_ ^= state_ >> 27;
    return state_ * 2685821657736338717ull;
}

uint32_t FastRng::next32() {
    return static_cast<uint32_t>(next64() >> 32);
}

BigInt FastRng::below(const BigInt& q) {
    if (q <= BigInt(1)) {
        return BigInt(0);
    }
    const size_t bytes = (q.bit_length() + 7) / 8;
    std::string hex;
    hex.reserve(bytes * 2);
    static const char* digits = "0123456789ABCDEF";
    for (size_t i = 0; i < bytes; ++i) {
        const uint32_t byte = next32() & 0xFFu;
        hex.push_back(digits[byte >> 4]);
        hex.push_back(digits[byte & 0xFu]);
    }
    return BigInt::mod(BigInt::from_hex(hex), q);
}

uint64_t thermal_seed(const std::function<void(const std::string&)>& log,
                      bool& used_thermal) {
    used_thermal = false;
    if (!core_temp_running()) {
        if (log) {
            log("Core Temp не запущена: для теплового TRNG запустите "
                "tools\\CoreTemp\\Core Temp.exe, взят программный seed");
        }
    } else {
        try {
            ThermalTRNG trng;
            const BigInt seed = trng.generate_uniform(BigInt::shl(BigInt(1), 64));
            const std::string hex = seed.to_hex();
            used_thermal = true;
            if (log) {
                log("тепловой TRNG: seed = 0x" + hex);
            }
            return std::strtoull(hex.c_str(), nullptr, 16);
        } catch (const std::exception& error) {
            if (log) {
                log(std::string("тепловой TRNG недоступен (") + error.what() +
                    "), взят программный seed");
            }
        } catch (...) {
            if (log) {
                log("тепловой TRNG недоступен, взят программный seed");
            }
        }
    }

    std::random_device device;
    const uint64_t high = (static_cast<uint64_t>(device()) << 32) ^ device();
    const uint64_t low = static_cast<uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    return high ^ (low * 0x9E3779B97F4A7C15ull);
}

}  // namespace auction
