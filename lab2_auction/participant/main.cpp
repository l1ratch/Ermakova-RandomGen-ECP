// auction_participant.cpp - окно участника торгов (УТ).
//
// Запускается несколько раз с разными --id/--bind, поэтому у каждого
// участника свой IP. Использует lab1: случайное число из теплового TRNG,
// ключи и подпись ГОСТ Р 34.10-94, хеш ГОСТ Р 34.11-94.
#include <winsock2.h>
#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../shared/ffs_lab.hpp"
#include "../shared/gost_lab.hpp"
#include "../shared/json_lite.hpp"
#include "../shared/net_win.hpp"
#include "../shared/rng_fast.hpp"
#include "../shared/rsa_lab.hpp"
#include "../shared/ui_win.hpp"
#include "gost_34_10_94.hpp"

using namespace auction;
using auction::ui::append_log;
using auction::ui::make_button;
using auction::ui::make_check;
using auction::ui::make_edit;
using auction::ui::make_label;
using auction::ui::set_text;
using auction::ui::widen;

namespace {

constexpr int ID_STATUS = 100;
constexpr int ID_ID = 101;
constexpr int ID_BIND = 102;
constexpr int ID_SERVER = 103;
constexpr int ID_CONNECT = 104;
constexpr int ID_DISCONNECT = 105;
constexpr int ID_DEVICE_COMBO = 106;
constexpr int ID_KEYS = 111;
constexpr int ID_X = 112;
constexpr int ID_Y = 113;
constexpr int ID_REGISTER = 120;
constexpr int ID_SABOTAGE = 121;
constexpr int ID_AUTHSTATE = 122;
constexpr int ID_BID = 130;
constexpr int ID_SEND = 131;
constexpr int ID_ATTACK2 = 132;
constexpr int ID_BIDINFO = 133;
constexpr int ID_VERIFY = 140;
constexpr int ID_RESULT = 141;
constexpr int ID_INTRUDER = 142;
constexpr int ID_LOG = 150;

constexpr UINT WM_NET_LINE = WM_APP + 1;

HWND g_window = nullptr;
HWND g_status = nullptr;
HWND g_next_label = nullptr;
HWND g_device_combo = nullptr;
HWND g_id_edit = nullptr;
HWND g_bind_edit = nullptr;
HWND g_server_edit = nullptr;
HWND g_x_edit = nullptr;
HWND g_y_edit = nullptr;
HWND g_auth_label = nullptr;
HWND g_bid_edit = nullptr;
HWND g_bid_info = nullptr;
HWND g_result_edit = nullptr;
HWND g_log_edit = nullptr;
HFONT g_font = nullptr;
HFONT g_mono = nullptr;
HFONT g_bold = nullptr;

TcpSocket g_socket;
std::thread g_recv_thread;
bool g_connected = false;
bool g_auto_connect = false;
std::string g_id = "P1";
std::string g_bind = "127.0.0.3";
std::string g_host = "127.0.0.1";
int g_port = 5050;

BigInt g_e;
BigInt g_n;
BigInt g_v_ot;
BigInt g_y_ot;
bool g_params_ready = false;

BigInt g_x;
BigInt g_y;
bool g_keys_ready = false;
bool g_seed_ready = false;
FastRng g_rng;

BigInt g_ffs_s;
BigInt g_ffs_v;
bool g_ffs_ready = false;

int g_fwd_round = 0;
BigInt g_fwd_r;
int g_rev_round = 0;
BigInt g_rev_x;
int g_rev_bit = 0;
bool g_rev_pending = false;

bool g_auth_ok = false;
bool g_bid_sent = false;
std::string g_phase = "none";

struct RegistryEntry {
    BigInt y;
    BigInt f;
    std::string r;
    std::string s;
};
std::map<std::string, RegistryEntry> g_registry;
std::map<std::string, BigInt> g_published;
std::string g_winner;
Json g_results_done;
bool g_have_results = false;

BigInt g_prepared_f;
GostSignatureHex g_prepared_sig;
bool g_prepared_ready = false;

void update_controls() {
    if (!g_window) {
        return;
    }
    const bool connected = g_socket.valid();
    EnableWindow(GetDlgItem(g_window, ID_CONNECT), !connected);
    EnableWindow(GetDlgItem(g_window, ID_DISCONNECT), connected);
    EnableWindow(GetDlgItem(g_window, ID_ID), !connected);
    EnableWindow(GetDlgItem(g_window, ID_BIND), !connected);
    EnableWindow(GetDlgItem(g_window, ID_SERVER), !connected);
    EnableWindow(g_device_combo, !connected);

    EnableWindow(GetDlgItem(g_window, ID_KEYS),
                 connected && g_params_ready && !g_keys_ready);
    EnableWindow(GetDlgItem(g_window, ID_REGISTER),
                 connected && g_keys_ready && !g_ffs_ready);
    const bool can_bid = connected && g_ffs_ready && g_auth_ok && g_phase == "bidding";
    EnableWindow(GetDlgItem(g_window, ID_SEND), can_bid);
    EnableWindow(GetDlgItem(g_window, ID_ATTACK2), can_bid);
    EnableWindow(GetDlgItem(g_window, ID_VERIFY), g_have_results);
    EnableWindow(GetDlgItem(g_window, ID_SABOTAGE), connected && !g_auth_ok);

    std::string next;
    if (!connected) {
        next = "Шаг 1. Выберите устройство (P1/P2/P3), проверьте IP и нажмите "
               "«Подключиться».";
    } else if (!g_params_ready) {
        next = "Подключено. Ждём, пока организатор опубликует правила...";
    } else if (!g_keys_ready) {
        next = "Шаг 2. Нажмите «Сгенерировать число и ключи ГОСТ».";
    } else if (!g_ffs_ready) {
        next = "Шаг 3. Нажмите «Зарегистрироваться».";
    } else if (!g_auth_ok) {
        next = "Шаг 4. Идёт взаимная проверка FFS — нажимать ничего не нужно.";
    } else if (g_phase == "bidding" && g_bid_sent) {
        next = "Заявка принята. Ждите, пока организатор закроет приём.";
    } else if (g_phase == "bidding") {
        next = "Шаг 5. Введите ставку и нажмите «Отправить заявку».";
    } else if (g_have_results) {
        next = "Шаг 6. Торги завершены, итоги проверены (см. блок «Итоги»).";
    } else {
        next = "FFS пройдена. Ждём, пока организатор откроет приём заявок...";
    }
    set_text(g_next_label, widen(next));
}

std::string now_text() {
    SYSTEMTIME time;
    GetLocalTime(&time);
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", time.wHour, time.wMinute,
                  time.wSecond);
    return buffer;
}

