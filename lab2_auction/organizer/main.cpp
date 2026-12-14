// auction_organizer.cpp - окно организатора торгов (ОТ).
//
// ОТ: вырабатывает RSA-ключи (p,q двумя запусками процедуры A), публикует
// (e,n), проводит FFS-аутентификацию, принимает подписанные заявки,
// расшифровывает ставки, выбирает победителя и публикует итоги.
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
using auction::ui::make_edit;
using auction::ui::make_label;
using auction::ui::set_text;
using auction::ui::widen;

namespace {

constexpr int ID_STATUS = 100;
constexpr int ID_KEYS = 110;
constexpr int ID_PUBLISH = 111;
constexpr int ID_CONNECT = 112;
constexpr int ID_AUTH = 113;
constexpr int ID_OPEN = 114;
constexpr int ID_CLOSE = 115;
constexpr int ID_RESULTS = 116;
constexpr int ID_ATTACK3 = 117;
constexpr int ID_PARAMS = 130;
constexpr int ID_PEERS = 131;
constexpr int ID_TABLE = 132;
constexpr int ID_LOG = 133;

constexpr UINT WM_NET_LINE = WM_APP + 1;

HWND g_window = nullptr;
HWND g_status = nullptr;
HWND g_params_edit = nullptr;
HWND g_peers_edit = nullptr;
HWND g_table_edit = nullptr;
HWND g_log_edit = nullptr;
HFONT g_font = nullptr;
HFONT g_mono = nullptr;

TcpSocket g_socket;
std::thread g_recv_thread;
std::string g_host = "127.0.0.1";
std::string g_bind = "127.0.0.2";
int g_port = 5050;
bool g_connected = false;

RsaKeys g_rsa;
BigInt g_ffs_s;
BigInt g_ffs_v;
BigInt g_ot_x;
BigInt g_ot_y;
FastRng g_rng;
bool g_rng_ready = false;
bool g_keys_ready = false;
bool g_published = false;
std::string g_phase = "none";

struct Peer {
    std::string id;
    std::string ip;
    BigInt y;  // ГОСТ
    BigInt v;  // FFS
    bool registered = false;

    int fwd_round = 0;
    bool fwd_ok = false;
    int fwd_bit = 0;
    BigInt fwd_x;

    int rev_round = 0;
    bool rev_ok = false;
    BigInt rev_r;

    bool has_bid = false;
    BigInt f;
    std::string sig_r;
    std::string sig_s;
    bool sig_ok = false;

    BigInt s_dec;
    bool decrypted = false;
};

std::map<std::string, Peer> g_peers;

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
        set_text(g_status, widen(text));
    }
}

bool send_json(const Json& message) {
    if (!g_socket.valid()) {
        log_text("нет соединения с сервером");
        return false;
    }
    return g_socket.send_line(message.dump());
}

bool send_to(const std::string& id, Json message) {
    message.set("to", id);
    return send_json(message);
}

bool broadcast(Json message) {
    message.set("to", "");
    return send_json(message);
}

std::string short_hex(const BigInt& value, size_t limit = 18) {
    const std::string hex = value.to_hex();
    if (hex.size() <= limit) {
        return hex;
    }
    return hex.substr(0, limit) + "...";
}

size_t utf8_length(const std::string& text) {
    size_t length = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0u) != 0x80u) {
            ++length;
        }
    }
    return length;
}

void cell(std::ostringstream& out, const std::string& text, size_t width) {
    out << text;
    const size_t length = utf8_length(text);
    if (length < width) {
        out << std::string(width - length, ' ');
    }
}

std::string ffs_forward(const Peer& peer) {
    return std::to_string(peer.fwd_round) + "/16" + (peer.fwd_ok ? " OK" : "");
}

std::string ffs_reverse(const Peer& peer) {
    return std::to_string(peer.rev_round) + "/16" + (peer.rev_ok ? " OK" : "");
}

