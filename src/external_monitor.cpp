// external_monitor.cpp - чтение температур из Core Temp (shared memory).
//
// Формат структуры опубликован ALCPU (CoreTempSDK):
//   mapping "CoreTempMappingObjectEx" (или "Global\CoreTempMappingObjectEx"),
//   4-байтное выравнивание, версия структуры 2.
#include "external_monitor.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <cstring>
#include <string>
#include <vector>

#include "health_check.hpp"
#include "sensors_winapi.hpp"

namespace {

// Структура CoreTempSharedDataEx из SDK (4-байтное выравнивание).
#pragma pack(push, 4)
struct CoreTempSharedData {
    unsigned int uiLoad[256];
    unsigned int uiTjMax[128];
    unsigned int uiCoreCnt;
    unsigned int uiCPUCnt;
    float fTemp[256];
    float fVID;
    float fCPUSpeed;
    float fFSBSpeed;
    float fMultiplier;
    char sCPUName[100];
    unsigned char ucFahrenheit;
    unsigned char ucDeltaToTjMax;
    unsigned char ucTdpSupported;
    unsigned char ucPowerSupported;
    unsigned int uiStructVersion;
    unsigned int uiTdp[128];
    float fPower[128];
    float fMultipliers[256];
};
#pragma pack(pop)

const wchar_t* kMappingNames[] = {
    L"Global\\CoreTempMappingObjectEx",
    L"CoreTempMappingObjectEx",
};

// Открывает mapping и копирует структуру. false - Core Temp не запущена.
bool read_shared_data(CoreTempSharedData& data) {
    for (const wchar_t* name : kMappingNames) {
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
        if (mapping == nullptr) {
            continue;
        }
        const void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
        if (view != nullptr) {
            CopyMemory(&data, view, sizeof(data));
            UnmapViewOfFile(view);
            CloseHandle(mapping);
            return true;
        }
        CloseHandle(mapping);
    }
    return false;
}

// Путь к нашему exe, чтобы найти tools\CoreTemp рядом с программой.
std::wstring executable_directory() {
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring full(path, length);
    const size_t slash = full.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : full.substr(0, slash);
}

bool file_exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

}  // namespace

double ThermalSnapshot::hottest() const {
    double value = 0.0;
    for (const ThermalCore& core : cores) {
        if (core.celsius > value) {
            value = core.celsius;
        }
    }
    return value;
}

bool ExternalMonitor::try_read_core_temp(ThermalSnapshot& snapshot) {
    CoreTempSharedData data{};
    if (!read_shared_data(data)) {
        return false;
    }

    snapshot = ThermalSnapshot();
    snapshot.source = "Core Temp";
    snapshot.cpu_name = std::string(data.sCPUName, strnlen(data.sCPUName, sizeof(data.sCPUName)));

    const unsigned int cores = data.uiCoreCnt > 256 ? 256 : data.uiCoreCnt;
    for (unsigned int i = 0; i < cores; ++i) {
        float value = data.fTemp[i];
        // ucDeltaToTjMax: показано расстояние до TjMax, а не абсолютная температура.
        if (data.ucDeltaToTjMax != 0) {
            value = static_cast<float>(data.uiTjMax[i]) - value;
        }
        if (data.ucFahrenheit != 0) {
            value = (value - 32.0f) * 5.0f / 9.0f;
        }

        ThermalCore core;
        core.name = "Ядро " + std::to_string(i);
        core.celsius = static_cast<double>(value);
        core.load_percent = static_cast<double>(data.uiLoad[i]);
        core.mhz = static_cast<double>(data.fCPUSpeed);
        core.watts = (data.ucPowerSupported != 0) ? static_cast<double>(data.fPower[i]) : 0.0;
        snapshot.cores.push_back(core);
    }
    return !snapshot.cores.empty();
}

bool ExternalMonitor::launch_core_temp() {
    if (launched_) {
        return false;
    }
    launched_ = true;

    const std::wstring directory = executable_directory();
    const std::wstring candidates[] = {
        directory + L"\\tools\\CoreTemp\\Core Temp.exe",
        directory + L"\\..\\tools\\CoreTemp\\Core Temp.exe",
        directory + L"\\Core Temp.exe",
        directory + L"\\tools\\Core Temp.exe",
    };

    std::wstring program;
    for (const std::wstring& candidate : candidates) {
        if (file_exists(candidate)) {
            program = candidate;
            break;
        }
    }
    if (program.empty()) {
        return false;
    }

    // Core Temp требует прав администратора для своего драйвера, поэтому
    // запускаем её через UAC ("runas"). Если пользователь откажет - вернём false.
    const std::wstring working_directory = program.substr(0, program.find_last_of(L"\\/"));
    const HINSTANCE launched = ShellExecuteW(nullptr, L"runas", program.c_str(), nullptr,
                                             working_directory.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(launched) <= 32) {
        return false;
    }

    // Ждём появления mapping: Core Temp стартует и включает shared memory.
    for (int attempt = 0; attempt < 40; ++attempt) {
        Sleep(250);
        CoreTempSharedData data{};
        if (read_shared_data(data)) {
            return true;
        }
    }
    return false;
}

ThermalSnapshot ExternalMonitor::read() {
    ThermalSnapshot snapshot;

    if (!try_read_core_temp(snapshot)) {
        if (launch_core_temp() && try_read_core_temp(snapshot)) {
            return snapshot;
        }

        // Резерв: штатные датчики Windows (ACPI/диски), без Core Temp.
        const std::vector<NativeTemperature> native = read_native_temperatures();
        if (!native.empty()) {
            snapshot = ThermalSnapshot();
            snapshot.source = "штатные датчики Windows";
            snapshot.cpu_name = "CPU/диски";
            for (size_t i = 0; i < native.size(); ++i) {
                ThermalCore core;
                core.name = native[i].name;
                core.celsius = native[i].celsius;
                snapshot.cores.push_back(core);
            }
            return snapshot;
        }

        throw ThermalSensorSafetyException(
            "нет ни одного датчика температуры: Core Temp не запущена "
            "(tools\\CoreTemp\\Core Temp.exe) и ACPI/диски недоступны");
    }

    return snapshot;
}
