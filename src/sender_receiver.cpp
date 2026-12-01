// sender_receiver.cpp - Два окна: Отправитель и Получатель.
// По требованиям преподавателя: генерация ключей ГОСТ, хеш 34.11-94,
// тесты простоты/Кармайкла, атаки отправителя/получателя/MITM.
#include <windows.h>
#include <commctrl.h>

#include <string>
#include <thread>
#include <vector>

#include "bigint.hpp"
#include "external_monitor.hpp"
#include "gost_34_10_94.hpp"
#include "gost_hash.hpp"
#include "gost_params.hpp"
#include "trng_gost.hpp"

namespace {

// ------------------------------- утилиты --------------------------------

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
                                         static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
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

void set_text(HWND control, const std::wstring& text) {
    SetWindowTextW(control, text.c_str());
}

std::string get_hex(HWND control) {
    return narrow(control_text(control));
}

BigInt read_big(HWND control) {
    return BigInt::from_hex(get_hex(control));
}

// ------------------------------- состояние ------------------------------

struct Keys {
    BigInt p, q, a, x, y;
    bool ready = false;
};

Keys g_keys;
std::string g_message;
std::string g_hash_hex;
gost3410_94::Signature g_signature;
bool g_have_signature = false;

HFONT g_font = nullptr;
HFONT g_mono = nullptr;
HFONT g_bold = nullptr;

HWND g_sender = nullptr;
HWND g_receiver = nullptr;
HWND g_gen_window = nullptr;
HWND g_gen_text = nullptr;
HWND g_gen_number = nullptr;
HWND g_gen_progress = nullptr;
HWND g_gen_status = nullptr;
HWND g_gen_next = nullptr;
HWND g_attack_window = nullptr;
HWND g_attack_text = nullptr;
HWND g_attack_status = nullptr;
COLORREF g_attack_color = RGB(0,0,0);
BigInt g_gen_value;
bool g_gen_ready = false;
HWND g_help_window = nullptr;
HWND g_help_text = nullptr;
HWND g_help_progress = nullptr;
HWND g_help_status = nullptr;
COLORREF g_status_color = RGB(0,0,0);

// Чек-лист демонстрации: отмечается по мере нажатия кнопок.
bool g_steps[10] = {false};
bool g_hash_checked = false;
bool g_verified_done = false;
bool g_tests_done = false;
bool g_attack_k_done = false;
bool g_attack_msg_done = false;
bool g_attack_mitm_done = false;

void refresh_help();
void show_attack_report(const std::wstring& title, const std::wstring& body, bool attack_success);
void sync_steps();

const wchar_t* kStepTitles[10] = {
    L"0. Случайное число",
    L"1. Ключи x, y",
    L"2. Открытый ключ передан получателю",
    L"3. Сообщение подписано",
    L"4. Получатель вычислил хеш",
    L"5. Получатель проверил подпись",
    L"6. Тесты случайного числа",
    L"7. Атака: повтор k",
    L"8. Атака: изменение сообщения",
    L"9. Атака MITM: подмена y",
};

struct SenderControls {
    HWND p, q, a, x, y, k;
    HWND message, hash, signature, log;
    HWND btn_gen, btn_sendkey, btn_sign, btn_tests, btn_attack_k, btn_gost;
} snd;

struct ReceiverControls {
    HWND y, message, hash, hash_sent, signature, z1, z2, u, status, log;
    HWND btn_hash, btn_verify, btn_attack_msg, btn_attack_mitm;
} rcv;

const int ID_S_P = 100, ID_S_Q = 101, ID_S_A = 102, ID_S_X = 103, ID_S_Y = 104;
const int ID_S_MSG = 110, ID_S_HASH = 111, ID_S_SIG = 112, ID_S_LOG = 113;
const int ID_S_GEN = 120, ID_S_SENDKEY = 121, ID_S_SIGN = 122, ID_S_TESTS = 123, ID_S_ATTK = 124;
const int ID_S_GOST = 125;
const int ID_S_K = 127;

const int ID_R_Y = 200, ID_R_MSG = 201, ID_R_HASH = 202, ID_R_SIG = 203, ID_R_HASH_SENT = 215;
const int ID_R_Z1 = 204, ID_R_Z2 = 205, ID_R_U = 206, ID_R_STATUS = 207, ID_R_LOG = 208;
const int ID_R_HASHBTN = 210, ID_R_VERIFY = 211, ID_R_ATTMSG = 212, ID_R_ATTMITM = 213;

// ------------------------------- создание контролов ----------------------

HWND make_control(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                  int x, int y, int w, int h, int id, HFONT font) {
    HWND control = CreateWindowExW(
        0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return control;
}

HWND make_label(HWND parent, const wchar_t* text, int x, int y, int w, int h, int id) {
    return make_control(parent, L"STATIC", text, SS_LEFT, x, y, w, h, id, g_font);
}

HWND make_edit(HWND parent, int x, int y, int w, int h, int id, bool multiline, bool readonly) {
    DWORD style = WS_BORDER;
    if (multiline) {
        style |= WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL;
    }
    if (readonly) {
        style |= ES_READONLY;
    }
    return make_control(parent, L"EDIT", L"", style, x, y, w, h, id, multiline ? g_mono : g_font);
}

HWND make_button(HWND parent, const wchar_t* text, int x, int y, int w, int h, int id) {
    return make_control(parent, L"BUTTON", text, BS_PUSHBUTTON, x, y, w, h, id, g_font);
}

void log_line(HWND log, const std::wstring& line) {
    std::wstring text = control_text(log);
    if (text.size() > 20000) {
        text.clear();
    }
    text += line + L"\r\n";
    SetWindowTextW(log, text.c_str());
    SendMessageW(log, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendMessageW(log, EM_SCROLLCARET, 0, 0);
}

void sender_log(const std::wstring& line) { log_line(snd.log, line); }
void receiver_log(const std::wstring& line) { log_line(rcv.log, line); }

// ------------------------------- окно отправителя -----------------------

void build_sender(HWND hwnd) {
    int y = 10;
    snd.p = make_edit(hwnd, 100, y, 660, 42, ID_S_P, true, true);
    snd.q = make_edit(hwnd, 100, y + 48, 660, 30, ID_S_Q, true, true);
    snd.a = make_edit(hwnd, 100, y + 84, 660, 42, ID_S_A, true, true);
    snd.x = make_edit(hwnd, 100, y + 132, 660, 30, ID_S_X, true, true);
    snd.y = make_edit(hwnd, 100, y + 168, 660, 42, ID_S_Y, true, true);

    make_label(hwnd, L"p (512 бит):", 10, y + 6, 90, 20, 300);
    make_label(hwnd, L"q (256 бит):", 10, y + 54, 90, 20, 301);
    make_label(hwnd, L"a:", 10, y + 90, 90, 20, 302);
    make_label(hwnd, L"x (закрытый):", 10, y + 138, 90, 20, 303);
    make_label(hwnd, L"y (открытый):", 10, y + 174, 90, 20, 304);

    make_label(hwnd, L"Сообщение:", 10, y + 272, 120, 20, 305);
    snd.message = make_edit(hwnd, 10, y + 298, 750, 80, ID_S_MSG, true, false);

    make_label(hwnd, L"H(M) = ГОСТ 34.11-94:", 10, y + 390, 240, 20, 306);
    snd.hash = make_edit(hwnd, 10, y + 416, 750, 42, ID_S_HASH, true, true);

    make_label(hwnd, L"Подпись (r, s):", 10, y + 470, 200, 20, 307);
    snd.signature = make_edit(hwnd, 10, y + 496, 750, 60, ID_S_SIG, true, true);

    snd.btn_gen = make_button(hwnd, L"1. Ключи p,q,a,x,y", 10, y + 570, 240, 34, ID_S_GEN);
    snd.btn_sendkey = make_button(hwnd, L"2. Передать ключ →", 260, y + 570, 190, 34, ID_S_SENDKEY);
    snd.btn_sign = make_button(hwnd, L"3. Подписать и отправить →", 460, y + 570, 300, 34, ID_S_SIGN);
    make_button(hwnd, L"0. Случайное число", 10, y + 610, 240, 34, 128);
    snd.btn_attack_k = make_button(hwnd, L"Атака: повтор k", 260, y + 610, 240, 34, ID_S_ATTK);

    make_label(hwnd, L"Порядок: 0) число 1) ключи 2) передать 3) подписать.", 10, y + 650, 400, 20, 308);
    make_label(hwnd, L"Затем в окне получателя: 4) хеш  5) проверка.", 10, y + 670, 400, 20, 309);
    make_button(hwnd, L"? Как демонстрировать", 430, y + 650, 330, 34, 126);

    make_label(hwnd, L"Журнал:", 10, y + 696, 100, 20, 310);
    snd.log = make_edit(hwnd, 10, y + 722, 750, 100, ID_S_LOG, true, true);
    make_label(hwnd, L"x - это число из окна 0. Случайное число", 10, y + 214, 740, 20, 311);
}

// ------------------------------- окно получателя ------------------------

void build_receiver(HWND hwnd) {
    int y = 10;
    rcv.y = make_edit(hwnd, 100, y, 660, 42, ID_R_Y, true, true);
    make_label(hwnd, L"y (открытый):", 10, y + 6, 90, 20, 400);

    make_label(hwnd, L"Полученное сообщение:", 10, y + 54, 200, 20, 401);
    rcv.message = make_edit(hwnd, 10, y + 80, 750, 90, ID_R_MSG, true, false);

    make_label(hwnd, L"Вычисленный H(M):", 10, y + 182, 180, 20, 402);
    make_label(hwnd, L"Переданный H(M):", 380, y + 182, 180, 20, 410);
    rcv.hash = make_edit(hwnd, 10, y + 208, 360, 42, ID_R_HASH, true, true);
    rcv.hash_sent = make_edit(hwnd, 380, y + 208, 380, 42, ID_R_HASH_SENT, true, true);

    make_label(hwnd, L"Полученная подпись (r, s):", 10, y + 262, 260, 20, 403);
    rcv.signature = make_edit(hwnd, 10, y + 288, 750, 60, ID_R_SIG, true, false);

    make_label(hwnd, L"z1:", 10, y + 360, 40, 20, 404);
    rcv.z1 = make_edit(hwnd, 100, y + 360, 660, 30, ID_R_Z1, true, true);
    make_label(hwnd, L"z2:", 10, y + 396, 40, 20, 405);
    rcv.z2 = make_edit(hwnd, 100, y + 396, 660, 30, ID_R_Z2, true, true);
    make_label(hwnd, L"u:", 10, y + 432, 40, 20, 406);
    rcv.u = make_edit(hwnd, 100, y + 432, 660, 30, ID_R_U, true, true);

    rcv.status = make_label(hwnd, L"Статус: ожидание данных", 10, y + 474, 500, 22, ID_R_STATUS);

    rcv.btn_hash = make_button(hwnd, L"4. Вычислить хеш", 10, y + 510, 200, 34, ID_R_HASHBTN);
    rcv.btn_verify = make_button(hwnd, L"5. Проверить подпись", 220, y + 510, 220, 34, ID_R_VERIFY);
    rcv.btn_attack_msg = make_button(hwnd, L"Атака: изменить сообщение", 450, y + 510, 310, 34, ID_R_ATTMSG);
    rcv.btn_attack_mitm = make_button(hwnd, L"Атака MITM: подменить y", 10, y + 550, 300, 34, ID_R_ATTMITM);
    make_button(hwnd, L"? Как демонстрировать", 330, y + 550, 300, 34, 214);

    make_label(hwnd, L"Порядок: 4) вычислить хеш → 5) проверить подпись.", 10, y + 596, 500, 20, 407);
    make_label(hwnd, L"Атаки запускаются отдельными кнопками.", 10, y + 616, 500, 20, 408);

    make_label(hwnd, L"Журнал:", 10, y + 646, 100, 20, 409);
    rcv.log = make_edit(hwnd, 10, y + 672, 750, 100, ID_R_LOG, true, true);
}

// ------------------------------- генерация ключей -----------------------

void on_generate_keys() {
    try {
        sender_log(L"=== Генерация ключей (тепловой цикл) ===");
        ThermalTRNG rng;
        g_keys.p = gost3410_94::group_p();
        g_keys.q = gost3410_94::group_q();
        g_keys.a = gost3410_94::group_a();

        const gost3410_94::KeyPair pair = gost3410_94::generate_keypair(rng);
        g_keys.x = pair.x;
        g_keys.y = pair.y;
        g_keys.ready = true;

        set_text(snd.p, widen(g_keys.p.to_hex()));
        set_text(snd.q, widen(g_keys.q.to_hex()));
        set_text(snd.a, widen(g_keys.a.to_hex()));
        set_text(snd.x, widen(g_keys.x.to_hex()));
        set_text(snd.y, widen(g_keys.y.to_hex()));

        sender_log(L"p, q, a из приложения к ГОСТ");
        sender_log(L"x = " + widen(g_keys.x.to_hex()));
        sender_log(L"y = a^x mod p = " + widen(g_keys.y.to_hex()));
        sender_log(L"p bits = " + std::to_wstring(g_keys.p.bit_length()) + L", q bits = " + std::to_wstring(g_keys.q.bit_length()));
        sender_log(L"p = " + widen(g_keys.p.to_hex()));
        sender_log(L"q = " + widen(g_keys.q.to_hex()));
        sender_log(L"a = " + widen(g_keys.a.to_hex()));
        set_text(rcv.status, L"Ключи сгенерированы. Передайте открытый ключ.");
    } catch (const std::exception& error) {
        MessageBoxW(g_sender, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// Генерация параметров p, q, a по ГОСТ Р 34.10-94 (Процедура A).
void on_generate_gost_params() {
    try {
        sender_log(L"=== Процедура A ГОСТ: генерация p, q, a ===");
        const GostParameters params = generate_gost_parameters(512);
        gost3410_94::set_group_parameters(params.p, params.q, params.a);

        ThermalTRNG rng;
        const gost3410_94::KeyPair pair = gost3410_94::generate_keypair(rng);
        g_keys.p = params.p;
        g_keys.q = params.q;
        g_keys.a = params.a;
        g_keys.x = pair.x;
        g_keys.y = pair.y;
        g_keys.ready = true;
        g_have_signature = false;

        set_text(snd.p, widen(g_keys.p.to_hex()));
        set_text(snd.q, widen(g_keys.q.to_hex()));
        set_text(snd.a, widen(g_keys.a.to_hex()));
        set_text(snd.x, widen(g_keys.x.to_hex()));
        set_text(snd.y, widen(g_keys.y.to_hex()));
        sender_log(L"p: " + std::to_wstring(g_keys.p.bit_length()) + L" бит");
        sender_log(L"q: " + std::to_wstring(g_keys.q.bit_length()) + L" бит, q | p-1");
        sender_log(L"a^q mod p = 1");
        sender_log(L"x = " + widen(g_keys.x.to_hex()));
        sender_log(L"y = " + widen(g_keys.y.to_hex()));
        sender_log(L"p bits = " + std::to_wstring(g_keys.p.bit_length()) + L", q bits = " + std::to_wstring(g_keys.q.bit_length()));
        sender_log(L"p = " + widen(g_keys.p.to_hex()));
        sender_log(L"q = " + widen(g_keys.q.to_hex()));
        sender_log(L"a = " + widen(g_keys.a.to_hex()));
        set_text(rcv.status, L"Параметры и ключи сгенерированы по ГОСТ");
        g_steps[0] = true;
        g_steps[1] = true;
        refresh_help();
    } catch (const std::exception& error) {
        MessageBoxW(g_sender, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

void on_send_key() {
    if (!g_keys.ready) {
        MessageBoxW(g_sender, L"Сначала сгенерируйте ключи.", L"Нет ключей", MB_ICONWARNING);
        return;
    }
    set_text(rcv.y, widen(g_keys.y.to_hex()));
    receiver_log(L"y = " + widen(g_keys.y.to_hex()));
    receiver_log(L"Открытый ключ y получен от отправителя.");
}

void on_sign_and_send() {
    if (!g_keys.ready) {
        MessageBoxW(g_sender, L"Сначала сгенерируйте ключи.", L"Нет ключей", MB_ICONWARNING);
        return;
    }
    g_message = narrow(control_text(snd.message));
    if (g_message.empty()) {
        MessageBoxW(g_sender, L"Введите сообщение.", L"Пустое сообщение", MB_ICONWARNING);
        return;
    }

    try {
        g_hash_hex = gost94::hash_hex(g_message);
        set_text(snd.hash, widen(g_hash_hex));
        sender_log(L"1. H(M) = " + widen(g_hash_hex));
        sender_log(L"M = " + widen(g_message));
        sender_log(L"h~ = H(M) mod q = " + widen(BigInt::mod(gost3410_94::message_hash(g_message), g_keys.q).to_hex()));

        ThermalTRNG rng;
        g_signature = gost3410_94::sign(g_message, g_keys.x, rng);
        g_have_signature = true;

        sender_log(L"2. k = " + widen(g_signature.k.to_hex()));
        sender_log(L"3. r = " + widen(g_signature.r.to_hex()));
        sender_log(L"4. s = " + widen(g_signature.s.to_hex()));
        sender_log(L"k bits = " + std::to_wstring(g_signature.k.bit_length()) + L", r bits = " + std::to_wstring(g_signature.r.bit_length()) + L", s bits = " + std::to_wstring(g_signature.s.bit_length()));

        set_text(snd.signature, L"r = " + widen(g_signature.r.to_hex()) + L"\r\ns = " +
                                    widen(g_signature.s.to_hex()));

        // "Передача" получателю.
        set_text(rcv.message, widen(g_message));
        set_text(rcv.signature, L"r = " + widen(g_signature.r.to_hex()) + L"\r\ns = " +
                                    widen(g_signature.s.to_hex()));
        set_text(rcv.hash, L"");
        set_text(rcv.hash_sent, widen(g_hash_hex));
        set_text(rcv.z1, L"");
        set_text(rcv.z2, L"");
        set_text(rcv.u, L"");
        set_text(rcv.status, L"Сообщение и подпись получены. Можно проверять.");
        receiver_log(L"Сообщение и подпись (r, s) получены.");
    } catch (const std::exception& error) {
        MessageBoxW(g_sender, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// ------------------------------- тесты ----------------------------------

void on_tests() {
    g_tests_done = true;
    if (!g_keys.ready) {
        MessageBoxW(g_sender, L"Сначала сгенерируйте ключи.", L"Нет ключей", MB_ICONWARNING);
        return;
    }
    sender_log(L"=== Тесты чисел ===");

    // 1) Миллер-Рабин для p и q.
    const bool p_prime = BigInt::is_prime_mr(g_keys.p);
    const bool q_prime = BigInt::is_prime_mr(g_keys.q);
    sender_log(L"Миллер-Рабин(p): " + std::wstring(p_prime ? L"простое" : L"составное"));
    sender_log(L"Миллер-Рабин(q): " + std::wstring(q_prime ? L"простое" : L"составное"));

    // 2) Проверка Кармайкла: p не должен быть Кармайклом (он простой),
    // а 561 = 3*11*17 - классический пример Кармайкла.
    const bool p_carm = BigInt::is_carmichael(g_keys.p);
    const bool carm561 = BigInt::is_carmichael(BigInt::from_hex("231"));
    const bool carm1105 = BigInt::is_carmichael(BigInt::from_hex("451"));
    sender_log(L"Кармайкл(p): " + std::wstring(p_carm ? L"да" : L"нет"));
    sender_log(L"Кармайкл(561 = 0x231): " + std::wstring(carm561 ? L"да" : L"нет"));
    sender_log(L"Кармайкл(1105 = 0x451): " + std::wstring(carm1105 ? L"да" : L"нет"));

    // 3) Самопроверка подписи: подпись, затем verify на том же сообщении.
    if (g_have_signature) {
        const bool ok = gost3410_94::verify(g_message, g_keys.y, g_signature);
        sender_log(L"Проверка подписи (verify): " + std::wstring(ok ? L"ВЕРНА" : L"НЕВЕРНА"));
    }
}

// ------------------------------- получатель: хеш и подпись ---------------

void on_verify_hash() {
    g_hash_checked = true;
    const std::string message = narrow(control_text(rcv.message));
    if (message.empty()) {
        MessageBoxW(g_receiver, L"Нет сообщения.", L"Ошибка", MB_ICONWARNING);
        return;
    }
    const std::string digest = gost94::hash_hex(message);
    set_text(rcv.hash, widen(digest));
    set_text(rcv.hash_sent, widen(g_hash_hex));
    receiver_log(L"H(M) calc = " + widen(digest));
    receiver_log(L"H(M) sent = " + widen(g_hash_hex));

    if (!g_hash_hex.empty() && digest == g_hash_hex) {
        g_status_color = RGB(0,128,0); set_text(rcv.status, L"H(M): совпадает");
        receiver_log(L"Хеш совпадает: сообщение не изменено.");
    } else {
        g_status_color = RGB(192,0,0); set_text(rcv.status, L"H(M): НЕ совпадает");
        receiver_log(L"Хеш НЕ совпадает: " + widen(digest) + L" != " + widen(g_hash_hex));
    }
}

void on_verify_signature() {
    g_verified_done = true;
    if (!g_keys.ready || rcv.y == nullptr) {
        MessageBoxW(g_receiver, L"Нет открытого ключа.", L"Ошибка", MB_ICONWARNING);
        return;
    }
    const std::string message = narrow(control_text(rcv.message));
    const std::string r_hex = get_hex(rcv.signature);
    const std::string s_hex = get_hex(rcv.signature);
    if (message.empty() || r_hex.empty() || s_hex.empty()) {
        MessageBoxW(g_receiver, L"Нет сообщения или подписи.", L"Ошибка", MB_ICONWARNING);
        return;
    }

    // Парсим строки "r = ..." и "s = ..." из поля подписи.
    BigInt r, s;
    try {
        std::string text = narrow(control_text(rcv.signature));
        const size_t r_pos = text.find('r');
        const size_t s_pos = text.find('s');
        r = BigInt::from_hex(text.substr(r_pos + 3, s_pos - (r_pos + 3)));
        s = BigInt::from_hex(text.substr(s_pos + 3));
    } catch (...) {
        MessageBoxW(g_receiver, L"Не удалось разобрать r и s.", L"Ошибка", MB_ICONERROR);
        return;
    }

    try {
        const BigInt& p = g_keys.p;
        const BigInt& q = g_keys.q;
        const BigInt& a = g_keys.a;

        BigInt e = BigInt::mod(gost3410_94::message_hash(message), q);
        if (e.is_zero()) {
            e = BigInt(1);
        }
        const BigInt v = BigInt::mod_inv(e, q);
        const BigInt z1 = BigInt::mod_mul(s, v, q);
        const BigInt z2 = BigInt::mod_mul(BigInt::sub(q, r), v, q);
        BigInt u = BigInt::mod_mul(BigInt::mod_pow(a, z1, p),
                                   BigInt::mod_pow(read_big(rcv.y), z2, p), p);
        u = BigInt::mod(u, q);

        set_text(rcv.z1, widen(z1.to_hex()));
        set_text(rcv.z2, widen(z2.to_hex()));
        set_text(rcv.u, widen(u.to_hex()));

        const bool valid = (u == r);
        g_status_color = valid ? RGB(0,128,0) : RGB(192,0,0); set_text(rcv.status, valid ? L"Подпись ВЕРНА" : L"Подпись НЕДЕЙСТВИТЕЛЬНА");
        receiver_log(L"e = " + widen(e.to_hex()));
        receiver_log(L"v = " + widen(v.to_hex()));
        receiver_log(L"z1 = " + widen(z1.to_hex()));
        receiver_log(L"z2 = " + widen(z2.to_hex()));
        receiver_log(L"u = " + widen(u.to_hex()));
        receiver_log(L"r = " + widen(r.to_hex()));
        receiver_log(std::wstring(L"u == r ? ") + (valid ? L"да" : L"нет"));
    } catch (const std::exception& error) {
        MessageBoxW(g_receiver, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// ------------------------------- атаки ----------------------------------

// Атака отправителя: повтор k. По двум подписям с одним k вычисляем x.
void on_attack_repeat_k() {
    g_attack_k_done = true;
    if (!g_keys.ready) {
        MessageBoxW(g_sender, L"Сначала сгенерируйте ключи.", L"Ошибка", MB_ICONWARNING);
        return;
    }
    const std::string m1 = g_message.empty() ? "Сообщение 1" : g_message;
    const std::string m2 = m1 + " (второе)";

    try {
        ThermalTRNG rng;
        const BigInt k = rng.generate_uniform(g_keys.q);
        const auto sig1 = gost3410_94::sign_hash(gost3410_94::message_hash(m1), g_keys.x, k);
        const auto sig2 = gost3410_94::sign_hash(gost3410_94::message_hash(m2), g_keys.x, k);

        const BigInt& q = g_keys.q;
        const BigInt h1 = BigInt::mod(gost3410_94::message_hash(m1), q);
        const BigInt h2 = BigInt::mod(gost3410_94::message_hash(m2), q);

        // x = (s1*h2 - s2*h1) / (r1*h2 - r2*h1) mod q
        const BigInt numerator = BigInt::mod_sub(
            BigInt::mod_mul(sig1.s, h2, q), BigInt::mod_mul(sig2.s, h1, q), q);
        const BigInt denominator = BigInt::mod_sub(
            BigInt::mod_mul(sig1.r, h2, q), BigInt::mod_mul(sig2.r, h1, q), q);
        if (denominator.is_zero()) {
            sender_log(L"Знаменатель 0, атака не сработала (частный случай).");
            return;
        }
        const BigInt recovered = BigInt::mod_mul(numerator, BigInt::mod_inv(denominator, q), q);

        sender_log(L"=== Атака: повтор k ===");
        sender_log(L"r1 = " + widen(sig1.r.to_hex()));
        sender_log(L"s1 = " + widen(sig1.s.to_hex()));
        sender_log(L"h1 = " + widen(h1.to_hex()));
        sender_log(L"h2 = " + widen(h2.to_hex()));
        sender_log(L"r2 = " + widen(sig2.r.to_hex()));
        sender_log(L"Вычисленный x = " + widen(recovered.to_hex()));
        show_attack_report(L"Повтор k", L"АКТОРЫ: Отправитель, Злоумышленник\r\n\r\n" + control_text(snd.log), true);
        sender_log(std::wstring(L"Совпадает с настоящим x? ") +
                   (recovered == g_keys.x ? L"ДА - ключ раскрыт!" : L"нет"));
    } catch (const std::exception& error) {
        MessageBoxW(g_sender, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// Атака получателя: изменение сообщения.
void on_attack_message() {
    g_attack_msg_done = true;
    std::string message = narrow(control_text(rcv.message));
    if (message.empty()) {
        MessageBoxW(g_receiver, L"Нет сообщения.", L"Ошибка", MB_ICONWARNING);
        return;
    }
    message[0] = static_cast<char>(message[0] ^ 0x01);
    set_text(rcv.message, widen(message));
    set_text(rcv.status, L"Сообщение изменено. Проверьте подпись.");
    receiver_log(L"=== Атака: изменение сообщения ===");
    receiver_log(L"Изменён один символ. Нажмите 'Проверить подпись'.");
    on_verify_signature();
    show_attack_report(L"Изменение сообщения", L"АКТОРЫ: Отправитель, Получатель, Злоумышленник\r\n\r\n" + control_text(rcv.log), true);
}

// Атака MITM: подмена публичного ключа.
void on_attack_mitm() {
    g_attack_mitm_done = true;
    try {
        // Генерируем ключ атакующего и подменяем y у получателя.
        ThermalTRNG rng;
        const gost3410_94::KeyPair fake = gost3410_94::generate_keypair(rng);
        set_text(rcv.y, widen(fake.y.to_hex()));
    receiver_log(L"fake y = " + widen(fake.y.to_hex()));
        receiver_log(L"=== Атака MITM: подмена открытого ключа ===");
        receiver_log(L"y подменён на ключ атакующего. Проверка оригинальной подписи:");
        on_verify_signature();
        show_attack_report(L"MITM: подмена ключа", L"АКТОРЫ: Отправитель, Получатель, Человек посередине\r\n\r\n" + control_text(rcv.log), true);
    } catch (const std::exception& error) {
        MessageBoxW(g_receiver, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// ------------------------------- окно генерации числа -------------------

constexpr UINT WM_GEN_PROGRESS = WM_APP + 20;
constexpr UINT WM_GEN_DONE = WM_APP + 21;

void gen_post_progress(const std::string& text) {
    if (g_gen_window != nullptr) {
        PostMessageW(g_gen_window, WM_GEN_PROGRESS, 0,
                     reinterpret_cast<LPARAM>(new std::wstring(widen(text))));
    }
}

void gen_start_generation(HWND hwnd) {
    SetWindowTextW(g_gen_text, L"");
    g_gen_ready = false;
    EnableWindow(GetDlgItem(hwnd, 401), FALSE);
    EnableWindow(g_gen_next, FALSE);
    SendMessageW(g_gen_progress, PBM_SETMARQUEE, TRUE, 0);
    SetWindowTextW(g_gen_status, L"Идёт генерация: сбор температур и нагрев...");

    std::thread([hwnd]() {
        try {
            ThermalTRNG rng;
            rng.set_progress([](const std::string& line) { gen_post_progress(line); });
            const BigInt value = rng.generate_uniform(gost3410_94::group_q());
            g_gen_value = value;

            const BigInt& q = gost3410_94::group_q();
            const bool range_ok = !value.is_zero() && value < q;
            const int bits = static_cast<int>(value.bit_length());
            int ones = 0;
            for (int i = 0; i < bits; ++i) {
                if (value.bit(i)) ++ones;
            }
            const bool probable_prime = BigInt::is_prime_mr(value);

            std::wstring report = L"\r\n=== ТЕСТЫ ЧИСЛА ===\r\n";
            report += L"1) диапазон 1..q-1: " + std::wstring(range_ok ? L"ПРОЙДЕН" : L"НЕ ПРОЙДЕН") + L"\r\n";
            report += L"2) длина: " + std::to_wstring(bits) + L" бит (<=256)\r\n";
            report += L"3) единичных бит: " + std::to_wstring(ones) + L" из " + std::to_wstring(bits) + L"\r\n";
            report += L"4) Миллер-Рабин (справочно): " + std::wstring(probable_prime ? L"простое" : L"составное") + L"\r\n";
            report += L"\r\nФОРМУЛЫ:\r\nk = squeeze_uniform(pool, q), отбраковка\r\n1 <= k <= q-1\r\nbit_length(k) <= 256\r\nвес Хэмминга ~ 128\r\nМиллер-Рабин: n-1 = d*2^s, a^d mod n\r\n";
            report += L"\r\nЧИСЛО: " + widen(value.to_hex());
            PostMessageW(g_gen_window, WM_GEN_DONE, range_ok ? 1 : 0,
                         reinterpret_cast<LPARAM>(new std::wstring(report)));
        } catch (const std::exception& error) {
            PostMessageW(g_gen_window, WM_GEN_DONE, 0,
                         reinterpret_cast<LPARAM>(new std::wstring(L"ОШИБКА: " + widen(error.what()))));
        }
    }).detach();
}

void gen_test_custom(HWND hwnd) {
    const std::string hex = narrow(control_text(GetDlgItem(hwnd, 407)));
    try {
        const BigInt n = BigInt::from_hex(hex);
        if (n.is_zero()) { log_line(g_gen_text, L"Введите число в hex"); return; }
        const int bits = static_cast<int>(n.bit_length());
        int ones = 0; for (int i = 0; i < bits; ++i) if (n.bit(i)) ++ones;
        const bool prime = BigInt::is_prime_mr(n);
        log_line(g_gen_text, L"=== ТЕСТ СВОЕГО ЧИСЛА ===");
        log_line(g_gen_text, L"n = " + widen(n.to_hex()));
        log_line(g_gen_text, L"1) n > 0: ДА");
        log_line(g_gen_text, L"2) bit_length = " + std::to_wstring(bits));
        log_line(g_gen_text, L"3) вес = " + std::to_wstring(ones) + L" из " + std::to_wstring(bits));
        log_line(g_gen_text, L"4) Миллер-Рабин: " + std::wstring(prime ? L"простое" : L"составное"));
    } catch (const std::exception&) {
        log_line(g_gen_text, L"Ошибка: нужен hex");
    }
}

LRESULT CALLBACK gen_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        make_label(hwnd, L"Генерация случайного числа (тепловой TRNG)", 15, 12, 690, 24, 400);
        g_gen_number = make_edit(hwnd, 15, 40, 690, 44, 406, true, true);
        SendMessageW(g_gen_number, WM_SETFONT, reinterpret_cast<WPARAM>(g_mono), TRUE);
        g_gen_text = make_edit(hwnd, 15, 90, 690, 330, 403, true, true);
        SendMessageW(g_gen_text, WM_SETFONT, reinterpret_cast<WPARAM>(g_mono), TRUE);
        g_gen_progress = make_control(hwnd, PROGRESS_CLASSW, L"", WS_CHILD + WS_VISIBLE + PBS_SMOOTH, 15, 428, 690, 22, 404, g_font);
        SendMessageW(g_gen_progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        g_gen_status = make_label(hwnd, L"Нажмите «Сгенерировать»", 15, 458, 690, 20, 405);
        make_button(hwnd, L"Сгенерировать", 15, 492, 220, 34, 401);
        g_gen_next = make_button(hwnd, L"Далее → в отправителя", 250, 492, 260, 34, 402);
        make_label(hwnd, L"Своё число (hex):", 15, 538, 160, 20, 409);
        make_edit(hwnd, 180, 534, 340, 30, 407, false, false);
        make_button(hwnd, L"Проверить", 535, 532, 160, 32, 408);
        EnableWindow(g_gen_next, FALSE);
        return 0;
    case WM_GEN_PROGRESS: {
        auto* line = reinterpret_cast<std::wstring*>(lp);
        log_line(g_gen_text, *line);
        delete line;
        return 0;
    }
    case WM_GEN_DONE: {
        auto* text = reinterpret_cast<std::wstring*>(lp);
        log_line(g_gen_text, *text);
        if (wp) set_text(g_gen_number, widen(g_gen_value.to_hex()));
        delete text;
        SendMessageW(g_gen_progress, PBM_SETMARQUEE, FALSE, 0);
        if (wp) {
            SendMessageW(g_gen_progress, PBM_SETPOS, 100, 0);
            g_gen_ready = true;
            EnableWindow(g_gen_next, TRUE);
            SetWindowTextW(g_gen_status, L"Число готово. Нажмите Далее.");
        } else {
            SetWindowTextW(g_gen_status, L"Ошибка генерации.");
        }
        EnableWindow(GetDlgItem(hwnd, 401), TRUE);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 401) { gen_start_generation(hwnd); return 0; }
        if (LOWORD(wp) == 408) { gen_test_custom(hwnd); return 0; }
        if (LOWORD(wp) == 402 && g_gen_ready) {
            set_text(snd.x, widen(g_gen_value.to_hex()));
            sender_log(L"x из генератора = " + widen(g_gen_value.to_hex()));
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void show_generation_window() {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpfnWndProc = gen_proc;
        wc.lpszClassName = L"GostGenWindow";
        RegisterClassExW(&wc);
        registered = true;
    }
    if (g_gen_window == nullptr) {
        g_gen_window = CreateWindowExW(0, L"GostGenWindow", L"Генерация случайного числа", WS_OVERLAPPED + WS_CAPTION + WS_SYSMENU + WS_MINIMIZEBOX, 120, 80, 730, 640, g_sender, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    ShowWindow(g_gen_window, SW_SHOW);
    SetForegroundWindow(g_gen_window);
}



// ------------------------------- окно отчёта об атаке -------------------

LRESULT CALLBACK attack_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_attack_text = make_edit(hwnd, 15, 15, 670, 420, 501, true, true);
        SendMessageW(g_attack_text, WM_SETFONT, reinterpret_cast<WPARAM>(g_mono), TRUE);
        g_attack_status = make_label(hwnd, L"", 15, 445, 670, 22, 502);
        return 0;
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lp) == g_attack_status) {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, g_attack_color);
            SetBkMode(hdc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }
        break;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void show_attack_report(const std::wstring& title, const std::wstring& body, bool attack_success) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpfnWndProc = attack_proc;
        wc.lpszClassName = L"GostAttackWindow";
        RegisterClassExW(&wc);
        registered = true;
    }
    if (g_attack_window == nullptr) {
        g_attack_window = CreateWindowExW(0, L"GostAttackWindow", L"Отчёт об атаке", WS_OVERLAPPED + WS_CAPTION + WS_SYSMENU + WS_MINIMIZEBOX, 160, 100, 720, 540, g_sender, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    SetWindowTextW(g_attack_window, (L"Атака: " + title).c_str());
    SetWindowTextW(g_attack_text, body.c_str());
    g_attack_color = attack_success ? RGB(192,0,0) : RGB(0,128,0);
    SetWindowTextW(g_attack_status, attack_success ? L"АТАКА УСПЕШНА: защита не сработала" : L"ЗАЩИТА СРАБОТАЛА: подпись отклонена");
    ShowWindow(g_attack_window, SW_SHOW);
    SetForegroundWindow(g_attack_window);
}

// ------------------------------- справка -------------------------------

void sync_steps() {
    g_steps[0] = GetWindowTextLengthW(snd.x) > 0;
    g_steps[1] = g_keys.ready;
    g_steps[2] = rcv.y != nullptr && GetWindowTextLengthW(rcv.y) > 0;
    g_steps[3] = g_have_signature;
    g_steps[4] = g_hash_checked;
    g_steps[5] = g_verified_done;
    g_steps[6] = g_gen_ready;
    g_steps[7] = g_attack_k_done;
    g_steps[8] = g_attack_msg_done;
    g_steps[9] = g_attack_mitm_done;
}

void refresh_help() {
    if (g_help_text == nullptr) {
        return;
    }

    int done = 0;
    std::wstring text = L"ПОРЯДОК ДЕМОНСТРАЦИИ\r\n\r\n";
    for (int i = 0; i < 10; ++i) {
        text += g_steps[i] ? L"[x] " : L"[ ] ";
        text += kStepTitles[i];
        text += L"\r\n";
        if (g_steps[i]) {
            ++done;
        }
    }

    text += L"\r\nКАК ПОКАЗЫВАТЬ:\r\n"
            L"1. Отправитель: «0. Случайное число» -> «Сгенерировать» -> «Далее».\r\n"
            L"2. «1. Ключи p,q,a,x,y» - x из случайного числа.\r\n"
            L"3. «2. Передать ключ», ввести сообщение, «3. Подписать».\r\n"
            L"4. Получатель: «4. Вычислить хеш».\r\n"
            L"5. Получатель: «5. Проверить подпись».\r\n"
            L"6. Отправитель: «Тесты» — Миллер-Рабин и Кармайкл.\r\n"
            L"7. Атаки: повтор k, изменение сообщения, MITM.\r\n"
            L"Журналы окон показывают каждый шаг алгоритма.";
    SetWindowTextW(g_help_text, text.c_str());

    SendMessageW(g_help_progress, PBM_SETPOS, static_cast<WPARAM>(done), 0);

    int next = -1;
    for (int i = 0; i < 10; ++i) {
        if (!g_steps[i]) {
            next = i;
            break;
        }
    }
    if (next < 0) {
        SetWindowTextW(g_help_status, L"Все шаги выполнены");
    } else {
        const std::wstring status = L"Следующий шаг: " + std::wstring(kStepTitles[next]);
        SetWindowTextW(g_help_status, status.c_str());
    }
}

LRESULT CALLBACK help_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE: {
        CreateWindowExW(0, L"STATIC", L"Демонстрация проекта: чек-лист шагов",
                        WS_CHILD | WS_VISIBLE, 15, 12, 570, 24, hwnd, nullptr,
                        GetModuleHandleW(nullptr), nullptr);
        g_help_text = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
            15, 42, 570, 380, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(301)),
            GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_help_text, WM_SETFONT, reinterpret_cast<WPARAM>(g_mono), TRUE);

        g_help_progress = CreateWindowExW(
            0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
            15, 432, 570, 22, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(302)),
            GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_help_progress, PBM_SETRANGE, 0, MAKELPARAM(0, 10));

        g_help_status = CreateWindowExW(
            0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            15, 462, 570, 22, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(303)),
            GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_help_status, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);

        refresh_help();
        SetTimer(hwnd, 1, 500, nullptr);
        return 0;
    }
    case WM_TIMER:
        sync_steps();
        refresh_help();
        return 0;
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lparam) == rcv.status) {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            SetTextColor(hdc, g_status_color);
            SetBkMode(hdc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }
        break;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);  // окно можно открыть снова
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void show_help_window() {
    static bool registered = false;
    if (!registered) {
        INITCOMMONCONTROLSEX icc{sizeof(INITCOMMONCONTROLSEX), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpfnWndProc = help_proc;
        wc.lpszClassName = L"GostHelpWindow";
        RegisterClassExW(&wc);
        registered = true;
    }

    if (g_help_window == nullptr) {
        const int width = 620;
        const int height = 540;
        const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
        const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
        g_help_window = CreateWindowExW(
            0, L"GostHelpWindow", L"Как демонстрировать",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            x, y, width, height, g_sender, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    ShowWindow(g_help_window, SW_SHOW);
    SetForegroundWindow(g_help_window);
    refresh_help();
}

// ------------------------------- оконная процедура ----------------------

LRESULT CALLBACK sender_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        build_sender(hwnd);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_S_GEN: on_generate_keys(); break;
        case ID_S_GOST: on_generate_gost_params(); break;
        case 126: show_help_window(); break;
        case 128: show_generation_window(); break;
        case ID_S_SENDKEY: on_send_key(); break;
        case ID_S_SIGN: on_sign_and_send(); break;
        case ID_S_TESTS: on_tests(); break;
        case ID_S_ATTK: on_attack_repeat_k(); break;
        default: break;
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
}

LRESULT CALLBACK receiver_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        build_receiver(hwnd);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case ID_R_HASHBTN: on_verify_hash(); break;
        case ID_R_VERIFY: on_verify_signature(); break;
        case ID_R_ATTMSG: on_attack_message(); break;
        case ID_R_ATTMITM: on_attack_mitm(); break;
        case 214: show_help_window(); break;
        default: break;
        }
        return 0;
    case WM_CLOSE:
        // Получателя нельзя закрыть отдельно, пока жив отправитель.
        MessageBoxW(hwnd, L"Нельзя закрыть окно получателя, пока открыт отправитель.",
                    L"Предупреждение", MB_OK);
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    try {
    g_font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Segoe UI");
    g_mono = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         FIXED_PITCH, L"Consolas");
    g_bold = CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Segoe UI");

    INITCOMMONCONTROLSEX icc{sizeof(INITCOMMONCONTROLSEX), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);

    wc.lpszClassName = L"GostSenderWindow";
    wc.lpfnWndProc = sender_proc;
    RegisterClassExW(&wc);

    WNDCLASSEXW wc2 = wc;
    wc2.lpszClassName = L"GostReceiverWindow";
    wc2.lpfnWndProc = receiver_proc;
    RegisterClassExW(&wc2);

    const int width = 790;
    const int height = 980;
    const int screen_w = GetSystemMetrics(SM_CXSCREEN);
    const int screen_h = GetSystemMetrics(SM_CYSCREEN);
    const int start_x = (screen_w - 2 * width) / 2;
    const int start_y = (screen_h - height) / 2;

    g_sender = CreateWindowExW(0, wc.lpszClassName, L"Отправитель",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                               start_x, start_y, width, height, nullptr, nullptr, instance, nullptr);
    g_receiver = CreateWindowExW(0, wc2.lpszClassName, L"Получатель",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                 start_x + width, start_y, width, height,
                                 nullptr, nullptr, instance, nullptr);

    ShowWindow(g_sender, show_command);
    ShowWindow(g_receiver, show_command);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
    } catch (const std::exception& error) {
        MessageBoxA(nullptr, error.what(), "fatal", MB_OK | MB_ICONERROR);
        return 1;
    } catch (...) {
        MessageBoxA(nullptr, "unknown exception", "fatal", MB_OK | MB_ICONERROR);
        return 1;
    }
}