void update_peers_view() {
    std::ostringstream out;
    cell(out, "ID", 4);
    cell(out, "IP", 14);
    cell(out, "FFS вперёд", 11);
    cell(out, "FFS обратно", 12);
    cell(out, "Заявка", 9);
    out << "Подпись\n";
    out << std::string(57, '-') << "\n";
    for (const auto& item : g_peers) {
        const Peer& peer = item.second;
        cell(out, peer.id, 4);
        cell(out, peer.ip, 14);
        cell(out, ffs_forward(peer), 11);
        cell(out, ffs_reverse(peer), 12);
        cell(out, peer.has_bid ? "принята" : "-", 9);
        out << (peer.has_bid ? (peer.sig_ok ? "верна" : "НЕВЕРНА") : "-") << "\n";
    }
    set_text(g_peers_edit, widen(out.str()));
}

void update_table_view() {
    std::ostringstream out;
    cell(out, "ID", 4);
    cell(out, "f = s^e mod n", 24);
    cell(out, "подпись", 8);
    cell(out, "s", 6);
    out << "итог\n";
    out << std::string(46, '-') << "\n";
    for (const auto& item : g_peers) {
        const Peer& peer = item.second;
        if (!peer.has_bid) {
            continue;
        }
        cell(out, peer.id, 4);
        cell(out, short_hex(peer.f), 24);
        cell(out, peer.sig_ok ? "верна" : "НЕТ", 8);
        cell(out, peer.decrypted ? peer.s_dec.to_hex() : "-", 6);
        out << "\n";
    }
    set_text(g_table_edit, widen(out.str()));
}

void update_params_view() {
    if (!g_keys_ready) {
        set_text(g_params_edit, L"Ключи ещё не выработаны.");
        return;
    }
    std::ostringstream out;
    out << "p = " << g_rsa.p.to_hex() << "\n";
    out << "q = " << g_rsa.q.to_hex() << "\n";
    out << "n = " << g_rsa.n.to_hex() << "\n";
    out << "phi(n) = " << g_rsa.phi.to_hex() << "\n";
    out << "e = " << g_rsa.e.to_hex() << "\n";
    out << "d = " << g_rsa.d.to_hex() << "   (только у ОТ)\n";
    out << "FFS: v_ot = " << g_ffs_v.to_hex() << "\n";
    out << "ГОСТ: y_ot = " << g_ot_y.to_hex() << "\n";
    set_text(g_params_edit, widen(out.str()));
}

void update_buttons() {
    if (!g_window) {
        return;
    }
    const bool connected = g_socket.valid();
    EnableWindow(GetDlgItem(g_window, ID_CONNECT), !connected);
    EnableWindow(GetDlgItem(g_window, ID_KEYS), connected && !g_keys_ready);
    EnableWindow(GetDlgItem(g_window, ID_PUBLISH), g_keys_ready && !g_published);
    EnableWindow(GetDlgItem(g_window, ID_AUTH),
                 g_published && g_phase == "registration");
    EnableWindow(GetDlgItem(g_window, ID_OPEN), g_phase == "auth");
    EnableWindow(GetDlgItem(g_window, ID_CLOSE), g_phase == "bidding");
    EnableWindow(GetDlgItem(g_window, ID_RESULTS), g_phase == "closed");
    EnableWindow(GetDlgItem(g_window, ID_ATTACK3), g_phase == "closed");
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
    g_connected = false;
    if (g_window) {
        PostMessageW(g_window, WM_NET_LINE, 0,
                     reinterpret_cast<LPARAM>(new std::string("{\"t\":\"disconnected\"}")));
    }
}

bool ensure_connected() {
    if (g_socket.valid()) {
        return true;
    }
    std::string error;
    if (!g_socket.connect_to(g_host, g_port, g_bind, error)) {
        set_status("Нет соединения: " + error);
        log_text("не удалось подключиться к " + g_host + ":" +
                 std::to_string(g_port) + " - " + error);
        return false;
    }

    Json hello("hello");
    hello.set("role", "organizer");
    hello.set("id", "OT");
    g_socket.send_line(hello.dump());

    for (const char* id : {"P1", "P2", "P3"}) {
        Json allow("allow");
        allow.set("id", id);
        g_socket.send_line(allow.dump());
    }

    g_connected = true;
    g_recv_thread = std::thread(recv_loop);
    g_recv_thread.detach();
    log_text("подключено к серверу " + g_host + ":" + std::to_string(g_port) +
             " с локального адреса " + g_bind + ", реестр: P1, P2, P3");
    set_status("Шаг 2: нажмите «Сгенерировать ключи».");
    update_buttons();
    return true;
}

