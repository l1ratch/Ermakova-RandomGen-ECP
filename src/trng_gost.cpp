// trng_gost.cpp - энтропия только из температур: нагрев -> остывание -> пул.
#include "trng_gost.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>

#include "external_monitor.hpp"
#include "health_check.hpp"

namespace {

// Температура в десятых долях градуса, как 16-битное число (младшие биты -
// шум АЦП и тепловой шум).
void append_tenths(std::vector<uint8_t>& out, int32_t tenths) {
    const uint16_t value = static_cast<uint16_t>(tenths);
    out.push_back(static_cast<uint8_t>(value));
    out.push_back(static_cast<uint8_t>(value >> 8));
}

std::string format_one_decimal(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.1f", value);
    return buffer;
}

}  // namespace

std::vector<std::string> ThermalTRNG::source_names() {
    ExternalMonitor monitor;
    const ThermalSnapshot snapshot = monitor.read();

    std::vector<std::string> names;
    names.push_back("Источник: " + snapshot.source + " (" + snapshot.cpu_name + ")");
    for (const ThermalCore& core : snapshot.cores) {
        names.push_back(core.name + ": " + format_one_decimal(core.celsius) + " C" +
                        " (нагрузка " + format_one_decimal(core.load_percent) + "%)");
    }
    return names;
}

BigInt ThermalTRNG::generate_uniform(const BigInt& q) {
    // 1. Физический процесс: нагрев и остывание, траектория температур.
    trajectory_ = run_thermal_cycle(target_delta_, max_temp_, progress_);

    // 2. Температуры и их изменения -> байты (младшие биты значений).
    std::vector<uint8_t> raw;
    raw.reserve(trajectory_.samples.size() * 64);

    std::vector<double> previous;
    for (const ThermalSample& sample : trajectory_.samples) {
        for (size_t i = 0; i < sample.celsius.size(); ++i) {
            const int32_t tenths = static_cast<int32_t>(std::llround(sample.celsius[i] * 10.0));
            append_tenths(raw, tenths);
            if (i < previous.size()) {
                const int32_t delta =
                    static_cast<int32_t>(std::llround((sample.celsius[i] - previous[i]) * 10.0));
                append_tenths(raw, delta);
            }
        }
        previous = sample.celsius;
    }

    // 3. Дебиасинг фон Неймана и подмешивание в 512-битный пул.
    const std::vector<uint8_t> extracted = von_neumann(raw);
    if (extracted.empty()) {
        throw EntropyDepletionException(
            "из траектории температур не извлечено ни одного бита");
    }
    if (progress_) {
        progress_("энтропия: " + std::to_string(raw.size()) + " байт температур -> " +
                  std::to_string(extracted.size()) + " байт после фон Неймана");
    }

    sponge_.absorb(extracted.data(), extracted.size());
    sponge_.flush();

    // 4. Равномерное число из пула.
    return sponge_.squeeze_uniform(q);
}
