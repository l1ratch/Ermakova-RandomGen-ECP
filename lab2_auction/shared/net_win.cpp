#include "net_win.hpp"

#include <cstring>

namespace auction {
namespace {

bool resolve_ipv4(const std::string& host, in_addr& address) {
    std::string text = host;
    if (text == "localhost") {
        text = "127.0.0.1";
    }
    return InetPtonA(AF_INET, text.c_str(), &address) == 1;
}

}  // namespace

bool net_init(std::string& error) {
    WSADATA data;
    const int result = WSAStartup(MAKEWORD(2, 2), &data);
    if (result != 0) {
        error = "WSAStartup: код " + std::to_string(result);
        return false;
    }
    return true;
}

void net_cleanup() {
    WSACleanup();
}

TcpSocket::~TcpSocket() {
    close();
}

bool TcpSocket::connect_to(const std::string& host, int port, const std::string& bind_ip,
                           std::string& error) {
    close();

    in_addr address{};
    if (!resolve_ipv4(host, address)) {
        error = "неверный адрес сервера: " + host;
        return false;
    }

    sock_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock_ == INVALID_SOCKET) {
        error = "socket() не создан";
        return false;
    }

    if (!bind_ip.empty()) {
        in_addr local{};
        if (!resolve_ipv4(bind_ip, local)) {
            error = "неверный локальный адрес: " + bind_ip;
            close();
            return false;
        }
        sockaddr_in local_address{};
        local_address.sin_family = AF_INET;
        local_address.sin_addr = local;
        local_address.sin_port = 0;
        if (::bind(sock_, reinterpret_cast<sockaddr*>(&local_address),
                   sizeof(local_address)) == SOCKET_ERROR) {
            error = "не удалось занять локальный адрес " + bind_ip +
                    " (код " + std::to_string(WSAGetLastError()) + ")";
            close();
            return false;
        }
    }

    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_addr = address;
    server.sin_port = htons(static_cast<unsigned short>(port));
    if (::connect(sock_, reinterpret_cast<sockaddr*>(&server), sizeof(server)) ==
        SOCKET_ERROR) {
        error = "нет соединения с " + host + ":" + std::to_string(port) +
                " (код " + std::to_string(WSAGetLastError()) + ")";
        close();
        return false;
    }

    partial_.clear();
    return true;
}

bool TcpSocket::start_listen(int port, std::string& error) {
    close();

    sock_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock_ == INVALID_SOCKET) {
        error = "socket() не создан";
        return false;
    }

    BOOL yes = TRUE;
    ::setsockopt(sock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes),
                 sizeof(yes));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(static_cast<unsigned short>(port));
    if (::bind(sock_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ==
        SOCKET_ERROR) {
        error = "порт " + std::to_string(port) + " занят (код " +
                std::to_string(WSAGetLastError()) + ")";
        close();
        return false;
    }
    if (::listen(sock_, SOMAXCONN) == SOCKET_ERROR) {
        error = "listen() не удался";
        close();
        return false;
    }
    return true;
}

std::unique_ptr<TcpSocket> TcpSocket::accept_client(std::string& peer_ip) {
    sockaddr_in address{};
    int length = sizeof(address);
    const SOCKET client =
        ::accept(sock_, reinterpret_cast<sockaddr*>(&address), &length);
    if (client == INVALID_SOCKET) {
        return nullptr;
    }
    char text[64] = {0};
    InetNtopA(AF_INET, &address.sin_addr, text, sizeof(text));
    peer_ip = text;
    return std::unique_ptr<TcpSocket>(new TcpSocket(client));
}

bool TcpSocket::send_line(const std::string& line) {
    if (!valid()) {
        return false;
    }
    std::string data = line;
    data += '\n';
    size_t sent = 0;
    while (sent < data.size()) {
        const int result = ::send(sock_, data.data() + sent,
                                  static_cast<int>(data.size() - sent), 0);
        if (result <= 0) {
            return false;
        }
        sent += static_cast<size_t>(result);
    }
    return true;
}

bool TcpSocket::recv_line(std::string& line) {
    if (!valid()) {
        return false;
    }
    for (;;) {
        const size_t newline = partial_.find('\n');
        if (newline != std::string::npos) {
            line = partial_.substr(0, newline);
            partial_.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return true;
        }

        char buffer[4096];
        const int received = ::recv(sock_, buffer, sizeof(buffer), 0);
        if (received <= 0) {
            close();
            return false;
        }
        partial_.append(buffer, static_cast<size_t>(received));
    }
}

void TcpSocket::close() {
    if (sock_ != INVALID_SOCKET) {
        ::shutdown(sock_, SD_BOTH);
        ::closesocket(sock_);
        sock_ = INVALID_SOCKET;
    }
    partial_.clear();
}

}  // namespace auction