void send_phase(const std::string& name) {
    g_phase = name;
    Json phase("phase");
    phase.set("name", name);
    broadcast(phase);
    log_text("фаза торгов: " + name);
    update_buttons();
}

void start_forward(Peer& peer) {
    peer.fwd_round = 1;
    peer.fwd_ok = false;
    Json message("ffs_start");
    message.set_int("round", peer.fwd_round);
    send_to(peer.id, message);
    log_text("FFS " + peer.id + ": старт, раунд 1/16");
}

void start_reverse(Peer& peer) {
    peer.rev_round = 1;
    peer.rev_ok = false;
    peer.rev_r = BigInt::add(
        g_rng.below(BigInt::sub(g_rsa.n, BigInt(3))), BigInt(2));
    Json message("ffs_rev_x");
    message.set_int("round", peer.rev_round);
    message.set("x", ffs_commit(peer.rev_r, g_rsa.n).to_hex());
    send_to(peer.id, message);
    log_text("FFS " + peer.id + ": обратная проверка ОТ, раунд 1/16");
}

void on_register(const Json& message) {
    const std::string id = message.get("from");
    if (id.empty()) {
        return;
    }
    Peer& peer = g_peers[id];
    peer.id = id;
    peer.ip = message.get("ip");
    peer.y = BigInt::from_hex(message.get("y"));
    peer.v = BigInt::from_hex(message.get("v"));
    peer.registered = true;
    log_text("регистрация " + id + " с IP " + peer.ip + ", y = " +
             short_hex(peer.y, 24) + ", v = " + short_hex(peer.v, 24));

    Json notice("notice");
    notice.set("text", "Регистрация принята. Ожидайте аутентификацию FFS.");
    send_to(id, notice);
    update_peers_view();
}

void on_ffs_x(const Json& message) {
    const std::string id = message.get("from");
    auto it = g_peers.find(id);
    if (it == g_peers.end()) {
        return;
    }
    Peer& peer = it->second;
    const int round = static_cast<int>(message.get_int("round"));
    if (round != peer.fwd_round) {
        log_text("FFS " + id + ": неожиданный раунд " + std::to_string(round));
        return;
    }
    peer.fwd_x = BigInt::from_hex(message.get("x"));
    peer.fwd_bit = g_rng.next_bit();
    Json response("ffs_b");
    response.set_int("round", round);
    response.set_int("b", peer.fwd_bit);
    send_to(id, response);
}

void on_ffs_y(const Json& message) {
    const std::string id = message.get("from");
    auto it = g_peers.find(id);
    if (it == g_peers.end()) {
        return;
    }
    Peer& peer = it->second;
    const int round = static_cast<int>(message.get_int("round"));
    if (round != peer.fwd_round) {
        return;
    }
    const BigInt y = BigInt::from_hex(message.get("y"));
    const bool ok = ffs_verify(peer.fwd_x, y, peer.v, peer.fwd_bit, g_rsa.n);
    if (!ok) {
        peer.fwd_ok = false;
        log_text("FFS " + id + ": раунд " + std::to_string(round) +
                 " НЕ ПРОЙДЕН - участник не знает секрет s");
        Json done("auth_done");
        done.set("ok", "0");
        done.set("text", "FFS не пройден: неверный ответ");
        send_to(id, done);
        update_peers_view();
        return;
    }
    if (round < 16) {
        peer.fwd_round = round + 1;
        Json next("ffs_start");
        next.set_int("round", peer.fwd_round);
        send_to(id, next);
    } else {
        peer.fwd_ok = true;
        log_text("FFS " + id + ": 16/16 раундов вперёд пройдены");
        update_peers_view();
        start_reverse(peer);
    }
}

