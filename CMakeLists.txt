cmake_minimum_required(VERSION 3.15)

project(ermakova_randomgen_ecp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Тип сборки" FORCE)
endif()

# ---------------------------------------------------------------------------
# Общее ядро: BigInt, ГОСТ 34.11-94, ГОСТ 34.10-94, тепловой TRNG, датчики.
# Используется и первой практикой (ЭЦП), и второй (электронные торги).
# ---------------------------------------------------------------------------
add_library(crypto_core STATIC
    core/bigint.cpp
    core/crypto_sponge.cpp
    core/external_monitor.cpp
    core/gost_34_10_94.cpp
    core/gost_hash.cpp
    core/gost_params.cpp
    core/health_check.cpp
    core/sensors_winapi.cpp
    core/thermal_cycle.cpp
    core/trng_gost.cpp
)
target_include_directories(crypto_core PUBLIC core)
target_link_libraries(crypto_core PUBLIC pdh powrprof wbemuuid)

if(MSVC)
    # /utf-8 — исходники в UTF-8. Права администратора не требуются:
    # Core Temp стартует со своей стороны, программа только читает память.
    target_compile_options(crypto_core PRIVATE /utf-8 /W3)
endif()

# ---------------------------------------------------------------------------
# Практика 1: тепловой генератор + ЭЦП ГОСТ Р 34.10-94.
# ---------------------------------------------------------------------------
add_executable(gost94_thermal_trng lab1_trng_ecp/main.cpp)
target_link_libraries(gost94_thermal_trng PRIVATE crypto_core)

add_executable(gost94_thermal_trng_gui WIN32 lab1_trng_ecp/gui_main.cpp)
target_compile_definitions(gost94_thermal_trng_gui PRIVATE UNICODE _UNICODE)
target_link_libraries(gost94_thermal_trng_gui PRIVATE crypto_core)

add_executable(gost94_sender_receiver WIN32 lab1_trng_ecp/sender_receiver.cpp)
target_compile_definitions(gost94_sender_receiver PRIVATE UNICODE _UNICODE)
target_link_libraries(gost94_sender_receiver PRIVATE crypto_core comctl32)

if(MSVC)
    foreach(target gost94_thermal_trng gost94_thermal_trng_gui gost94_sender_receiver)
        target_compile_options(${target} PRIVATE /utf-8 /W3)
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Практика 2: электронные торги с закрытыми заявками.
# ---------------------------------------------------------------------------
add_library(auction_shared STATIC
    lab2_auction/shared/json_lite.cpp
    lab2_auction/shared/net_win.cpp
    lab2_auction/shared/rng_fast.cpp
    lab2_auction/shared/rsa_lab.cpp
    lab2_auction/shared/ffs_lab.cpp
    lab2_auction/shared/gost_lab.cpp
)
target_include_directories(auction_shared PUBLIC lab2_auction/shared)
target_link_libraries(auction_shared PUBLIC crypto_core ws2_32)

# Сетевой брокер (консоль).
add_executable(auction_server lab2_auction/server/main.cpp)
target_link_libraries(auction_server PRIVATE auction_shared)

# Самопроверка криптографии без окон и сети.
add_executable(auction_selftest lab2_auction/selftest/main.cpp)
target_link_libraries(auction_selftest PRIVATE auction_shared)

# Сетевое окно организатора.
add_executable(auction_organizer WIN32 lab2_auction/organizer/main.cpp)
target_compile_definitions(auction_organizer PRIVATE UNICODE _UNICODE)
target_link_libraries(auction_organizer PRIVATE auction_shared comctl32)

# Окно участника (запускается по одному на устройство).
add_executable(auction_participant WIN32 lab2_auction/participant/main.cpp)
target_compile_definitions(auction_participant PRIVATE UNICODE _UNICODE)
target_link_libraries(auction_participant PRIVATE auction_shared comctl32 shell32)

if(MSVC)
    foreach(target auction_shared auction_server auction_selftest auction_organizer
                   auction_participant)
        target_compile_options(${target} PRIVATE /utf-8 /W3)
    endforeach()
endif()