void log_text(const std::string& text) {
    if (g_log_edit) {
        append_log(g_log_edit, widen("[" + now_text() + "] " + text));
    }
}

void set_status(const std::string& text) {
    if (g_status) {
        set_text(g_status, widen(g_id + ": " + text));
    }
}

std::string short_hex(const BigInt& value, size_t limit = 18) {
    const std::string hex = value.to_hex();
    if (hex.size() <= limit) {
        return hex;
    }
    return hex.substr(0, limit) + "...";
}

bool send_json(const Json& message) {
    if (!g_socket.valid()) {
        log_text("нет соединения с сервером");
        return false;
    }
    return g_socket.send_line(message.dump());
}

void on_net_line(const std::string& line);

void recv_loop() {
    std::string line;
    while (g_socket.recv_line(line)) {
        if (g_window) {
            PostMessageW(g_window, WM_NET_LINE, 0,
                         reinterpret_cast<LPARAM>(new std::string(line)));
        }
    }
    if (g_window) {
        PostMessageW(g_window, WM_NET_LINE, 0,
                     reinterpret_cast<LPARAM>(new std::string("{\"t\":\"disconnected\"}")));
    }
}

std::string field_text(HWND control) {
    return ui::narrow(ui::control_text(control));
}

void ensure_connected() {
    if (g_socket.valid()) {
        log_text("уже подключено");
        return;
    }
    g_id = field_text(g_id_edit);
    g_bind = field_text(g_bind_edit);
    const std::string server = field_text(g_server_edit);
    const size_t colon = server.find(':');
    if (colon != std::string::npos) {
        g_host = server.substr(0, colon);
        g_port = std::atoi(server.c_str() + colon + 1);
    } else {
        g_host = server;
        g_port = 5050;
    }
    if (g_id.empty()) {
        log_text("укажите ID участника (P1, P2 или P3)");
        return;
    }
    if (g_bind.empty()) {
        log_text("укажите локальный IP устройства");
        return;
    }

    g_params_ready = false;
    g_ffs_ready = false;
    g_auth_ok = false;
    g_bid_sent = false;

    std::string error;
    if (!g_socket.connect_to(g_host, g_port, g_bind, error)) {
        log_text("подключение не удалось: " + error);
        set_status("нет соединения");
        update_controls();
        return;
    }

    Json hello("hello");
    hello.set("role", "participant");
    hello.set("id", g_id);
    if (!g_socket.send_line(hello.dump())) {
        log_text("не удалось отправить hello");
        g_socket.close();
        update_controls();
        return;
    }
    g_recv_thread = std::thread(recv_loop);
    g_recv_thread.detach();
    log_text("подключено к " + g_host + ":" + std::to_string(g_port) +
             " с локального адреса " + g_bind + " как " + g_id);
    set_status("подключено, ждём правила");
    const std::wstring title = L"Участник торгов " + widen(g_id) + L" (" +
                               widen(g_bind) + L")";
    SetWindowTextW(g_window, title.c_str());
    update_controls();
}

