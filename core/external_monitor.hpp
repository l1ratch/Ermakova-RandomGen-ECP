// external_monitor.hpp - температуры из внешнего монитора Core Temp.
#pragma once

#include <string>
#include <vector>

struct ThermalCore {
    std::string name;
    double celsius = 0.0;       // температура ядра
    double load_percent = 0.0;  // загрузка ядра
    double mhz = 0.0;           // частота
    double watts = 0.0;         // потребление (если отдаёт)
};

struct ThermalSnapshot {
    std::string cpu_name;
    std::string source;          // "Core Temp" или нативные датчики
    std::vector<ThermalCore> cores;

    double hottest() const;      // максимум по ядрам
    bool empty() const { return cores.empty(); }
};

// Читает температуры из Core Temp (shared memory). Если Core Temp не запущена,
// пробует запустить tools\CoreTemp\Core Temp.exe и подождать. Если так и не
// получилось - откатывается на нативные датчики ACPI/дисков (только температуры).
// Если температур нет вовсе - бросает ThermalSensorSafetyException.
class ExternalMonitor {
public:
    ThermalSnapshot read();

private:
    bool try_read_core_temp(ThermalSnapshot& snapshot);
    bool launch_core_temp();
    bool launched_ = false;
};
