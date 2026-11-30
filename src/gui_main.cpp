// gui_main.cpp - РѕРєРѕРЅРЅС‹Р№ РёРЅС‚РµСЂС„РµР№СЃ: С‚СЂРё СЃС‚СЂР°РЅРёС†С‹ (РґР°С‚С‡РёРєРё, РіРµРЅРµСЂР°С‚РѕСЂ, СЃРѕРѕР±С‰РµРЅРёРµ).
// Только стандартные контролы Win32, ядро проекта то же, что у консольной версии.
#include <windows.h>

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "gost_34_10_94.hpp"
#include "gost_hash.hpp"
#include "health_check.hpp"
#include "trng_gost.hpp"

namespace {

// РРґРµРЅС‚РёС„РёРєР°С‚РѕСЂС‹ РєРѕРЅС‚СЂРѕР»РѕРІ.
constexpr int ID_TITLE = 100;
constexpr int ID_PAGE = 101;
constexpr int ID_SENSORS = 200;
constexpr int ID_REFRESH = 201;
constexpr int ID_KEYS = 300;
constexpr int ID_RANDOM = 301;
constexpr int ID_GEN_OUT = 302;
constexpr int ID_HINT = 303;
constexpr int ID_GEN_HINT = 304;
constexpr int ID_MESSAGE = 400;
constexpr int ID_SIGN = 401;
constexpr int ID_VERIFY = 402;
constexpr int ID_SIGN_OUT = 404;
constexpr int ID_SIGN_HINT = 405;
constexpr int ID_BACK = 500;
constexpr int ID_NEXT = 501;
constexpr int ID_STATUS = 502;
constexpr int ID_LOG = 600;
constexpr int ID_LOG_LABEL = 601;

HWND g_title = nullptr;
HWND g_page = nullptr;
HWND g_sensors = nullptr;
HWND g_refresh = nullptr;
HWND g_keys = nullptr;
HWND g_random = nullptr;
HWND g_gen_out = nullptr;
HWND g_sensor_hint = nullptr;
HWND g_gen_hint = nullptr;
HWND g_message = nullptr;
HWND g_sign = nullptr;
HWND g_verify = nullptr;
HWND g_sign_out = nullptr;
HWND g_sign_hint = nullptr;
HWND g_back = nullptr;
HWND g_next = nullptr;
HWND g_status = nullptr;
HWND g_log = nullptr;
HWND g_log_label = nullptr;
HFONT g_font = nullptr;
HFONT g_mono = nullptr;

int g_page_index = 0;
BigInt g_private_key;
BigInt g_public_key;
gost3410_94::Signature g_signature;
bool g_have_signature = false;

HWND g_main_window = nullptr;
double g_target_delta = 5.0;  // нагрев на 5 C
double g_max_temp = 85.0;     // предохранительный потолок

constexpr UINT WM_APP_PROGRESS = WM_APP + 2;
constexpr UINT WM_APP_DONE = WM_APP + 3;

struct UiResult {
    int target;             // ID контрола для результата (0 - не выводить)
    std::wstring text;      // текст результата или сообщение об ошибке
    std::wstring status;    // строка статуса
    bool error;
};

const wchar_t* kPageTitles[3] = {
    L"1. Датчики системы",
    L"2. Генератор",
    L"3. Сообщение и подпись",
};

// UTF-8 (std::string из ядра) <-> UTF-16 (WinAPI).
std::wstring widen(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(),
                                         static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        out.data(), size);
    return out;
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) {
        return std::string();
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                         static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring control_text(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length), L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    return text;
}

void set_status(const wchar_t* text) {
    SetWindowTextW(g_status, text);
}

// На время тяжёлой операции блокируем окно и показываем песочные часы.
void set_busy(HWND hwnd, bool busy) {
    EnableWindow(hwnd, !busy);
    SetCursor(LoadCursorW(nullptr, busy ? IDC_WAIT : IDC_ARROW));
    UpdateWindow(hwnd);
}

void show_error(HWND hwnd, const std::exception& error, const wchar_t* title) {
    MessageBoxW(hwnd, widen(error.what()).c_str(), title, MB_ICONERROR | MB_OK);
    set_status(L"Аварийный останов — см. сообщение");
}

// ---------------------------------------------------------------- журнал действий

void reset_log() {
    SetWindowTextW(g_log, L"");
}