void on_ffs_rev_b(const Json& message) {
    const std::string id = message.get("from");
    auto it = g_peers.find(id);
    if (it == g_peers.end()) {
        return;
    }
    Peer& peer = it->second;
    const int round = static_cast<int>(message.get_int("round"));
    if (round != peer.rev_round) {
        return;
    }
    const int bit = static_cast<int>(message.get_int("b"));
    Json response("ffs_rev_y");
    response.set_int("round", round);
    response.set("y", ffs_response(peer.rev_r, g_ffs_s, bit, g_rsa.n).to_hex());
    send_to(id, response);
}

void on_ffs_rev_result(const Json& message) {
    const std::string id = message.get("from");
    auto it = g_peers.find(id);
    if (it == g_peers.end()) {
        return;
    }
    Peer& peer = it->second;
    const int round = static_cast<int>(message.get_int("round"));
    const bool ok = message.get("ok") == "1";
    if (!ok) {
        peer.rev_ok = false;
        log_text("FFS " + id + ": участник не подтвердил ОТ (раунд " +
                 std::to_string(round) + ")");
        return;
    }
    if (round < 16) {
        peer.rev_round = round + 1;
        peer.rev_r = BigInt::add(
            g_rng.below(BigInt::sub(g_rsa.n, BigInt(3))), BigInt(2));
        Json next("ffs_rev_x");
        next.set_int("round", peer.rev_round);
        next.set("x", ffs_commit(peer.rev_r, g_rsa.n).to_hex());
        send_to(id, next);
    } else {
        peer.rev_ok = true;
        log_text("FFS " + id + ": 16/16 обратных раундов, взаимная аутентификация OK");
        Json done("auth_done");
        done.set("ok", "1");
        done.set("text", "Взаимная аутентификация FFS пройдена (16 + 16 раундов)");
        send_to(id, done);
        update_peers_view();
    }
}

void on_bid(const Json& message) {
    const std::string id = message.get("from");
    auto it = g_peers.find(id);
    if (it == g_peers.end()) {
        return;
    }
    Peer& peer = it->second;

    auto reject = [&](const std::string& reason) {
        Json ack("bid_ack");
        ack.set("id", id);
        ack.set("ok", "0");
        ack.set("text", reason);
        send_to(id, ack);
        log_text("заявка " + id + " ОТКЛОНЕНА: " + reason);
    };

    if (g_phase != "bidding") {
        reject("приём заявок не открыт");
        return;
    }
    if (!peer.fwd_ok || !peer.rev_ok) {
        reject("участник не прошёл взаимную аутентификацию FFS");
        return;
    }
    if (peer.has_bid) {
        reject("повторная заявка: одна заявка на участника");
        return;
    }

    peer.f = BigInt::from_hex(message.get("f"));
    peer.sig_r = message.get("r");
    peer.sig_s = message.get("s");
    peer.sig_ok = gost_verify_text(bid_sign_text(id, peer.f), peer.y, peer.sig_r,
                                   peer.sig_s);
    if (!peer.sig_ok) {
        peer.has_bid = false;
        reject("подпись ГОСТ не соответствует заявке f (заявка подменена)");
        return;
    }

    peer.has_bid = true;
    Json ack("bid_ack");
    ack.set("id", id);
    ack.set("ok", "1");
    ack.set("text", "Заявка принята, подпись ГОСТ верна");
    send_to(id, ack);
    log_text("заявка " + id + " принята: f = " + peer.f.to_hex());
    update_peers_view();
    update_table_view();
}