void disconnect_clicked() {
    if (!g_socket.valid()) {
        log_text("соединение уже закрыто");
        return;
    }
    g_socket.close();
    g_connected = false;
    g_auth_ok = false;
    log_text("соединение закрыто");
    set_status("не подключено");
    update_controls();
}

void update_auth_label(const std::string& text) {
    set_text(g_auth_label, widen(text));
}

void on_params(const Json& message) {
    g_e = BigInt::from_hex(message.get("e"));
    g_n = BigInt::from_hex(message.get("n"));
    g_v_ot = BigInt::from_hex(message.get("v_ot"));
    g_y_ot = BigInt::from_hex(message.get("y_ot"));
    gost3410_94::set_group_parameters(BigInt::from_hex(message.get("gp")),
                                      BigInt::from_hex(message.get("gq")),
                                      BigInt::from_hex(message.get("ga")));
    g_params_ready = true;
    log_text("получены правила: e = " + g_e.to_hex() + ", n = " + short_hex(g_n, 24));
    log_text("правила: " + message.get("rules"));
    log_text("v_ot = " + short_hex(g_v_ot, 24) + ", y_ot = " + short_hex(g_y_ot, 24));
    set_status("правила получены");
    update_controls();
}

void on_phase(const Json& message) {
    g_phase = message.get("name");
    log_text("фаза торгов: " + g_phase);
    set_status("фаза: " + g_phase);
    update_controls();
}

void on_ffs_start(const Json& message) {
    if (!g_ffs_ready) {
        log_text("FFS: нет секрета s (сначала зарегистрируйтесь)");
        return;
    }
    g_fwd_round = static_cast<int>(message.get_int("round"));
    g_fwd_r = BigInt::add(g_rng.below(BigInt::sub(g_n, BigInt(3))), BigInt(2));
    const BigInt x = ffs_commit(g_fwd_r, g_n);
    Json response("ffs_x");
    response.set_int("round", g_fwd_round);
    response.set("x", x.to_hex());
    send_json(response);
    update_auth_label("FFS вперёд: раунд " + std::to_string(g_fwd_round) + "/16");
}

void on_ffs_b(const Json& message) {
    if (!g_ffs_ready || !g_fwd_r.to_hex().size()) {
        return;
    }
    const int round = static_cast<int>(message.get_int("round"));
    if (round != g_fwd_round) {
        return;
    }
    const int bit = static_cast<int>(message.get_int("b"));
    BigInt y = ffs_response(g_fwd_r, g_ffs_s, bit, g_n);
    if (ui::checked(GetDlgItem(g_window, ID_SABOTAGE)) && round == 3) {
        y = BigInt::add(y, BigInt(1));
        log_text("ДЕМО: намеренно неверный ответ FFS в раунде 3");
    }
    Json response("ffs_y");
    response.set_int("round", round);
    response.set("y", y.to_hex());
    send_json(response);
}

void on_ffs_rev_x(const Json& message) {
    g_rev_round = static_cast<int>(message.get_int("round"));
    g_rev_x = BigInt::from_hex(message.get("x"));
    g_rev_pending = true;
    g_rev_bit = g_rng.next_bit();
    Json response("ffs_rev_b");
    response.set_int("round", g_rev_round);
    response.set_int("b", g_rev_bit);
    send_json(response);
    update_auth_label("FFS обратно (ОТ доказывает): раунд " +
                      std::to_string(g_rev_round) + "/16");
}

