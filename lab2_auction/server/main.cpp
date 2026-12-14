// auction_server.cpp - сетевой брокер торгов.
//
// Сервер не хранит закрытый ключ d и не видит открытых ставок. Его задачи:
//   * реестр допущенных участников (публикует организатор);
//   * фазы торгов (регистрация -> аутентификация -> приём заявок -> итоги);
//   * пересылка сообщений между организатором и участниками;
//   * журнал подключений и отказов (атака "сторонний пользователь").
#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../shared/json_lite.hpp"
#include "../shared/net_win.hpp"

using auction::Json;
using auction::TcpSocket;

namespace {

struct Client {
    std::unique_ptr<TcpSocket> socket;
    std::string id;
    std::string role;  // "organizer" | "participant"
    std::string ip;
    std::mutex send_mutex;

    bool send(const Json& message) {
        std::lock_guard<std::mutex> lock(send_mutex);
        return socket && socket->send_line(message.dump());
    }
};

std::mutex g_mutex;
std::shared_ptr<Client> g_organizer;
std::map<std::string, std::shared_ptr<Client>> g_participants;
std::set<std::string> g_whitelist;
std::string g_phase = "none";
Json g_last_params;
bool g_has_params = false;
int g_port = 5050;

std::mutex g_log_mutex;

std::string now_text() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", local.tm_hour, local.tm_min,
                  local.tm_sec);
    return buffer;
}

void log_line(const std::string& text) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    std::cout << "[" << now_text() << "] " << text << std::endl;
}

std::string short_hex(const std::string& hex) {
    if (hex.size() <= 20) {
        return hex;
    }
    return hex.substr(0, 20) + "...";
}

std::vector<std::shared_ptr<Client>> participant_list() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<std::shared_ptr<Client>> list;
    list.reserve(g_participants.size());
    for (const auto& item : g_participants) {
        list.push_back(item.second);
    }
    return list;
}

void send_error(const std::shared_ptr<Client>& client, const std::string& code,
                const std::string& text) {
    Json message("error");
    message.set("code", code);
    message.set("text", text);
    client->send(message);
}

std::string describe(const Json& message) {
    const std::string type = message.type();
    if (type == "bid") {
        return "bid f=" + short_hex(message.get("f"));
    }
    if (type == "register") {
        return "register";
    }
    if (type == "params") {
        return "params (e,n)";
    }
    if (type == "phase") {
        return "phase=" + message.get("name");
    }
    if (type == "registry") {
        return "registry " + message.get("id");
    }
    if (type == "results") {
        return "results " + message.get("id");
    }
    if (type == "results_done") {
        return "results_done winner=" + message.get("winner");
    }
    if (type == "bid_ack") {
        return "bid_ack " + message.get("id") + " ok=" + message.get("ok");
    }
    if (type.rfind("ffs", 0) == 0) {
        return type + " round=" + message.get("round");
    }
    return type;
}

bool phase_allows(const std::string& type) {
    if (type == "register") {
        return g_phase == "registration";
    }
    if (type.rfind("ffs", 0) == 0) {
        return g_phase == "auth";
    }
    if (type == "bid") {
        return g_phase == "bidding";
    }
    return true;  // notice/прочие сообщения пропускаем
}

void handle_organizer(const std::shared_ptr<Client>& client, const Json& message) {
    const std::string type = message.type();

    if (type == "allow") {
        const std::string id = message.get("id");
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_whitelist.insert(id);
        }
        log_line("ОТ добавил в реестр: " + id);
        return;
    }

    if (type == "phase") {
        const std::string name = message.get("name");
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_phase = name;
        }
        log_line("ФАЗА: " + name);
        for (const auto& participant : participant_list()) {
            participant->send(message);
        }
        return;
    }

    if (type == "params") {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_last_params = message;
            g_has_params = true;
        }
    }

    const std::string to = message.get("to");
    if (!to.empty()) {
        std::shared_ptr<Client> target;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            const auto it = g_participants.find(to);
            if (it != g_participants.end()) {
                target = it->second;
            }
        }
        if (target) {
            target->send(message);
            log_line("ОТ -> " + to + ": " + describe(message));
        } else {
            log_line("ОТ -> " + to + ": нет такого участника, сообщение отброшено");
        }
        return;
    }

    const auto list = participant_list();
    for (const auto& participant : list) {
        participant->send(message);
    }
    log_line("ОТ -> все (" + std::to_string(list.size()) + "): " + describe(message));
}