void publish_results(bool sabotage) {
    if (!g_keys_ready) {
        log_text("сначала выработайте ключи RSA");
        return;
    }
    if (g_phase != "closed") {
        log_text("сначала закройте приём заявок (публикация реестра)");
        return;
    }

    std::vector<std::pair<std::string, BigInt>> rows;
    std::string winner;
    BigInt best;
    bool have = false;

    for (auto& item : g_peers) {
        Peer& peer = item.second;
        if (!peer.has_bid || !peer.sig_ok) {
            continue;
        }
        peer.s_dec = rsa_decrypt(peer.f, g_rsa.d, g_rsa.n);
        peer.decrypted = true;
        rows.emplace_back(peer.id, peer.s_dec);
        if (!have || peer.s_dec > best) {
            best = peer.s_dec;
            winner = peer.id;
            have = true;
        }
    }
    if (!have) {
        log_text("нет действительных заявок");
        return;
    }

    if (sabotage) {
        // Атака 3: ОТ публикует не ту расшифрованную ставку.
        for (auto& row : rows) {
            if (row.first == winner) {
                row.second = BigInt::add(row.second, BigInt(1));
            }
        }
        log_text("АТАКА 3: ОТ подменяет опубликованную ставку победителя " + winner);
    }

    send_phase("results");

    for (const auto& row : rows) {
        Json result("results");
        result.set("id", row.first);
        result.set("s", row.second.to_hex());
        broadcast(result);
    }

    const GostSignatureHex signature =
        gost_sign_text(results_sign_text(winner, rows), g_ot_x, g_rng);

    Json done("results_done");
    done.set("winner", winner);
    done.set("r", signature.r);
    done.set("s", signature.s);
    broadcast(done);

    std::ostringstream out;
    out << "ИТОГИ: победитель " << winner << " со ставкой " << best.to_hex();
    log_text(out.str());
    for (const auto& row : rows) {
        log_text("  " + row.first + ": s = " + row.second.to_hex());
    }
    if (sabotage) {
        log_text("участники должны обнаружить несоответствие s^e != f");
        set_status("АТАКА 3: итоги подменены. Участники должны увидеть нарушения.");
    } else {
        set_status("Итоги опубликованы. Участники проверяют торги.");
    }
    update_table_view();
    update_buttons();
}

void on_net_line(const std::string& line) {
    Json message;
    if (!Json::parse(line, message)) {
        return;
    }
    const std::string type = message.type();

    if (type == "disconnected") {
        log_text("соединение с сервером потеряно");
        set_status("Нет соединения. Запустите сервер и нажмите «Подключиться».");
        update_buttons();
        return;
    }
    if (type == "error") {
        log_text("сервер: " + message.get("text"));
        return;
    }
    if (type == "hello_ok") {
        log_text("сервер подтвердил подключение организатора");
        return;
    }
    if (type == "register") {
        on_register(message);
        return;
    }
    if (type == "ffs_x") {
        on_ffs_x(message);
        return;
    }
    if (type == "ffs_y") {
        on_ffs_y(message);
        return;
    }
    if (type == "ffs_rev_b") {
        on_ffs_rev_b(message);
        return;
    }
    if (type == "ffs_rev_result") {
        on_ffs_rev_result(message);
        return;
    }
    if (type == "bid") {
        on_bid(message);
        return;
    }
    if (type == "notice") {
        log_text("участник: " + message.get("text"));
        return;
    }
}

void on_generate_keys() {
    if (!ensure_connected()) {
        return;
    }
    set_status("Идёт тепловой цикл и выработка простых чисел, подождите...");
    log_text("=== ВЫРАБОТКА КЛЮЧЕЙ ОТ ===");
    UpdateWindow(g_window);

    try {
        bool thermal = false;
        const uint64_t seed = thermal_seed(
            [](const std::string& line) { log_text(line); }, thermal);
        g_rng = FastRng(seed);
        g_rng_ready = true;

        g_rsa = rsa_generate(256, g_rng,
                             [](const std::string& line) { log_text(line); });

        const FfsKeys ffs = ffs_make_keys(g_rsa.n, g_rng);
        g_ffs_s = ffs.s;
        g_ffs_v = ffs.v;

        const BigInt& q = gost3410_94::group_q();
        g_ot_x = BigInt::add(g_rng.below(BigInt::sub(q, BigInt(1))), BigInt(1));
        g_ot_y = BigInt::mod_pow(gost3410_94::group_a(), g_ot_x,
                                 gost3410_94::group_p());

        g_keys_ready = true;
        update_params_view();
        log_text(std::string("seed: ") + (thermal ? "тепловой TRNG" : "программный"));
        log_text("FFS ОТ: v = (s^2)^-1 mod n = " + g_ffs_v.to_hex());
        log_text("ГОСТ ОТ: y = a^x mod p = " + g_ot_y.to_hex());
        set_status("Ключи готовы. Шаг 3: нажмите «Опубликовать правила».");
        update_buttons();
    } catch (const std::exception& error) {
        log_text(std::string("ошибка выработки ключей: ") + error.what());
        set_status("Ошибка выработки ключей");
    }
}