void log_line(const std::wstring& line) {
    std::wstring text = control_text(g_log);
    if (text.size() > 20000) {
        text.clear();  // не даём журналу расти бесконечно
    }
    text += line;
    text += L"\r\n";
    SetWindowTextW(g_log, text.c_str());
    SendMessageW(g_log, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendMessageW(g_log, EM_SCROLLCARET, 0, 0);
}

// Прогресс приходит из рабочего потока: строку отдаём окну через сообщение.
void post_progress(const std::string& text) {
    PostMessageW(g_main_window, WM_APP_PROGRESS, 0,
                 reinterpret_cast<LPARAM>(new std::wstring(widen(text))));
}

void post_result(int target, std::wstring text, std::wstring status, bool error) {
    auto* result = new UiResult{target, std::move(text), std::move(status), error};
    PostMessageW(g_main_window, WM_APP_DONE, 0, reinterpret_cast<LPARAM>(result));
}

// На время длительного теплового цикла блокируем кнопки.
void set_controls_enabled(bool enabled) {
    EnableWindow(g_refresh, enabled);
    EnableWindow(g_keys, enabled);
    EnableWindow(g_random, enabled);
    EnableWindow(g_sign, enabled);
    EnableWindow(g_verify, enabled);
    EnableWindow(g_back, enabled && g_page_index > 0);
    EnableWindow(g_next, enabled && g_page_index < 2);
    SetCursor(LoadCursorW(nullptr, enabled ? IDC_ARROW : IDC_WAIT));
}

}  // namespace

namespace {

HFONT g_bold = nullptr;

HWND make_control(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                  int x, int y, int w, int h, int id, HFONT font) {
    HWND control = CreateWindowExW(
        0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return control;
}

void create_controls(HWND hwnd) {
    g_font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Segoe UI");
    g_bold = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Segoe UI");
    g_mono = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         FIXED_PITCH, L"Consolas");

    g_title = make_control(hwnd, L"STATIC", L"ThermalTRNG + ГОСТ Р 34.10-94",
                           SS_LEFT, 20, 12, 740, 28, ID_TITLE, g_bold);
    g_page = make_control(hwnd, L"STATIC", kPageTitles[0],
                          SS_LEFT, 20, 44, 740, 22, ID_PAGE, g_font);

    // Страница 1: список датчиков.
    g_sensor_hint = make_control(
        hwnd, L"STATIC",
        L"Температуры из Core Temp (tools\\CoreTemp). Если её нет — штатные датчики ACPI/дисков.",
        SS_LEFT, 20, 74, 740, 20, ID_HINT, g_font);
    g_sensors = make_control(hwnd, L"LISTBOX", L"",
                             WS_BORDER | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
                             20, 98, 740, 330, ID_SENSORS, g_mono);
    g_refresh = make_control(hwnd, L"BUTTON", L"Обновить показания",
                             BS_PUSHBUTTON, 20, 438, 220, 34, ID_REFRESH, g_font);

    // Страница 2: генератор.
    g_gen_hint = make_control(
        hwnd, L"STATIC",
        L"Каждое нажатие греет процессор и снимает кривые нагрева/остывания. Журнал справа.",
        SS_LEFT, 20, 74, 740, 20, ID_GEN_HINT, g_font);
    g_keys = make_control(hwnd, L"BUTTON", L"Выработать ключевую пару",
                          BS_PUSHBUTTON, 20, 100, 240, 36, ID_KEYS, g_font);
    g_random = make_control(hwnd, L"BUTTON", L"Случайное число (1..q-1)",
                            BS_PUSHBUTTON, 280, 100, 240, 36, ID_RANDOM, g_font);
    g_gen_out = make_control(hwnd, L"EDIT", L"",
                             WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                             20, 150, 740, 300, ID_GEN_OUT, g_mono);

    // Страница 3: сообщение и подпись.
    g_sign_hint = make_control(
        hwnd, L"STATIC",
        L"H(M) зависит только от текста; k, r, s — новые при каждой подписи. Этапы — в журнале.",
        SS_LEFT, 20, 74, 740, 20, ID_SIGN_HINT, g_font);
    g_message = make_control(hwnd, L"EDIT", L"",
                             WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL,
                             20, 98, 740, 120, ID_MESSAGE, g_font);
    g_sign = make_control(hwnd, L"BUTTON", L"Подписать",
                          BS_PUSHBUTTON, 20, 230, 240, 34, ID_SIGN, g_font);
    g_verify = make_control(hwnd, L"BUTTON", L"Проверить подпись",
                            BS_PUSHBUTTON, 270, 230, 240, 34, ID_VERIFY, g_font);
    g_sign_out = make_control(hwnd, L"EDIT", L"",
                              WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                              20, 276, 740, 180, ID_SIGN_OUT, g_mono);

    // Навигация и строка состояния.
    g_back = make_control(hwnd, L"BUTTON", L"< Назад",
                          BS_PUSHBUTTON, 20, 472, 140, 32, ID_BACK, g_font);
    g_next = make_control(hwnd, L"BUTTON", L"Далее >",
                          BS_PUSHBUTTON, 170, 472, 140, 32, ID_NEXT, g_font);
    g_status = make_control(hwnd, L"STATIC", L"Готово",
                            SS_LEFT, 330, 478, 430, 22, ID_STATUS, g_font);

    // Правая колонка: пошаговый журнал того, что делает алгоритм.
    g_log_label = make_control(hwnd, L"STATIC", L"Журнал выполнения",
                               SS_LEFT, 780, 74, 350, 20, ID_LOG_LABEL, g_font);
    g_log = make_control(hwnd, L"EDIT", L"",
                         WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                         780, 98, 350, 430, ID_LOG, g_mono);
}

void show_page(int index) {
    g_page_index = index;
    SetWindowTextW(g_page, kPageTitles[index]);

    const bool page0 = index == 0;
    const bool page1 = index == 1;
    const bool page2 = index == 2;

    ShowWindow(g_sensors, page0);
    ShowWindow(g_refresh, page0);
    ShowWindow(g_sensor_hint, page0);

    ShowWindow(g_gen_hint, page1);
    ShowWindow(g_keys, page1);
    ShowWindow(g_random, page1);
    ShowWindow(g_gen_out, page1);

    ShowWindow(g_sign_hint, page2);
    ShowWindow(g_message, page2);
    ShowWindow(g_sign, page2);
    ShowWindow(g_verify, page2);
    ShowWindow(g_sign_out, page2);

    EnableWindow(g_back, index > 0);
    EnableWindow(g_next, index < 2);
}

// Первая страница: опрос всех источников и вывод их в список.
void refresh_sensors(HWND hwnd) {
    SendMessageW(g_sensors, LB_RESETCONTENT, 0, 0);
    reset_log();
    log_line(L"=== Опрос датчиков ===");
    set_busy(hwnd, true);
    try {
        ThermalTRNG rng;  // отдельный сеанс сбора на каждое нажатие
        const std::vector<std::string> names = rng.source_names();
        for (const std::string& name : names) {
            SendMessageW(g_sensors, LB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(widen(name).c_str()));
            log_line(L"  " + widen(name));
        }
        wchar_t status[128];
        swprintf(status, 128, L"Найдено источников: %zu", names.size());
        set_status(status);
    } catch (const std::exception& error) {
        show_error(hwnd, error, L"Fail-Safe: датчики");
        const std::wstring text = L"Аварийный останов: " + widen(error.what());
        set_status(text.c_str());
    }
    set_busy(hwnd, false);
}

}  // namespace

