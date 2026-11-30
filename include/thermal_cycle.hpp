// thermal_cycle.hpp - нагрев и остывание CPU как источник энтропии.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "external_monitor.hpp"

struct ThermalSample {
    std::vector<double> celsius;  // температуры по ядрам
    double load_percent = 0.0;
    double mhz = 0.0;
    double watts = 0.0;
    bool heating = true;          // true - фаза нагрева, false - остывание
};

struct ThermalTrajectory {
    std::string cpu_name;
    std::string source;
    std::vector<ThermalSample> samples;
    double baseline = 0.0;  // самый горячий датчик до нагрузки
    double peak = 0.0;      // максимум за цикл
    int heat_polls = 0;
    int cool_polls = 0;
};

// Греет все ядра, пока самый горячий датчик не поднимется на target_delta
// (или не достигнет max_temp), затем снимает кривую остывания.
// progress вызывается на каждом опросе - для журнала в GUI/консоли.
ThermalTrajectory run_thermal_cycle(
    double target_delta = 5.0,
    double max_temp = 85.0,
    const std::function<void(const std::string&)>& progress = {});