void on_publish_rules() {
    if (!g_keys_ready) {
        log_text("сначала выработайте ключи");
        return;
    }
    if (!ensure_connected()) {
        return;
    }

    for (const auto& item : g_peers) {
        Json allow("allow");
        allow.set("id", item.first);
        send_json(allow);
    }
    // Клиенты могут подключиться позже - повторно публикуем реестр.
    for (const char* id : {"P1", "P2", "P3"}) {
        Json allow("allow");
        allow.set("id", id);
        send_json(allow);
    }

    Json params("params");
    params.set("e", g_rsa.e.to_hex());
    params.set("n", g_rsa.n.to_hex());
    params.set("v_ot", g_ffs_v.to_hex());
    params.set("gp", gost3410_94::group_p().to_hex());
    params.set("gq", gost3410_94::group_q().to_hex());
    params.set("ga", gost3410_94::group_a().to_hex());
    params.set("y_ot", g_ot_y.to_hex());
    params.set("rules",
               "Закрытые заявки: побеждает максимальная ставка. Одна заявка на "
               "участника.");
    broadcast(params);

    g_published = true;
    send_phase("registration");
    log_text("правила опубликованы: e = " + g_rsa.e.to_hex() +
             ", n = " + short_hex(g_rsa.n, 24));
    set_status("Правила опубликованы. Шаг 4: дождитесь регистрации P1–P3 и нажмите "
               "«К аутентификации».");
    update_buttons();
}

void on_start_auth() {
    if (!g_published) {
        log_text("сначала опубликуйте правила");
        return;
    }
    if (!g_rng_ready) {
        log_text("нет генератора для FFS-раундов");
        return;
    }
    if (g_peers.empty()) {
        log_text("нет зарегистрированных участников");
        return;
    }
    send_phase("auth");
    for (auto& item : g_peers) {
        if (item.second.registered) {
            start_forward(item.second);
        }
    }
    set_status("Идёт взаимная аутентификация FFS");
}

void on_open_bidding() {
    if (g_phase != "auth") {
        log_text("сначала завершите аутентификацию");
        return;
    }
    int ready = 0;
    for (const auto& item : g_peers) {
        if (item.second.fwd_ok && item.second.rev_ok) {
            ++ready;
        }
    }
    if (ready == 0) {
        log_text("ни один участник не прошёл FFS");
        return;
    }
    send_phase("bidding");
    log_text("к торгам допущено участников: " + std::to_string(ready));
    set_status("Приём заявок открыт. Участники отправляют ставки, затем нажмите "
               "«6. Закрыть приём».");
    update_buttons();
}

void on_close_bidding() {
    if (g_phase != "bidding") {
        log_text("приём заявок не открыт");
        return;
    }
    send_phase("closed");

    int count = 0;
    for (const auto& item : g_peers) {
        const Peer& peer = item.second;
        if (!peer.has_bid || !peer.sig_ok) {
            continue;
        }
        Json registry("registry");
        registry.set("id", peer.id);
        registry.set("y", peer.y.to_hex());
        registry.set("f", peer.f.to_hex());
        registry.set("r", peer.sig_r);
        registry.set("s", peer.sig_s);
        broadcast(registry);
        ++count;
    }
    Json done("registry_done");
    done.set("count", std::to_string(count));
    broadcast(done);
    log_text("реестр заявок опубликован, записей: " + std::to_string(count));
    set_status("Шаг 6 выполнен. Шаг 7: нажмите «Опубликовать итоги».");
}

