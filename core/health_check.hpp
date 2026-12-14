// health_check.hpp - Fail-Safe для теплового режима.
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "external_monitor.hpp"

// Нет температур, перегрев или бессмысленные значения.
class ThermalSensorSafetyException : public std::runtime_error {
public:
    explicit ThermalSensorSafetyException(const std::string& message)
        : std::runtime_error(message) {}
};

// Показания перестали меняться (Repetition Count Test).
class EntropyDepletionException : public std::runtime_error {
public:
    explicit EntropyDepletionException(const std::string& message)
        : std::runtime_error(message) {}
};

// Проверка одного снимка: температуры есть, они положительные и не выше 90 C.
void check_temperature_range(const ThermalSnapshot& snapshot);

// Защита от залипания: 5 полностью одинаковых снимков подряд.
class RepetitionTest {
public:
    bool update(const ThermalSnapshot& snapshot);

private:
    std::vector<double> previous_;
    int repeats_ = 0;
};
