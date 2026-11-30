// sensors_winapi.hpp - штатные источники температур Windows (без драйверов).
#pragma once

#include <string>
#include <vector>

struct NativeTemperature {
    std::string name;
    double celsius = 0.0;
};

// Зоны ACPI через PDH, WMI MSAcpi_ThermalZoneTemperature и SMART-температуры
// дисков. Пустой список означает, что датчиков нет (на десктопах бывает часто).
std::vector<NativeTemperature> read_native_temperatures();