void on_ffs_rev_y(const Json& message) {
    const int round = static_cast<int>(message.get_int("round"));
    if (round != g_rev_round) {
        return;
    }
    const BigInt y = BigInt::from_hex(message.get("y"));
    const bool ok = ffs_verify(g_rev_x, y, g_v_ot, g_rev_bit, g_n);
    if (!ok) {
        log_text("FFS: ОТ не доказал знание секрета (раунд " +
                 std::to_string(round) + ")");
    }
    Json result("ffs_rev_result");
    result.set_int("round", round);
    result.set("ok", ok ? "1" : "0");
    send_json(result);
}

void on_auth_done(const Json& message) {
    g_auth_ok = message.get("ok") == "1";
    log_text("FFS: " + message.get("text"));
    update_auth_label(g_auth_ok ? "Взаимная аутентификация пройдена"
                                : "Аутентификация НЕ пройдена");
    set_status(g_auth_ok ? "допущен к торгам" : "не допущен");
    if (!g_auth_ok) {
        // Разрешаем зарегистрироваться заново, чтобы повторить FFS.
        g_ffs_ready = false;
        log_text("снимите флажок «Сорвать FFS» и нажмите «Зарегистрироваться» ещё раз");
    }
    update_controls();
}

void on_register_clicked() {
    if (!g_params_ready) {
        log_text("сначала дождитесь правил от организатора");
        return;
    }
    if (!g_keys_ready) {
        log_text("сначала выработайте ключи ГОСТ");
        return;
    }
    if (g_ffs_ready) {
        log_text("регистрация уже отправлена");
        return;
    }
    const FfsKeys ffs = ffs_make_keys(g_n, g_rng);
    g_ffs_s = ffs.s;
    g_ffs_v = ffs.v;
    g_ffs_ready = true;

    Json message("register");
    message.set("id", g_id);
    message.set("y", g_y.to_hex());
    message.set("v", g_ffs_v.to_hex());
    send_json(message);
    log_text("регистрация отправлена: y = " + short_hex(g_y) + ", v = " +
             short_hex(g_ffs_v));
    set_status("регистрация отправлена");
    update_controls();
}

void on_generate_keys() {
    if (!g_params_ready) {
        log_text("сначала дождитесь правил от организатора");
        return;
    }
    if (g_keys_ready) {
        log_text("ключи уже выработаны");
        return;
    }

    set_status("идёт тепловой цикл, подождите...");
    log_text("=== СЛУЧАЙНОЕ ЧИСЛО И КЛЮЧИ ГОСТ Р 34.10-94 ===");
    UpdateWindow(g_window);

    bool thermal = false;
    const uint64_t seed = thermal_seed(
        [](const std::string& text) { log_text(text); }, thermal);
    g_rng = FastRng(seed);
    g_seed_ready = true;
    log_text(std::string("seed: ") + (thermal ? "тепловой TRNG" : "программный") +
             " = 0x" + BigInt(seed).to_hex());

    const BigInt& q = gost3410_94::group_q();
    g_x = BigInt::add(g_rng.below(BigInt::sub(q, BigInt(1))), BigInt(1));
    g_y = BigInt::mod_pow(gost3410_94::group_a(), g_x, gost3410_94::group_p());
    g_keys_ready = true;

    set_text(g_x_edit, widen(g_x.to_hex()));
    set_text(g_y_edit, widen(g_y.to_hex()));
    log_text("x = " + g_x.to_hex());
    log_text("y = a^x mod p = " + g_y.to_hex());
    set_status("ключи ГОСТ готовы");
    update_controls();
}

