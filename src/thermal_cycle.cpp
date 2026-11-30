// thermal_cycle.cpp - нагрузка CPU с обратной связью по температуре.
//
// Нагрев: N потоков крутят тяжёлый вычислительный цикл (double + целочисленные
// операции + запись в память), пока самый горячий датчик не поднимется на
// заданную дельту. Никаких таймеров в энтропии: температура сама управляет
// циклом. Остывание - снятие нагрузки и опрос до возврата к базовой линии.
#include "thermal_cycle.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "health_check.hpp"

namespace {

// «Сборка/рендер»: плавающая точка + целочисленное перемешивание + запись в
// локальный буфер (нагрузка на FPU, ALU и кэш).
void burn_cpu(std::atomic<bool>& stop) {
    std::vector<double> buffer(4096, 1.0);
    double x = 1.0000001192092896;
    uint64_t y = 0x9E3779B97F4A7C15ull;
    size_t index = 0;

    while (!stop.load(std::memory_order_relaxed)) {
        for (int i = 0; i < 2000000; ++i) {
            x = x * 1.0000003576278687 + 0.9999999403953552;
            y ^= y << 13;
            y ^= y >> 7;
            y ^= y << 17;
            if (x > 1.0e6) {
                x = 1.0000001192092896;
            }
        }
        buffer[index & 4095] = x + static_cast<double>(y & 0xFFFF);
        index += 17;
    }
}

std::string format_temperature(double value) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.1f", value);
    return text;
}

double average(const ThermalSnapshot& snapshot, double ThermalCore::*field) {
    double sum = 0.0;
    for (const ThermalCore& core : snapshot.cores) {
        sum += core.*field;
    }
    return snapshot.cores.empty() ? 0.0 : sum / snapshot.cores.size();
}

// Одинаковые показания бывают, если Core Temp обновляется реже, чем мы
// опрашиваем. Такие повторы не считаем «залипанием», но и не копим в траекторию.
bool same_temperatures(const ThermalSnapshot& a, const ThermalSnapshot& b) {
    if (a.cores.size() != b.cores.size()) {
        return false;
    }
    for (size_t i = 0; i < a.cores.size(); ++i) {
        if (a.cores[i].celsius != b.cores[i].celsius) {
            return false;
        }
    }
    return true;
}

ThermalSample make_sample(const ThermalSnapshot& snapshot, bool heating) {
    ThermalSample sample;
    sample.heating = heating;
    for (const ThermalCore& core : snapshot.cores) {
        sample.celsius.push_back(core.celsius);
    }
    sample.load_percent = average(snapshot, &ThermalCore::load_percent);
    sample.mhz = average(snapshot, &ThermalCore::mhz);
    sample.watts = average(snapshot, &ThermalCore::watts);
    return sample;
}

}  // namespace

ThermalTrajectory run_thermal_cycle(
    double target_delta, double max_temp,
    const std::function<void(const std::string&)>& progress) {
    ExternalMonitor monitor;
    RepetitionTest repetition;

    const ThermalSnapshot initial = monitor.read();
    check_temperature_range(initial);

    ThermalTrajectory trajectory;
    trajectory.cpu_name = initial.cpu_name;
    trajectory.source = initial.source;
    trajectory.baseline = initial.hottest();
    trajectory.peak = trajectory.baseline;
    trajectory.samples.push_back(make_sample(initial, true));

    if (progress) {
        progress("базовая температура: " + format_temperature(trajectory.baseline) + " C (" +
                 trajectory.source + ")");
    }

    // Нагрузка на все логические ядра.
    std::atomic<bool> stop{false};
    unsigned int threads = std::thread::hardware_concurrency();
    if (threads == 0) {
        threads = 2;
    }
    if (threads > 32) {
        threads = 32;
    }
    std::vector<std::thread> workers;
    workers.reserve(threads);
    for (unsigned int i = 0; i < threads; ++i) {
        workers.emplace_back(burn_cpu, std::ref(stop));
    }

    // ---- фаза нагрева
    const int max_heat_polls = 180;  // ~3 минуты при опросе раз в секунду
    ThermalSnapshot previous = initial;

    while (trajectory.heat_polls < max_heat_polls) {
        Sleep(1000);  // даём Core Temp обновить показания
        const ThermalSnapshot snapshot = monitor.read();
        check_temperature_range(snapshot);

        if (repetition.update(snapshot)) {
            stop = true;
            for (std::thread& worker : workers) {
                worker.join();
            }
            throw EntropyDepletionException(
                "температуры не меняются при нагрузке (5 одинаковых опросов подряд)");
        }

        if (same_temperatures(snapshot, previous)) {
            continue;  // Core Temp ещё не обновилась - повтор не копим
        }
        previous = snapshot;

        ++trajectory.heat_polls;
        trajectory.samples.push_back(make_sample(snapshot, true));
        const double hottest = snapshot.hottest();
        if (hottest > trajectory.peak) {
            trajectory.peak = hottest;
        }

        if (progress) {
            progress("нагрев " + std::to_string(trajectory.heat_polls) + ": " +
                     format_temperature(hottest) + " C (+" +
                     format_temperature(hottest - trajectory.baseline) + ")");
        }

        if (hottest >= max_temp) {
            break;
        }
        if (hottest - trajectory.baseline >= target_delta) {
            break;
        }
    }

    stop = true;
    for (std::thread& worker : workers) {
        worker.join();
    }

    if (trajectory.heat_polls >= max_heat_polls &&
        trajectory.peak - trajectory.baseline < target_delta) {
        throw EntropyDepletionException(
            "нагрев не изменил температуру: датчики не реагируют на нагрузку");
    }

    // ---- фаза остывания
    const int max_cool_polls = 90;  // ~1.5 минуты
    while (trajectory.cool_polls < max_cool_polls) {
        Sleep(1000);
        const ThermalSnapshot snapshot = monitor.read();
        check_temperature_range(snapshot);

        ++trajectory.cool_polls;
        trajectory.samples.push_back(make_sample(snapshot, false));
        const double hottest = snapshot.hottest();

        if (progress) {
            progress("остывание " + std::to_string(trajectory.cool_polls) + ": " +
                     format_temperature(hottest) + " C");
        }

        // Остыли до базовой линии (с допуском 1 C) - цикл завершён.
        if (hottest <= trajectory.baseline + 1.0) {
            break;
        }
    }

    return trajectory;
}

