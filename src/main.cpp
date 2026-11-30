// main.cpp - консольная утилита ThermalTRNG (тепловой режим) + ГОСТ Р 34.10-94.
//
// ТЗ (сценарий по умолчанию): температуры -> ключи -> подпись -> проверка.
// Дополнительные режимы:
//   --sources   показать датчики температуры и выйти
//   --random N  сгенерировать N чисел в диапазоне 1..q-1 (каждое - тепловой цикл)
//   --genkey    ключевая пара в файлы --priv/--pub
//   --sign      подпись сообщения ключом из --priv в файл --sig
//   --verify    проверка подписи из --sig по ключу --pub
//   --msg TEXT  сообщение (иначе вводится с клавиатуры)
//   --target-dt N  нагрев на N градусов (по умолчанию 5)
//   --max-temp N   предохранительный потолок (по умолчанию 85)
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>

#include <windows.h>

#include "gost_34_10_94.hpp"
#include "gost_hash.hpp"
#include "health_check.hpp"
#include "trng_gost.hpp"

namespace {

void print_help() {
    std::cout <<
        "ThermalTRNG (тепловой режим) + ГОСТ Р 34.10-94\n\n"
        "  без аргументов  сценарий ТЗ: датчики -> ключи -> подпись -> проверка\n"
        "  --sources       показать датчики температуры\n"
        "  --random N      N чисел из [1, q-1] в HEX (каждое - нагрев/остывание)\n"
        "  --genkey        ключевая пара -> файлы (--priv, --pub)\n"
        "  --sign          подпись сообщения (--priv, --msg) -> файл --sig\n"
        "  --verify        проверка подписи (--pub, --msg, --sig)\n"
        "  --priv FILE     закрытый ключ (private.key)\n"
        "  --pub FILE      открытый ключ (public.key)\n"
        "  --sig FILE      подпись r,s в HEX (signature.txt)\n"
        "  --msg TEXT      сообщение\n"
        "  --target-dt N   цель нагрева в градусах (5)\n"
        "  --max-temp N    потолок температуры (85)\n"
        "  --help          эта справка\n\n"
        "Температуры читаются из Core Temp (tools\\CoreTemp\\Core Temp.exe).\n"
        "Без него программа использует штатные датчики ACPI/дисков, а если их нет -\n"
        "останавливается с ThermalSensorSafetyException.\n";
}

std::string read_hex_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("не удалось открыть файл " + path);
    }
    std::string line;
    std::string hex;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        for (char c : line) {
            if (c != ' ' && c != '\t') {
                hex.push_back(c);
            }
        }
    }
    return hex;
}

void write_text_file(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::trunc);
    if (!out) {
        throw std::runtime_error("не удалось записать файл " + path);
    }
    out << text;
}

void show_sources(ThermalTRNG& rng) {
    for (const std::string& line : rng.source_names()) {
        std::cout << "  " << line << "\n";
    }
}