namespace {

// Итоговая строка о траектории для журнала.
std::string trajectory_summary(const ThermalTrajectory& trajectory) {
    char text[256];
    std::snprintf(text, sizeof(text),
                  "итог: %zu опросов (нагрев %d, остывание %d), база %.1f C, пик %.1f C",
                  trajectory.samples.size(), trajectory.heat_polls, trajectory.cool_polls,
                  trajectory.baseline, trajectory.peak);
    return text;
}

// Страница 2: ключевая пара. Тепловой цикл долгий, поэтому считаем в фоне.
void do_generate_keys(HWND) {
    reset_log();
    log_line(L"=== Ключевая пара ГОСТ Р 34.10-94 ===");
    log_line(L"тепловой цикл: нагрев, затем остывание (может занять десятки секунд)");
    set_controls_enabled(false);
    set_status(L"Идёт тепловой цикл...");

    std::thread([] {
        try {
            ThermalTRNG rng;
            rng.set_target_delta(g_target_delta);
            rng.set_max_temp(g_max_temp);
            rng.set_progress([](const std::string& line) { post_progress(line); });

            const gost3410_94::KeyPair pair = gost3410_94::generate_keypair(rng);
            g_private_key = pair.x;
            g_public_key = pair.y;
            g_have_signature = false;

            post_progress(trajectory_summary(rng.last_trajectory()));
            const std::wstring text = L"x (закрытый) = " + widen(pair.x.to_hex()) +
                                      L"\r\n\r\ny (открытый) = " + widen(pair.y.to_hex());
            post_result(ID_GEN_OUT, text, L"Ключевая пара выработана", false);
        } catch (const std::exception& error) {
            post_result(0, widen(error.what()), L"Аварийный останов", true);
        }
    }).detach();
}

// Страница 2: одно равномерное число из [1, q-1].
void do_random(HWND) {
    reset_log();
    log_line(L"=== Случайное число из TRNG ===");
    log_line(L"тепловой цикл: нагрев, затем остывание");
    set_controls_enabled(false);
    set_status(L"Идёт тепловой цикл...");

    std::thread([] {
        try {
            ThermalTRNG rng;
            rng.set_target_delta(g_target_delta);
            rng.set_max_temp(g_max_temp);
            rng.set_progress([](const std::string& line) { post_progress(line); });

            const BigInt value = rng.generate_uniform(gost3410_94::group_q());
            post_progress(trajectory_summary(rng.last_trajectory()));
            const std::wstring text = L"k = " + widen(value.to_hex());
            post_result(ID_GEN_OUT, text, L"Случайное число получено", false);
        } catch (const std::exception& error) {
            post_result(0, widen(error.what()), L"Аварийный останов", true);
        }
    }).detach();
}

// Страница 3: подпись сообщения. Если ключей ещё нет — сначала вырабатываем.
void do_sign(HWND) {
    const std::string message = narrow(control_text(g_message));
    if (message.empty()) {
        set_status(L"Введите сообщение");
        return;
    }

    reset_log();
    log_line(L"=== Подпись сообщения ===");
    log_line(L"1. сообщение: " + std::to_wstring(message.size()) + L" байт");
    log_line(L"2. H(M) = " + widen(gost94::hash_hex(message)));
    if (g_private_key.is_zero()) {
        log_line(L"ключей ещё нет — сначала выработаем их отдельным тепловым циклом");
    } else {
        log_line(L"ключи уже выработаны (страница 2) — используем сохранённые x, y");
    }
    log_line(L"3. для разового k нужен новый тепловой цикл (нагрев/остывание)");
    set_controls_enabled(false);
    set_status(L"Идёт тепловой цикл...");

    std::thread([message] {
        try {
            if (g_private_key.is_zero()) {
                post_progress("ключей не было — вырабатываем автоматически");
                ThermalTRNG key_rng;
                key_rng.set_target_delta(g_target_delta);
                key_rng.set_max_temp(g_max_temp);
                key_rng.set_progress([](const std::string& line) { post_progress(line); });
                const gost3410_94::KeyPair pair = gost3410_94::generate_keypair(key_rng);
                g_private_key = pair.x;
                g_public_key = pair.y;
                post_progress(trajectory_summary(key_rng.last_trajectory()));
            }

            ThermalTRNG rng;
            rng.set_target_delta(g_target_delta);
            rng.set_max_temp(g_max_temp);
            rng.set_progress([](const std::string& line) { post_progress(line); });

            g_signature = gost3410_94::sign(message, g_private_key, rng);
            g_have_signature = true;
            post_progress(trajectory_summary(rng.last_trajectory()));

            post_progress("3. h~ = H(M) mod q = " +
                          gost3410_94::message_hash(message).to_hex());
            post_progress("4. k (из TRNG) = " + g_signature.k.to_hex());
            post_progress("5. r = (a^k mod p) mod q = " + g_signature.r.to_hex());
            post_progress("6. s = (x*r + k*h~) mod q = " + g_signature.s.to_hex());

            const std::wstring text =
                L"H(M) = " + widen(gost94::hash_hex(message)) + L"\r\n\r\n" +
                L"k = " + widen(g_signature.k.to_hex()) + L"\r\n\r\n" +
                L"r = " + widen(g_signature.r.to_hex()) + L"\r\n\r\n" +
                L"s = " + widen(g_signature.s.to_hex());
            post_result(ID_SIGN_OUT, text, L"Сообщение подписано", false);
        } catch (const std::exception& error) {
            post_result(0, widen(error.what()), L"Аварийный останов", true);
        }
    }).detach();
}

// Страница 3: проверка подписи текущего сообщения.
void do_verify(HWND hwnd) {
    if (!g_have_signature) {
        set_status(L"Сначала подпишите сообщение");
        return;
    }

    const std::string message = narrow(control_text(g_message));
    if (message.empty()) {
        set_status(L"Введите сообщение");
        return;
    }

    reset_log();
    log_line(L"=== Проверка подписи ===");
    set_busy(hwnd, true);
    try {
        const BigInt& p = gost3410_94::group_p();
        const BigInt& q = gost3410_94::group_q();
        const BigInt& a = gost3410_94::group_a();

        log_line(L"1. проверка 0 < r < q и 0 < s < q");
        const bool ranges_ok = !g_signature.r.is_zero() && g_signature.r < q &&
                               !g_signature.s.is_zero() && g_signature.s < q;
        log_line(ranges_ok ? L"   условия выполнены" : L"   условия НЕ выполнены");

        BigInt e = BigInt::mod(gost3410_94::message_hash(message), q);
        if (e.is_zero()) {
            e = BigInt(1);
        }
        log_line(L"2. H(M) = " + widen(gost94::hash_hex(message)));
        log_line(L"   h~ = H(M) mod q = " + widen(e.to_hex()));

        const BigInt v = BigInt::mod_inv(e, q);
        log_line(L"3. v = h~^-1 mod q = " + widen(v.to_hex()));

        const BigInt z1 = BigInt::mod_mul(g_signature.s, v, q);
        const BigInt z2 = BigInt::mod_mul(BigInt::sub(q, g_signature.r), v, q);
        log_line(L"4. z1 = s*v mod q = " + widen(z1.to_hex()));
        log_line(L"   z2 = (q-r)*v mod q = " + widen(z2.to_hex()));

        BigInt u = BigInt::mod_mul(BigInt::mod_pow(a, z1, p),
                                   BigInt::mod_pow(g_public_key, z2, p), p);
        u = BigInt::mod(u, q);
        log_line(L"5. u = ((a^z1 * y^z2) mod p) mod q = " + widen(u.to_hex()));
        log_line(std::wstring(L"6. u == r ? ") + (u == g_signature.r ? L"да" : L"нет"));

        const bool valid = gost3410_94::verify(message, g_public_key, g_signature);
        set_status(valid ? L"Подпись ВЕРНА" : L"Подпись НЕДЕЙСТВИТЕЛЬНА");
    } catch (const std::exception& error) {
        show_error(hwnd, error, L"Ошибка проверки");
    }
    set_busy(hwnd, false);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        g_main_window = hwnd;
        create_controls(hwnd);
        show_page(0);
        return 0;

    case WM_APP + 1:  // окно уже показано — можно опрашивать датчики
        refresh_sensors(hwnd);
        return 0;

    case WM_APP_PROGRESS: {  // строка журнала из рабочего потока
        auto* text = reinterpret_cast<std::wstring*>(lparam);
        log_line(*text);
        delete text;
        return 0;
    }

    case WM_APP_DONE: {  // тепловой цикл завершён (или ошибка)
        auto* result = reinterpret_cast<UiResult*>(lparam);
        set_controls_enabled(true);
        if (result->error) {
            MessageBoxW(hwnd, result->text.c_str(), L"Аварийный останов",
                        MB_ICONERROR | MB_OK);
            set_status(L"Аварийный останов — см. сообщение");
        } else {
            if (result->target != 0) {
                SetWindowTextW(GetDlgItem(hwnd, result->target), result->text.c_str());
            }
            set_status(result->status.c_str());
        }
        delete result;
        return 0;
    }

    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_REFRESH: refresh_sensors(hwnd); break;
        case ID_KEYS: do_generate_keys(hwnd); break;
        case ID_RANDOM: do_random(hwnd); break;
        case ID_SIGN: do_sign(hwnd); break;
        case ID_VERIFY: do_verify(hwnd); break;
        case ID_BACK: show_page(g_page_index - 1); break;
        case ID_NEXT: show_page(g_page_index + 1); break;
        default: break;
        }
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        DeleteObject(g_font);
        DeleteObject(g_bold);
        DeleteObject(g_mono);
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = wnd_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    window_class.lpszClassName = L"ThermalTrngGost94Window";
    RegisterClassExW(&window_class);

    HWND hwnd = CreateWindowExW(
        0, window_class.lpszClassName, L"ThermalTRNG + ГОСТ Р 34.10-94",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 1160, 640,
        nullptr, nullptr, instance, nullptr);
    if (hwnd == nullptr) {
        return 1;
    }

    ShowWindow(hwnd, show_command);
    UpdateWindow(hwnd);
    PostMessageW(hwnd, WM_APP + 1, 0, 0);  // отложенный первый опрос датчиков

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}




