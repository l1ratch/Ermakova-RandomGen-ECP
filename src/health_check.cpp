// health_check.cpp - проверки Fail-Safe для температур.
#include "health_check.hpp"

#include <string>

void check_temperature_range(const ThermalSnapshot& snapshot) {
    if (snapshot.empty()) {
        throw ThermalSensorSafetyException("датчики не вернули ни одной температуры");
    }

    bool all_bad = true;
    for (const ThermalCore& core : snapshot.cores) {
        if (core.celsius > 90.0) {
            throw ThermalSensorSafetyException(
                "перегрев: " + core.name + " = " + std::to_string(core.celsius) +
                " C (допустимо не более 90 C)");
        }
        if (core.celsius > 0.0 && core.celsius < 150.0) {
            all_bad = false;
        }
    }
    if (all_bad) {
        throw ThermalSensorSafetyException(
            "все датчики температуры вернули нули или мусор");
    }
}

bool RepetitionTest::update(const ThermalSnapshot& snapshot) {
    std::vector<double> current;
    current.reserve(snapshot.cores.size());
    for (const ThermalCore& core : snapshot.cores) {
        current.push_back(core.celsius);
    }

    if (!previous_.empty() && current == previous_) {
        ++repeats_;
        if (repeats_ >= 4) {  // 5 одинаковых опросов подряд
            return true;
        }
    } else {
        repeats_ = 0;
    }
    previous_ = current;
    return false;
}