void save_signature(const std::string& path, const gost3410_94::Signature& signature) {
    write_text_file(path, signature.r.to_hex() + "\n" + signature.s.to_hex() + "\n");
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(65001);
    SetConsoleCP(65001);

    std::string mode;
    std::string message;
    std::string private_path = "private.key";
    std::string public_path = "public.key";
    std::string signature_path = "signature.txt";
    long long random_count = 0;
    double target_delta = 5.0;
    double max_temp = 85.0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--sources" || arg == "--genkey" || arg == "--sign" ||
            arg == "--verify" || arg == "--help" || arg == "-h") {
            mode = arg;
        } else if (arg == "--random" && i + 1 < argc) {
            random_count = std::atoll(argv[++i]);
            mode = arg;
        } else if (arg == "--msg" && i + 1 < argc) {
            message = argv[++i];
        } else if ((arg == "--priv" || arg == "-k") && i + 1 < argc) {
            private_path = argv[++i];
        } else if ((arg == "--pub" || arg == "-p") && i + 1 < argc) {
            public_path = argv[++i];
        } else if ((arg == "--sig" || arg == "-s") && i + 1 < argc) {
            signature_path = argv[++i];
        } else if (arg == "--target-dt" && i + 1 < argc) {
            target_delta = std::atof(argv[++i]);
        } else if (arg == "--max-temp" && i + 1 < argc) {
            max_temp = std::atof(argv[++i]);
        } else {
            std::cerr << "неизвестный аргумент: " << arg << "\n";
            print_help();
            return 2;
        }
    }

    try {
        ThermalTRNG rng;
        rng.set_target_delta(target_delta);
        rng.set_max_temp(max_temp);
        rng.set_progress([](const std::string& line) {
            std::cerr << "  " << line << "\n";
        });

        if (mode == "--help" || mode == "-h") {
            print_help();
            return 0;
        }

        if (mode == "--sources") {
            std::cout << "Источники температуры:\n";
            show_sources(rng);
            return 0;
        }

        if (mode == "--random") {
            if (random_count < 1) {
                std::cerr << "--random требует N >= 1\n";
                return 2;
            }
            for (long long i = 0; i < random_count; ++i) {
                std::cout << rng.generate_uniform(gost3410_94::group_q()).to_hex() << "\n";
            }
            return 0;
        }

        if (mode == "--genkey") {
            const gost3410_94::KeyPair pair = gost3410_94::generate_keypair(rng);
            write_text_file(private_path, pair.x.to_hex() + "\n");
            write_text_file(public_path, pair.y.to_hex() + "\n");
            std::cout << "ключи сохранены:\n"
                      << "  " << private_path << " (x = " << pair.x.to_hex() << ")\n"
                      << "  " << public_path << " (y = " << pair.y.to_hex() << ")\n";
            return 0;
        }

        if (mode == "--sign" || mode == "--verify") {
            if (message.empty()) {
                std::cout << "Введите сообщение: ";
                std::getline(std::cin, message);
            }
        }

        if (mode == "--sign") {
            const BigInt x = BigInt::from_hex(read_hex_file(private_path));
            std::cout << "Ключ x взят из " << private_path
                      << "; тепловой цикл нужен только для разового k\n";
            const gost3410_94::Signature signature = gost3410_94::sign(message, x, rng);
            save_signature(signature_path, signature);
            std::cout << "H(M) = " << gost94::hash_hex(message) << "\n"
                      << "  k = " << signature.k.to_hex() << "\n"
                      << "  r = " << signature.r.to_hex() << "\n"
                      << "  s = " << signature.s.to_hex() << "\n"
                      << "подпись сохранена в " << signature_path << "\n";
            return 0;
        }

        if (mode == "--verify") {
            const BigInt y = BigInt::from_hex(read_hex_file(public_path));

            std::ifstream in(signature_path);
            if (!in) {
                throw std::runtime_error("не удалось открыть файл " + signature_path);
            }
            std::string r_hex, s_hex;
            std::getline(in, r_hex);
            std::getline(in, s_hex);
            gost3410_94::Signature signature;
            signature.r = BigInt::from_hex(r_hex);
            signature.s = BigInt::from_hex(s_hex);

            const bool ok = gost3410_94::verify(message, y, signature);
            std::cout << (ok ? "Подпись ВЕРНА\n" : "Подпись НЕДЕЙСТВИТЕЛЬНА\n");
            return ok ? 0 : 3;
        }

        // Сценарий по умолчанию (по ТЗ).
        std::cout << "=== ThermalTRNG (температуры) + ГОСТ Р 34.10-94 ===\n\n";
        std::cout << "Источники температуры:\n";
        show_sources(rng);
        std::cout << "\n";

        std::cout << "Выработка ключевой пары (идёт нагрев процессора)...\n";
        const gost3410_94::KeyPair pair = gost3410_94::generate_keypair(rng);
        std::cout << "  закрытый ключ x = " << pair.x.to_hex() << "\n";
        std::cout << "  открытый  ключ y = " << pair.y.to_hex() << "\n\n";

        if (message.empty()) {
            std::cout << "Введите сообщение (Enter - тестовое): ";
            std::getline(std::cin, message);
        }
        if (message.empty()) {
            message = "Тестовое сообщение для ГОСТ Р 34.10-94";
            std::cout << "  взято: " << message << "\n";
        }

        std::cout << "  H(M) = " << gost94::hash_hex(message) << "\n";
        std::cout << "Подпись (снова тепловой цикл)...\n";
        const gost3410_94::Signature signature = gost3410_94::sign(message, pair.x, rng);
        std::cout << "  k = " << signature.k.to_hex() << "\n";
        std::cout << "  r = " << signature.r.to_hex() << "\n";
        std::cout << "  s = " << signature.s.to_hex() << "\n\n";

        std::cout << "Проверка исходного сообщения: "
                  << (gost3410_94::verify(message, pair.y, signature)
                          ? "Подпись ВЕРНА\n"
                          : "Подпись НЕДЕЙСТВИТЕЛЬНА\n");

        std::string tampered = message;
        tampered[0] = static_cast<char>(tampered[0] ^ 0x01);
        std::cout << "Проверка изменённого сообщения: "
                  << (gost3410_94::verify(tampered, pair.y, signature)
                          ? "Подпись ВЕРНА\n"
                          : "Подпись НЕДЕЙСТВИТЕЛЬНА\n");
        return 0;

    } catch (const ThermalSensorSafetyException& error) {
        std::cerr << "\nАВАРИЙНЫЙ ОСТАНОВ (датчики): " << error.what() << "\n";
    } catch (const EntropyDepletionException& error) {
        std::cerr << "\nАВАРИЙНЫЙ ОСТАНОВ (энтропия): " << error.what() << "\n";
    } catch (const std::exception& error) {
        std::cerr << "\nОШИБКА: " << error.what() << "\n";
    }
    return 1;
}

