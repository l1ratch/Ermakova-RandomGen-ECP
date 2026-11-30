// sensors_winapi.cpp - температуры из штатных источников Windows:
// зоны ACPI (PDH и WMI) и SMART-температуры дисков.
// Никаких счётчиков тактов и фоновых потоков здесь больше нет.
#include "sensors_winapi.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wbemidl.h>
#include <winioctl.h>

#include <cstddef>
#include <cstdint>
#include <string>

#pragma comment(lib, "wbemuuid.lib")

namespace {

using Reading = std::pair<std::string, double>;

// ---------------------------------------------------------------- ACPI (PDH)

std::vector<Reading> read_acpi_temps() {
    // Неудачный поиск счётчика PDH стоит сотни миллисекунд, поэтому
    // доступность проверяем один раз.
    static bool checked = false;
    static const wchar_t* working_path = nullptr;
    static bool unavailable = false;

    std::vector<Reading> result;
    if (unavailable) {
        return result;
    }

    PDH_HQUERY query = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) {
        unavailable = true;
        return result;
    }

    const wchar_t* paths[] = {
        L"\\Thermal Zone Information(*)\\High Precision Temperature",
        L"\\Thermal Zone Information(*)\\Temperature",
    };

    PDH_HCOUNTER counter = nullptr;
    if (!checked) {
        for (const wchar_t* path : paths) {
            if (PdhAddEnglishCounterW(query, path, 0, &counter) == ERROR_SUCCESS) {
                working_path = path;
                break;
            }
        }
        checked = true;
    } else if (working_path != nullptr) {
        PdhAddEnglishCounterW(query, working_path, 0, &counter);
    }

    if (counter == nullptr) {
        unavailable = true;
        PdhCloseQuery(query);
        return result;
    }

    PdhCollectQueryData(query);

    DWORD buffer_size = 0;
    DWORD item_count = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(
        counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &buffer_size, &item_count, nullptr);
    if (status != PDH_MORE_DATA || buffer_size == 0 || item_count == 0) {
        unavailable = true;
        PdhCloseQuery(query);
        return result;
    }

    std::vector<uint64_t> buffer((buffer_size + 7) / 8);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    status = PdhGetFormattedCounterArrayW(
        counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &buffer_size, &item_count, items);
    if (status == ERROR_SUCCESS) {
        for (DWORD i = 0; i < item_count; ++i) {
            if (items[i].FmtValue.CStatus != ERROR_SUCCESS) {
                continue;
            }
            // Счётчик отдаёт десятые доли кельвина.
            result.emplace_back("Зона ACPI " + std::to_string(i),
                                items[i].FmtValue.doubleValue / 10.0 - 273.15);
        }
    }

    PdhCloseQuery(query);
    return result;
}

// ---------------------------------------------------------------- ACPI (WMI)

class WmiContext {
public:
    ~WmiContext() {
        if (service_ != nullptr) service_->Release();
        if (locator_ != nullptr) locator_->Release();
        if (com_initialized_) CoUninitialize();
    }

    IWbemServices* connect() {
        if (checked_) {
            return available_ ? service_ : nullptr;
        }
        checked_ = true;

        const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com_initialized_ = SUCCEEDED(init);
        if (FAILED(init) && init != RPC_E_CHANGED_MODE && init != S_FALSE) {
            return nullptr;
        }

        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IWbemLocator,
                                    reinterpret_cast<void**>(&locator_)))) {
            return nullptr;
        }

        BSTR namespace_name = SysAllocString(L"ROOT\\WMI");
        const HRESULT connected =
            locator_->ConnectServer(namespace_name, nullptr, nullptr, nullptr, 0,
                                    nullptr, nullptr, &service_);
        SysFreeString(namespace_name);
        if (FAILED(connected)) {
            return nullptr;
        }

        available_ = true;
        return service_;
    }

    void mark_unavailable() { available_ = false; }

private:
    bool checked_ = false;
    bool available_ = false;
    bool com_initialized_ = false;
    IWbemLocator* locator_ = nullptr;
    IWbemServices* service_ = nullptr;
};

std::vector<Reading> read_wmi_temps() {
    std::vector<Reading> result;

    static WmiContext context;
    IWbemServices* service = context.connect();
    if (service == nullptr) {
        return result;
    }

    BSTR language = SysAllocString(L"WQL");
    BSTR query = SysAllocString(
        L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature");
    IEnumWbemClassObject* enumerator = nullptr;
    const HRESULT executed = service->ExecQuery(language, query, 0, nullptr, &enumerator);
    SysFreeString(language);
    SysFreeString(query);
    if (FAILED(executed)) {
        context.mark_unavailable();
        return result;
    }

    for (;;) {
        IWbemClassObject* object = nullptr;
        ULONG returned = 0;
        if (enumerator->Next(WBEM_INFINITE, 1, &object, &returned) != S_OK || returned == 0) {
            break;
        }

        VARIANT temperature;
        VariantInit(&temperature);
        if (SUCCEEDED(object->Get(L"CurrentTemperature", 0, &temperature, nullptr, nullptr)) &&
            temperature.vt == VT_I4) {
            result.emplace_back("Зона WMI " + std::to_string(result.size()),
                                static_cast<double>(temperature.lVal) / 10.0 - 273.15);
        }
        VariantClear(&temperature);
        object->Release();
    }

    enumerator->Release();
    return result;
}

// ---------------------------------------------------------------- диски

std::vector<Reading> read_disk_temps() {
    std::vector<Reading> result;

    for (int disk = 0; disk < 16; ++disk) {
        const std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(disk);
        HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            continue;  // нет такого диска или нет прав администратора
        }

        STORAGE_PROPERTY_QUERY query{};
        query.PropertyId = StorageDeviceTemperatureProperty;
        query.QueryType = PropertyStandardQuery;

        uint8_t buffer[1024] = {};
        DWORD returned = 0;
        const BOOL ok = DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY,
                                        &query, sizeof(query), buffer, sizeof(buffer),
                                        &returned, nullptr);
        CloseHandle(handle);
        if (!ok) {
            continue;
        }

        const auto* descriptor =
            reinterpret_cast<const STORAGE_TEMPERATURE_DATA_DESCRIPTOR*>(buffer);
        const size_t header_size =
            offsetof(STORAGE_TEMPERATURE_DATA_DESCRIPTOR, TemperatureInfo);
        const size_t max_count =
            returned > header_size ? (returned - header_size) / sizeof(STORAGE_TEMPERATURE_INFO) : 0;
        size_t count = descriptor->InfoCount;
        if (count > max_count) {
            count = max_count;
        }
        for (size_t i = 0; i < count && i < 8; ++i) {
            const STORAGE_TEMPERATURE_INFO& info = descriptor->TemperatureInfo[i];
            if (info.Temperature == STORAGE_TEMPERATURE_VALUE_NOT_REPORTED) {
                continue;
            }
            std::string name = "Диск " + std::to_string(disk);
            if (count > 1) {
                name += " (датчик " + std::to_string(info.Index) + ")";
            }
            result.emplace_back(name, static_cast<double>(info.Temperature));
        }
    }

    return result;
}

}  // namespace

std::vector<NativeTemperature> read_native_temperatures() {
    std::vector<NativeTemperature> result;
    const std::vector<std::vector<Reading>> groups = {
        read_acpi_temps(),
        read_wmi_temps(),
        read_disk_temps(),
    };
    for (const std::vector<Reading>& group : groups) {
        for (const Reading& reading : group) {
            NativeTemperature temperature;
            temperature.name = reading.first;
            temperature.celsius = reading.second;
            result.push_back(temperature);
        }
    }
    return result;
}