void handle_participant(const std::shared_ptr<Client>& client, const Json& message) {
    const std::string type = message.type();

    if (!phase_allows(type)) {
        Json error("error");
        error.set("code", "phase");
        error.set("text", "действие \"" + type + "\" недоступно в фазе " + g_phase);
        client->send(error);
        log_line("ОТКЛОНЕНО (" + client->id + "): " + type + " в фазе " + g_phase);
        return;
    }

    std::shared_ptr<Client> organizer;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        organizer = g_organizer;
    }
    if (!organizer) {
        Json error("error");
        error.set("code", "no_organizer");
        error.set("text", "организатор ещё не подключился");
        client->send(error);
        return;
    }
    Json relay = message;
    relay.set("from", client->id);
    relay.set("ip", client->ip);
    organizer->send(relay);
    log_line(client->id + " -> ОТ: " + describe(message));
}

void serve_client(std::unique_ptr<TcpSocket> socket, const std::string& peer_ip) {
    auto client = std::make_shared<Client>();
    client->socket = std::move(socket);
    client->ip = peer_ip;

    std::string line;
    if (!client->socket->recv_line(line)) {
        return;
    }
    Json hello;
    if (!Json::parse(line, hello) || hello.type() != "hello") {
        send_error(client, "protocol", "первое сообщение должно быть hello");
        return;
    }

    const std::string role = hello.get("role");
    const std::string id = hello.get("id");
    client->role = role;
    client->id = id;

    if (role == "organizer") {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_organizer = client;
        }
        log_line("ОРГАНИЗАТОР подключился с " + peer_ip);
    } else if (role == "participant") {
        bool allowed = false;
        bool closed = false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            closed = g_whitelist.empty();
            allowed = g_whitelist.count(id) != 0;
        }
        if (!allowed) {
            const std::string code = closed ? "closed" : "not_allowed";
            const std::string text =
                closed ? "реестр участников ещё не опубликован"
                       : "участник \"" + id + "\" отсутствует в реестре торгов";
            send_error(client, code, text);
            log_line("ОТКАЗ: посторонний \"" + id + "\" с IP " + peer_ip + " - " + text);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_participants[id] = client;
        }
        log_line("УЧАСТНИК " + id + " подключился с IP " + peer_ip);
    } else {
        send_error(client, "role", "неизвестная роль: " + role);
        return;
    }

    Json ok("hello_ok");
    ok.set("id", id);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        ok.set("phase", g_phase);
    }
    client->send(ok);

    if (client->role == "participant") {
        Json params_copy;
        bool has_params = false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            has_params = g_has_params;
            params_copy = g_last_params;
        }
        if (has_params) {
            client->send(params_copy);  // опоздавший участник получает правила
        }
    }

    while (client->socket->recv_line(line)) {
        Json message;
        if (!Json::parse(line, message)) {
            send_error(client, "protocol", "не разобран JSON");
            continue;
        }
        if (client->role == "organizer") {
            handle_organizer(client, message);
        } else {
            handle_participant(client, message);
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_organizer == client) {
            g_organizer.reset();
        }
        const auto it = g_participants.find(client->id);
        if (it != g_participants.end() && it->second == client) {
            g_participants.erase(it);
        }
    }
    log_line("ОТКЛЮЧИЛСЯ " + client->role + " " + client->id + " (" + peer_ip + ")");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        g_port = std::atoi(argv[1]);
    }
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    std::string error;
    if (!auction::net_init(error)) {
        std::cout << "Ошибка сети: " << error << std::endl;
        return 1;
    }

    TcpSocket listener;
    if (!listener.start_listen(g_port, error)) {
        std::cout << "Не удалось открыть порт " << g_port << ": " << error << std::endl;
        auction::net_cleanup();
        return 1;
    }

    std::cout << "==============================================" << std::endl;
    std::cout << " СЕРВЕР ЭЛЕКТРОННЫХ ТОРГОВ" << std::endl;
    std::cout << " слушает 0.0.0.0:" << g_port << std::endl;
    std::cout << " организатор и участники подключаются сюда" << std::endl;
    std::cout << "==============================================" << std::endl;

    for (;;) {
        std::string peer_ip;
        std::unique_ptr<TcpSocket> client = listener.accept_client(peer_ip);
        if (!client) {
            continue;
        }
        std::thread(serve_client, std::move(client), peer_ip).detach();
    }

    auction::net_cleanup();
    return 0;
}