void on_attack3() {
    if (g_phase == "results") {
        log_text("итоги уже опубликованы, начните новые торги");
        return;
    }
    if (g_phase != "closed") {
        log_text("атака 3 выполняется после публикации реестра");
        return;
    }
    publish_results(true);
    set_status("ИТОГИ ПОДМЕНЕНЫ (демонстрация атаки 3)");
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
        case WM_CREATE: {
            g_window = hwnd;
            g_font = ui::make_font(L"Segoe UI", 9, false);
            g_mono = ui::make_font(L"Consolas", 9, false);

            g_status = make_label(hwnd, L"Не подключено", 10, 10, 1120, 20, ID_STATUS,
                                  g_font);

            make_label(hwnd, L"Ключи организатора (ОТ)", 10, 36, 520, 18, 0, g_font);
            g_params_edit = make_edit(hwnd, 10, 56, 540, 120, ID_PARAMS, true, true,
                                      g_mono);
            make_button(hwnd, L"2. Сгенерировать ключи", 10, 182, 175, 30, ID_KEYS, g_font);
            make_button(hwnd, L"3. Опубликовать правила", 193, 182, 180, 30, ID_PUBLISH,
                        g_font);
            make_button(hwnd, L"1. Подключиться", 381, 182, 169, 30, ID_CONNECT, g_font);

            make_label(hwnd, L"Участники и FFS-аутентификация", 10, 222, 520, 18, 0,
                       g_font);
            g_peers_edit = make_edit(hwnd, 10, 242, 540, 120, ID_PEERS, true, true,
                                     g_mono);
            make_button(hwnd, L"4. К аутентификации", 10, 368, 165, 30, ID_AUTH, g_font);
            make_button(hwnd, L"5. Открыть приём", 183, 368, 165, 30, ID_OPEN, g_font);
            make_button(hwnd, L"6. Закрыть приём", 356, 368, 194, 30, ID_CLOSE, g_font);

            make_label(hwnd, L"Заявки и итоги", 10, 408, 520, 18, 0, g_font);
            g_table_edit = make_edit(hwnd, 10, 428, 540, 180, ID_TABLE, true, true,
                                     g_mono);
            make_button(hwnd, L"7. Опубликовать итоги", 10, 614, 180, 32, ID_RESULTS,
                        g_font);
            make_button(hwnd, L"Атака 3: подменить итог", 198, 614, 230, 32, ID_ATTACK3,
                        g_font);

            make_label(hwnd, L"Журнал", 575, 36, 500, 18, 0, g_font);
            g_log_edit = make_edit(hwnd, 575, 56, 560, 590, ID_LOG, true, true, g_mono);
            log_text("окно организатора готово; сервер ожидается на " + g_host + ":" +
                     std::to_string(g_port));
            update_buttons();
            if (!ensure_connected()) {
                log_text("запустите auction_server.exe и нажмите «Подключиться»");
                set_status("Нет сервера. Запустите auction_server.exe и нажмите "
                           "«Подключиться».");
            }
            update_buttons();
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
                case ID_KEYS: on_generate_keys(); break;
                case ID_PUBLISH: on_publish_rules(); break;
                case ID_CONNECT:
                    ensure_connected();
                    break;
                case ID_AUTH: on_start_auth(); break;
                case ID_OPEN: on_open_bidding(); break;
                case ID_CLOSE: on_close_bidding(); break;
                case ID_RESULTS: publish_results(false); break;
                case ID_ATTACK3: on_attack3(); break;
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
            if (key == "--bind") {
                g_bind = value;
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
    wc.lpszClassName = L"AuctionOrganizerWindow";
    RegisterClassW(&wc);

    const std::wstring title = L"Организатор торгов (ОТ) — " + widen(g_bind);
    HWND hwnd = CreateWindowExW(
        0, L"AuctionOrganizerWindow", title.c_str(),
        WS_OVERLAPPEDWINDOW, 40, 40, 1165, 700, nullptr, nullptr, instance, nullptr);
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
