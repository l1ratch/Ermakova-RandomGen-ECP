// sender_receiver.cpp - Два окна: Отправитель и Получатель.
// По требованиям преподавателя: генерация ключей ГОСТ, хеш 34.11-94,
// тесты простоты/Кармайкла, атаки отправителя/получателя/MITM.
#include <windows.h>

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

struct SenderControls {
    HWND p, q, a, x, y;
    HWND message, hash, signature, log;
    HWND btn_gen, btn_sendkey, btn_sign, btn_tests, btn_attack_k, btn_gost;
} snd;

struct ReceiverControls {
    HWND y, message, hash, signature, z1, z2, u, status, log;
    HWND btn_hash, btn_verify, btn_attack_msg, btn_attack_mitm;
} rcv;

const int ID_S_P = 100, ID_S_Q = 101, ID_S_A = 102, ID_S_X = 103, ID_S_Y = 104;
const int ID_S_MSG = 110, ID_S_HASH = 111, ID_S_SIG = 112, ID_S_LOG = 113;
const int ID_S_GEN = 120, ID_S_SENDKEY = 121, ID_S_SIGN = 122, ID_S_TESTS = 123, ID_S_ATTK = 124;
const int ID_S_GOST = 125;

const int ID_R_Y = 200, ID_R_MSG = 201, ID_R_HASH = 202, ID_R_SIG = 203;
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

    make_label(hwnd, L"Сообщение:", 10, y + 222, 120, 20, 305);
    snd.message = make_edit(hwnd, 10, y + 248, 750, 80, ID_S_MSG, true, false);

    make_label(hwnd, L"H(M) = ГОСТ 34.11-94:", 10, y + 340, 240, 20, 306);
    snd.hash = make_edit(hwnd, 10, y + 366, 750, 42, ID_S_HASH, true, true);

    make_label(hwnd, L"Подпись (r, s):", 10, y + 420, 200, 20, 307);
    snd.signature = make_edit(hwnd, 10, y + 446, 750, 60, ID_S_SIG, true, true);

    snd.btn_gen = make_button(hwnd, L"Сгенерировать ключи", 10, y + 520, 240, 34, ID_S_GEN);
    snd.btn_sendkey = make_button(hwnd, L"Передать ключ", 260, y + 520, 160, 34, ID_S_SENDKEY);
    snd.btn_sign = make_button(hwnd, L"Подписать и отправить", 430, y + 520, 220, 34, ID_S_SIGN);
    snd.btn_tests = make_button(hwnd, L"Тесты: p, q, Кармайкл", 10, y + 560, 240, 34, ID_S_TESTS);
    snd.btn_attack_k = make_button(hwnd, L"Атака: повторить k", 260, y + 560, 240, 34, ID_S_ATTK);
    snd.btn_gost = make_button(hwnd, L"p, q, a по ГОСТ", 510, y + 560, 250, 34, ID_S_GOST);

    make_label(hwnd, L"Журнал:", 10, y + 606, 100, 20, 308);
    snd.log = make_edit(hwnd, 10, y + 632, 750, 100, ID_S_LOG, true, true);
}

// ------------------------------- окно получателя ------------------------