bool prepare_bid(BigInt& cipher, GostSignatureHex& signature) {
    if (!g_params_ready) {
        log_text("нет параметров торгов (e,n)");
        return false;
    }
    if (!g_keys_ready) {
        log_text("сначала выработайте ключи ГОСТ");
        return false;
    }
    const std::string bid_text = field_text(g_bid_edit);
    long long bid_value = 0;
    try {
        bid_value = std::stoll(bid_text);
    } catch (...) {
        log_text("ставка должна быть целым числом");
        return false;
    }
    if (bid_value <= 0) {
        log_text("ставка должна быть больше нуля");
        return false;
    }
    const BigInt bid(bid_value);
    if (bid >= g_n) {
        log_text("ставка больше модуля n");
        return false;
    }

    cipher = rsa_encrypt(bid, g_e, g_n);
    const std::string text = bid_sign_text(g_id, cipher);
    signature = gost_sign_text(text, g_x, g_rng);

    std::ostringstream info;
    info << "Ставка s = " << bid_value << "\n";
    info << "f = s^e mod n = " << cipher.to_hex() << "\n";
    info << "H(bid|" << g_id << "|f) = " << gost_hash_hex(text) << "\n";
    info << "k = " << signature.k << "\n";
    info << "r = " << signature.r << "\n";
    info << "s = " << signature.s << "\n";
    set_text(g_bid_info, widen(info.str()));
    log_text("заявка: s = " + std::to_string(bid_value) + ", f = " + cipher.to_hex());
    log_text("подпись ГОСТ: r = " + signature.r + ", s = " + signature.s);
    return true;
}

void send_bid_clicked() {
    BigInt cipher;
    GostSignatureHex signature;
    if (!prepare_bid(cipher, signature)) {
        return;
    }
    Json message("bid");
    message.set("f", cipher.to_hex());
    message.set("r", signature.r);
    message.set("s", signature.s);
    send_json(message);
    g_prepared_f = cipher;
    g_prepared_sig = signature;
    g_prepared_ready = true;
    set_status("заявка отправлена");
}

void attack2_clicked() {
    BigInt cipher;
    GostSignatureHex signature;
    if (!prepare_bid(cipher, signature)) {
        return;
    }
    // Подписали правильную заявку, но отправляем другую f с той же подписью.
    const BigInt wrong = rsa_encrypt(BigInt(999999), g_e, g_n);
    Json message("bid");
    message.set("f", wrong.to_hex());
    message.set("r", signature.r);
    message.set("s", signature.s);
    send_json(message);
    log_text("АТАКА 2: отправлена подменённая f = " + wrong.to_hex() +
             " со старой подписью");
    set_status("атака 2 отправлена");
}

void intruder_clicked() {
    TcpSocket probe;
    std::string error;
    if (!probe.connect_to(g_host, g_port, "127.0.0.9", error)) {
        log_text("атака 1: не удалось подключиться с 127.0.0.9: " + error);
        return;
    }
    Json hello("hello");
    hello.set("role", "participant");
    hello.set("id", "HACKER");
    probe.send_line(hello.dump());

    std::string reply;
    if (probe.recv_line(reply)) {
        Json answer;
        if (Json::parse(reply, answer) && answer.type() == "error") {
            log_text("АТАКА 1: посторонний HACKER с 127.0.0.9 отклонён - " +
                     answer.get("text"));
        } else {
            log_text("АТАКА 1: ответ сервера: " + reply);
        }
    } else {
        log_text("АТАКА 1: сервер закрыл соединение постороннего");
    }
}

void on_bid_ack(const Json& message) {
    const bool ok = message.get("ok") == "1";
    log_text(std::string("заявка ") + (ok ? "ПРИНЯТА: " : "ОТКЛОНЕНА: ") +
             message.get("text"));
    set_status(ok ? "заявка принята" : "заявка отклонена");
    if (ok) {
        g_bid_sent = true;
    }
    update_controls();
}

void on_registry(const Json& message) {
    const std::string id = message.get("id");
    RegistryEntry entry;
    entry.y = BigInt::from_hex(message.get("y"));
    entry.f = BigInt::from_hex(message.get("f"));
    entry.r = message.get("r");
    entry.s = message.get("s");
    g_registry[id] = entry;
    log_text("реестр: " + id + ", f = " + entry.f.to_hex());
}

void on_results(const Json& message) {
    const std::string id = message.get("id");
    g_published[id] = BigInt::from_hex(message.get("s"));
    log_text("раскрытая ставка " + id + " = " + message.get("s"));
}

