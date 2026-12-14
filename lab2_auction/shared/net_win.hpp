// net_win.hpp - TCP-сокеты для протокола торгов (одна строка = одно сообщение).
#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <memory>
#include <string>

namespace auction {

// Инициализация WinSock на процесс. Возвращает false и текст ошибки при сбое.
bool net_init(std::string& error);
void net_cleanup();

class TcpSocket {
public:
    TcpSocket() = default;
    ~TcpSocket();

    TcpSocket(const TcpSocket&) = delete;
    TcpSocket& operator=(const TcpSocket&) = delete;

    // Подключение к host:port. bind_ip (необязательно) задаёт локальный
    // адрес устройства - так сервер видит у каждого участника свой IP.
    bool connect_to(const std::string& host, int port, const std::string& bind_ip,
                    std::string& error);

    // Сервер: слушать порт на всех интерфейсах.
    bool start_listen(int port, std::string& error);

    // Сервер: принять клиента; peer_ip заполняется адресом клиента.
    std::unique_ptr<TcpSocket> accept_client(std::string& peer_ip);

    bool send_line(const std::string& line);
    // Блокирующее чтение одной строки; false - соединение закрыто.
    bool recv_line(std::string& line);

    void close();
    bool valid() const { return sock_ != INVALID_SOCKET; }
    SOCKET handle() const { return sock_; }

private:
    explicit TcpSocket(SOCKET sock) : sock_(sock) {}

    SOCKET sock_ = INVALID_SOCKET;
    std::string partial_;
};

}  // namespace auction
