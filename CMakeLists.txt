cmake_minimum_required(VERSION 3.15)

project(gost94_thermal_trng LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Тип сборки" FORCE)
endif()

# Ядро проекта: длинная арифметика, ГОСТ-хеш, ГОСТ Р 34.10-94 и тепловой TRNG.
set(CORE_SOURCES
    src/bigint.cpp
    src/gost_hash.cpp
    src/gost_34_10_94.cpp
    src/gost_params.cpp
    src/crypto_sponge.cpp
    src/health_check.cpp
    src/sensors_winapi.cpp
    src/external_monitor.cpp
    src/thermal_cycle.cpp
    src/trng_gost.cpp
)

# Консольная версия (сценарий ТЗ и режимы --genkey/--sign/--verify/--random).
add_executable(gost94_thermal_trng src/main.cpp ${CORE_SOURCES})
target_include_directories(gost94_thermal_trng PRIVATE include)
target_link_libraries(gost94_thermal_trng PRIVATE pdh powrprof wbemuuid)

# Оконная версия (три страницы: датчики, генератор, сообщение).
add_executable(gost94_thermal_trng_gui WIN32 src/gui_main.cpp ${CORE_SOURCES})
target_include_directories(gost94_thermal_trng_gui PRIVATE include)
target_compile_definitions(gost94_thermal_trng_gui PRIVATE UNICODE _UNICODE)
target_link_libraries(gost94_thermal_trng_gui PRIVATE pdh powrprof wbemuuid)

# Два окна: Отправитель и Получатель (вариант по требованиям преподавателя).
add_executable(gost94_sender_receiver WIN32 src/sender_receiver.cpp ${CORE_SOURCES})
target_include_directories(gost94_sender_receiver PRIVATE include)
target_compile_definitions(gost94_sender_receiver PRIVATE UNICODE _UNICODE)
target_link_libraries(gost94_sender_receiver PRIVATE pdh powrprof wbemuuid comctl32)

if(MSVC)
    # /utf-8 - корректные русские строки. Права администратора не требуем:
    # Core Temp читается из shared memory и без них, а запускаем её через UAC
    # только когда это действительно нужно.
    foreach(target gost94_thermal_trng gost94_thermal_trng_gui gost94_sender_receiver)
        target_compile_options(${target} PRIVATE /utf-8 /W3)
    endforeach()
endif()