void verify_auction() {
    if (!g_have_results) {
        log_text("итоги ещё не опубликованы");
        return;
    }
    g_winner = g_results_done.get("winner");

    std::ostringstream out;
    out << "Проверка торгов\n";

    bool all_ok = true;
    BigInt best;
    std::string best_id;
    std::vector<std::pair<std::string, BigInt>> rows;

    for (const auto& item : g_registry) {
        const std::string& id = item.first;
        const RegistryEntry& entry = item.second;
        const auto published = g_published.find(id);
        if (published == g_published.end()) {
            out << id << ": нет раскрытой ставки\n";
            all_ok = false;
            continue;
        }
        const BigInt& s = published->second;
        rows.emplace_back(id, s);

        const BigInt check = BigInt::mod_pow(s, g_e, g_n);
        const bool rsa_ok = check == entry.f;
        const bool sig_ok = gost_verify_text(bid_sign_text(id, entry.f), entry.y,
                                             entry.r, entry.s);
        out << id << ": s=" << s.to_hex() << "  s^e==f: " << (rsa_ok ? "ДА" : "НЕТ")
            << "  подпись: " << (sig_ok ? "верна" : "НЕВЕРНА") << "\n";
        if (!rsa_ok || !sig_ok) {
            all_ok = false;
        }
        if (best_id.empty() || s > best) {
            best = s;
            best_id = id;
        }
    }

    const bool winner_ok = !g_winner.empty() && g_winner == best_id;
    const bool organizer_sig =
        gost_verify_text(results_sign_text(g_winner, rows), g_y_ot,
                         g_results_done.get("r"), g_results_done.get("s"));

    out << "----------------------------------------------\n";
    out << "Максимальная ставка: " << best_id << " = " << best.to_hex() << "\n";
    out << "Объявлен победитель: " << (g_winner.empty() ? "-" : g_winner) << " (выбор "
        << (winner_ok ? "верен" : "НЕВЕРЕН") << ")\n";
    out << "Подпись итогов ОТ:  " << (organizer_sig ? "верна" : "НЕВЕРНА") << "\n";
    out << "----------------------------------------------\n";

    if (!winner_ok || !organizer_sig) {
        all_ok = false;
    }
    out << (all_ok ? "ИТОГ: ТОРГИ ПРОШЛИ БЕЗ НАРУШЕНИЙ"
                   : "ИТОГ: ТОРГИ ПРОШЛИ С НАРУШЕНИЯМИ");

    set_text(g_result_edit, widen(out.str()));
    log_text(all_ok ? "проверка: торги без нарушений"
                    : "проверка: ОБНАРУЖЕНЫ НАРУШЕНИЯ");
    set_status(all_ok ? "торги проверены: нарушений нет"
                      : "торги недействительны");
}

