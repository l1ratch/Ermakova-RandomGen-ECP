// trng_gost.hpp - тепловой TRNG: температуры -> энтропия -> равномерные числа.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "bigint.hpp"
#include "crypto_sponge.hpp"
#include "thermal_cycle.hpp"

class ThermalTRNG {
public:
    // Один снимок датчиков (для вывода списка источников / GUI).
    std::vector<std::string> source_names();

    // Параметры теплового цикла.
    void set_target_delta(double celsius) { target_delta_ = celsius; }
    void set_max_temp(double celsius) { max_temp_ = celsius; }
    void set_progress(std::function<void(const std::string&)> progress) {
        progress_ = std::move(progress);
    }

    // Запускает тепловой цикл, собирает энтропию из температур и выдаёт
    // равномерное число в [1, q-1].
    BigInt generate_uniform(const BigInt& q);

    const ThermalTrajectory& last_trajectory() const { return trajectory_; }

private:
    CryptoSponge sponge_;
    ThermalTrajectory trajectory_;
    double target_delta_ = 5.0;
    double max_temp_ = 85.0;
    std::function<void(const std::string&)> progress_;
};