void build_receiver(HWND hwnd) {
    int y = 10;
    rcv.y = make_edit(hwnd, 100, y, 660, 42, ID_R_Y, true, true);
    make_label(hwnd, L"y (открытый):", 10, y + 6, 90, 20, 400);

    make_label(hwnd, L"Полученное сообщение:", 10, y + 54, 200, 20, 401);
    rcv.message = make_edit(hwnd, 10, y + 80, 750, 90, ID_R_MSG, true, false);

    make_label(hwnd, L"Вычисленный H(M):", 10, y + 182, 240, 20, 402);
    rcv.hash = make_edit(hwnd, 10, y + 208, 750, 42, ID_R_HASH, true, true);

    make_label(hwnd, L"Полученная подпись (r, s):", 10, y + 262, 260, 20, 403);
    rcv.signature = make_edit(hwnd, 10, y + 288, 750, 60, ID_R_SIG, true, false);

    make_label(hwnd, L"z1:", 10, y + 360, 40, 20, 404);
    rcv.z1 = make_edit(hwnd, 100, y + 360, 660, 30, ID_R_Z1, true, true);
    make_label(hwnd, L"z2:", 10, y + 396, 40, 20, 405);
    rcv.z2 = make_edit(hwnd, 100, y + 396, 660, 30, ID_R_Z2, true, true);
    make_label(hwnd, L"u:", 10, y + 432, 40, 20, 406);
    rcv.u = make_edit(hwnd, 100, y + 432, 660, 30, ID_R_U, true, true);

    rcv.status = make_label(hwnd, L"Статус: ожидание данных", 10, y + 474, 500, 22, ID_R_STATUS);

    rcv.btn_hash = make_button(hwnd, L"Вычислить хеш", 10, y + 510, 200, 34, ID_R_HASHBTN);
    rcv.btn_verify = make_button(hwnd, L"Проверить подпись", 220, y + 510, 220, 34, ID_R_VERIFY);
    rcv.btn_attack_msg = make_button(hwnd, L"Атака: изменить сообщение", 450, y + 510, 310, 34, ID_R_ATTMSG);
    rcv.btn_attack_mitm = make_button(hwnd, L"Атака MITM: подменить ключ", 10, y + 550, 300, 34, ID_R_ATTMITM);

    make_label(hwnd, L"Журнал:", 10, y + 594, 100, 20, 407);
    rcv.log = make_edit(hwnd, 10, y + 620, 750, 112, ID_R_LOG, true, true);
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
        set_text(rcv.status, L"Параметры и ключи сгенерированы по ГОСТ");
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

        ThermalTRNG rng;
        g_signature = gost3410_94::sign(g_message, g_keys.x, rng);
        g_have_signature = true;

        sender_log(L"2. k = " + widen(g_signature.k.to_hex()));
        sender_log(L"3. r = " + widen(g_signature.r.to_hex()));
        sender_log(L"4. s = " + widen(g_signature.s.to_hex()));

        set_text(snd.signature, L"r = " + widen(g_signature.r.to_hex()) + L"\r\ns = " +
                                    widen(g_signature.s.to_hex()));

        // "Передача" получателю.
        set_text(rcv.message, widen(g_message));
        set_text(rcv.signature, L"r = " + widen(g_signature.r.to_hex()) + L"\r\ns = " +
                                    widen(g_signature.s.to_hex()));
        set_text(rcv.hash, L"");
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
    const std::string message = narrow(control_text(rcv.message));
    if (message.empty()) {
        MessageBoxW(g_receiver, L"Нет сообщения.", L"Ошибка", MB_ICONWARNING);
        return;
    }
    const std::string digest = gost94::hash_hex(message);
    set_text(rcv.hash, widen(digest));

    if (!g_hash_hex.empty() && digest == g_hash_hex) {
        set_text(rcv.status, L"Хеш совпадает с переданным.");
        receiver_log(L"Хеш совпадает: сообщение не изменено.");
    } else {
        set_text(rcv.status, L"Хеш НЕ совпадает: сообщение изменено или не от этого отправителя.");
        receiver_log(L"Хеш НЕ совпадает: " + widen(digest) + L" != " + widen(g_hash_hex));
    }
}

void on_verify_signature() {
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
        set_text(rcv.status, valid ? L"Подпись ВЕРНА" : L"Подпись НЕДЕЙСТВИТЕЛЬНА");
        receiver_log(std::wstring(L"u == r ? ") + (valid ? L"да" : L"нет"));
    } catch (const std::exception& error) {
        MessageBoxW(g_receiver, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// ------------------------------- атаки ----------------------------------

// Атака отправителя: повтор k. По двум подписям с одним k вычисляем x.
void on_attack_repeat_k() {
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
        sender_log(L"r2 = " + widen(sig2.r.to_hex()));
        sender_log(L"Вычисленный x = " + widen(recovered.to_hex()));
        sender_log(std::wstring(L"Совпадает с настоящим x? ") +
                   (recovered == g_keys.x ? L"ДА - ключ раскрыт!" : L"нет"));
    } catch (const std::exception& error) {
        MessageBoxW(g_sender, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
}

// Атака получателя: изменение сообщения.
void on_attack_message() {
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
}

// Атака MITM: подмена публичного ключа.
void on_attack_mitm() {
    try {
        // Генерируем ключ атакующего и подменяем y у получателя.
        ThermalTRNG rng;
        const gost3410_94::KeyPair fake = gost3410_94::generate_keypair(rng);
        set_text(rcv.y, widen(fake.y.to_hex()));
        receiver_log(L"=== Атака MITM: подмена открытого ключа ===");
        receiver_log(L"y подменён на ключ атакующего. Проверка оригинальной подписи:");
        on_verify_signature();
    } catch (const std::exception& error) {
        MessageBoxW(g_receiver, widen(error.what()).c_str(), L"Ошибка", MB_ICONERROR);
    }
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
    const int height = 800;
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