void on_net_line(const std::string& line) {
    Json message;
    if (!Json::parse(line, message)) {
        return;
    }
    const std::string type = message.type();

    if (type == "disconnected") {
        g_socket.close();
        g_connected = false;
        g_auth_ok = false;
        g_ffs_ready = false;
        g_bid_sent = false;
        log_text("соединение с сервером потеряно");
        set_status("нет соединения");
        update_controls();
        return;
    }
    if (type == "hello_ok") {
        g_connected = true;
        log_text("сервер подтвердил подключение " + g_id);
        const std::string phase = message.get("phase");
        if (!phase.empty() && phase != "none") {
            g_phase = phase;
        }
        update_controls();
        return;
    }
    if (type == "error") {
        log_text("СЕРВЕР: " + message.get("text"));
        set_status("сервер отклонил запрос");
        return;
    }
    if (type == "params") {
        on_params(message);
        return;
    }
    if (type == "phase") {
        on_phase(message);
        return;
    }
    if (type == "notice") {
        log_text("ОТ: " + message.get("text"));
        return;
    }
    if (type == "ffs_start") {
        on_ffs_start(message);
        return;
    }
    if (type == "ffs_b") {
        on_ffs_b(message);
        return;
    }
    if (type == "ffs_rev_x") {
        on_ffs_rev_x(message);
        return;
    }
    if (type == "ffs_rev_y") {
        on_ffs_rev_y(message);
        return;
    }
    if (type == "auth_done") {
        on_auth_done(message);
        return;
    }
    if (type == "bid_ack") {
        on_bid_ack(message);
        return;
    }
    if (type == "registry") {
        on_registry(message);
        return;
    }
    if (type == "registry_done") {
        log_text("реестр заявок получен, записей: " + message.get("count"));
        set_status("реестр опубликован, ждём раскрытие");
        return;
    }
    if (type == "results") {
        on_results(message);
        return;
    }
    if (type == "results_done") {
        g_results_done = message;
        g_have_results = true;
        update_controls();
        verify_auction();
        return;
    }
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
        case WM_CREATE: {
            g_window = hwnd;
            g_font = ui::make_font(L"Segoe UI", 9, false);
            g_mono = ui::make_font(L"Consolas", 9, false);
            g_bold = ui::make_font(L"Segoe UI", 10, true);

            g_status = make_label(hwnd, L"не подключено", 10, 8, 558, 18, ID_STATUS,
                                  g_font);
            g_next_label = make_label(hwnd, L"", 10, 28, 558, 38, 160, g_bold);

            make_label(hwnd, L"1. Подключение", 10, 72, 300, 18, 0, g_bold);
            make_label(hwnd, L"Устройство", 10, 94, 66, 18, 0, g_font);
            g_device_combo = ui::make_combo(hwnd, 80, 92, 140, ID_DEVICE_COMBO, g_font);
            ui::combo_add(g_device_combo, L"P1 — 127.0.0.3");
            ui::combo_add(g_device_combo, L"P2 — 127.0.0.4");
            ui::combo_add(g_device_combo, L"P3 — 127.0.0.5");
            make_label(hwnd, L"Сервер", 232, 94, 46, 18, 0, g_font);
            g_server_edit = make_edit(hwnd, 282, 92, 130, 24, ID_SERVER, false, false,
                                      g_mono);
            make_label(hwnd, L"ID", 10, 126, 20, 18, 0, g_font);
            g_id_edit = make_edit(hwnd, 32, 124, 70, 24, ID_ID, false, false, g_mono);
            make_label(hwnd, L"Локальный IP", 110, 126, 86, 18, 0, g_font);
            g_bind_edit = make_edit(hwnd, 198, 124, 130, 24, ID_BIND, false, false,
                                    g_mono);
            make_button(hwnd, L"Подключиться", 336, 122, 110, 26, ID_CONNECT, g_font);
            make_button(hwnd, L"Отключиться", 452, 122, 116, 26, ID_DISCONNECT, g_font);

            make_label(hwnd, L"2. Ключи ГОСТ", 10, 158, 300, 18, 0, g_bold);
            make_button(hwnd, L"Сгенерировать случайное число и ключи ГОСТ", 10, 178,
                        558, 30, ID_KEYS, g_font);
            make_label(hwnd, L"x (закрытый ключ)", 10, 214, 200, 18, 0, g_font);
            g_x_edit = make_edit(hwnd, 10, 232, 558, 22, ID_X, false, true, g_mono);
            make_label(hwnd, L"y = a^x mod p (открытый ключ)", 10, 260, 300, 18, 0,
                       g_font);
            g_y_edit = make_edit(hwnd, 10, 278, 558, 22, ID_Y, false, true, g_mono);

            make_label(hwnd, L"3. Регистрация и FFS-аутентификация", 10, 308, 400, 18,
                       0, g_bold);
            make_button(hwnd, L"Зарегистрироваться", 10, 328, 558, 28, ID_REGISTER,
                        g_font);
            g_auth_label = make_label(hwnd, L"FFS: ожидание регистрации", 10, 360, 558,
                                      30, ID_AUTHSTATE, g_font);

            make_label(hwnd, L"4. Заявка (закрытая ставка)", 10, 400, 400, 18, 0,
                       g_bold);
            make_label(hwnd, L"Ставка", 10, 424, 46, 18, 0, g_font);
            g_bid_edit = make_edit(hwnd, 58, 422, 80, 24, ID_BID, false, false, g_mono);
            make_button(hwnd, L"Отправить заявку", 146, 420, 422, 28, ID_SEND, g_font);
            g_bid_info = make_edit(hwnd, 10, 454, 558, 78, ID_BIDINFO, true, true,
                                   g_mono);

            make_label(hwnd, L"5. Итоги", 10, 542, 300, 18, 0, g_bold);
            make_button(hwnd, L"Проверить торги", 10, 562, 558, 26, ID_VERIFY, g_font);
            g_result_edit = make_edit(hwnd, 10, 594, 558, 150, ID_RESULT, true, true,
                                      g_mono);

            make_label(hwnd, L"Журнал", 585, 72, 300, 18, 0, g_bold);
            g_log_edit = make_edit(hwnd, 585, 92, 556, 470, ID_LOG, true, true, g_mono);

            make_label(hwnd, L"Демонстрация атак (необязательно)", 585, 572, 420, 18, 0,
                       g_bold);
            make_button(hwnd, L"Атака 1: посторонний", 585, 592, 175, 26, ID_INTRUDER,
                        g_font);
            make_button(hwnd, L"Атака 2: подменить заявку", 768, 592, 211, 26,
                        ID_ATTACK2, g_font);
            make_check(hwnd, L"Сорвать FFS (демо)", 585, 624, 220, 24, ID_SABOTAGE,
                       g_font);
            make_label(hwnd, L"Атака 2 — в фазе приёма заявок; срыв FFS — до "
                              L"аутентификации.",
                       585, 652, 556, 30, 0, g_font);

            set_text(g_id_edit, widen(g_id));
            set_text(g_bind_edit, widen(g_bind));
            set_text(g_server_edit,
                     widen(g_host + ":" + std::to_string(g_port)));
            int device_index = 0;
            if (g_id == "P2") {
                device_index = 1;
            } else if (g_id == "P3") {
                device_index = 2;
            }
            ui::combo_select(g_device_combo, device_index);

            log_text("окно участника готово: id=" + g_id + ", локальный IP=" + g_bind);
            update_controls();
            if (g_auto_connect) {
                ensure_connected();
            } else {
                log_text("выберите устройство и нажмите «Подключиться»");
            }
            return 0;
        }
        case WM_NET_LINE: {
            std::unique_ptr<std::string> line(reinterpret_cast<std::string*>(lp));
            if (line) {
                on_net_line(*line);
            }
            return 0;
        }
        case WM_COMMAND: {
            switch (LOWORD(wp)) {
                case ID_CONNECT: ensure_connected(); break;
                case ID_DISCONNECT: disconnect_clicked(); break;
                case ID_KEYS: on_generate_keys(); break;
                case ID_REGISTER: on_register_clicked(); break;
                case ID_SEND: send_bid_clicked(); break;
                case ID_ATTACK2: attack2_clicked(); break;
                case ID_INTRUDER: intruder_clicked(); break;
                case ID_VERIFY: verify_auction(); break;
                case ID_DEVICE_COMBO:
                    if (HIWORD(wp) == CBN_SELCHANGE) {
                        const int index = ui::combo_index(g_device_combo);
                        const char* ids[] = {"P1", "P2", "P3"};
                        const char* ips[] = {"127.0.0.3", "127.0.0.4", "127.0.0.5"};
                        if (index >= 0 && index < 3) {
                            set_text(g_id_edit, widen(ids[index]));
                            set_text(g_bind_edit, widen(ips[index]));
                            log_text(std::string("выбрано устройство ") + ids[index] +
                                     " (" + ips[index] + ")");
                        }
                    }
                    break;
                default: break;
            }
            return 0;
        }
        case WM_DESTROY:
            g_socket.close();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, message, wp, lp);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i + 1 < argc; ++i) {
            const std::string key = ui::narrow(argv[i]);
            const std::string value = ui::narrow(argv[i + 1]);
            if (key == "--id") {
                g_id = value;
                g_auto_connect = true;
            } else if (key == "--bind") {
                g_bind = value;
                g_auto_connect = true;
            } else if (key == "--server") {
                const size_t colon = value.find(':');
                if (colon != std::string::npos) {
                    g_host = value.substr(0, colon);
                    g_port = std::atoi(value.c_str() + colon + 1);
                } else {
                    g_host = value;
                }
            }
        }
        LocalFree(argv);
    }

    std::string error;
    if (!auction::net_init(error)) {
        MessageBoxW(nullptr, widen("Ошибка сети: " + error).c_str(), L"Торги",
                    MB_ICONERROR);
        return 1;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"AuctionParticipantWindow";
    RegisterClassW(&wc);

    const std::wstring title = L"Участник торгов " + widen(g_id) + L" (" +
                               widen(g_bind) + L")";
    HWND hwnd = CreateWindowExW(0, L"AuctionParticipantWindow", title.c_str(),
                                WS_OVERLAPPEDWINDOW, 80, 60, 1175, 850, nullptr,
                                nullptr, instance, nullptr);
    if (!hwnd) {
        return 1;
    }
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    auction::net_cleanup();
    return 0;
}
