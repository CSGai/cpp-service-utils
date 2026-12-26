#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

struct HttpRequest
{
    std::string path;

    // header names in lower case
    std::map<std::string, std::string> headers;
    std::string body;
};

struct HttpReply
{
    int status = 200;
    std::map<std::string, std::string> headers;
    std::string body;
};

/// a small HTTP server on 127.0.0.1; its port refuses connections until listen() is called
class LoopbackServer
{
public:
#ifdef _WIN32
    using Socket = SOCKET;
#else
    using Socket = int;
#endif

    using Handler = std::function<HttpReply(const HttpRequest&)>;

    /// @param handler answers each request on the connection's own thread
    /// @param listen_now false leaves the port bound but refusing
    explicit LoopbackServer(Handler handler, bool listen_now = true) : handler_(std::move(handler))
    {
#ifdef _WIN32
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

        socket_ = ::socket(AF_INET, SOCK_STREAM, 0);

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(socket_, reinterpret_cast<sockaddr*>(&address), sizeof(address));

        socklen_t size = sizeof(address);
        ::getsockname(socket_, reinterpret_cast<sockaddr*>(&address), &size);
        port_ = ntohs(address.sin_port);

        if (listen_now)
            listen();
    }

    ~LoopbackServer()
    {
        closing_ = true;

        if (acceptor_.joinable())
            acceptor_.join();

        for (std::thread& connection : connections_)
            connection.join();

        close_socket(socket_);

#ifdef _WIN32
        WSACleanup();
#endif
    }

    LoopbackServer(const LoopbackServer&) = delete;
    LoopbackServer& operator=(const LoopbackServer&) = delete;

    void listen()
    {
        ::listen(socket_, 16);
        acceptor_ = std::thread([this] { accept_until_closed(); });
    }

    std::string url(const std::string& path) const
    {
        return "http://127.0.0.1:" + std::to_string(port_) + path;
    }

    /// whether the server is shutting down, so a handler holding an answer can let go
    bool closing() const
    {
        return closing_;
    }

private:
    Handler handler_;
    Socket socket_;
    int port_ = 0;
    std::atomic<bool> closing_{false};
    std::thread acceptor_;
    std::vector<std::thread> connections_;

    void accept_until_closed()
    {
        while (!closing_)
        {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(socket_, &readable);
            timeval wait{0, 50000};

            if (::select(static_cast<int>(socket_) + 1, &readable, nullptr, nullptr, &wait) <= 0)
                continue;

            const Socket client = ::accept(socket_, nullptr, nullptr);
            connections_.emplace_back([this, client] { serve(client); });
        }
    }

    void serve(Socket client)
    {
        std::string received;
        size_t header_end = std::string::npos;

        while ((header_end = received.find("\r\n\r\n")) == std::string::npos)
        {
            if (!read_some(client, received))
                return close_socket(client);
        }

        HttpRequest request = parse_head(received.substr(0, header_end));
        request.body = received.substr(header_end + 4);

        const size_t length = request.headers.count("content-length") ? std::stoul(request.headers["content-length"]) : 0;

        if (request.headers.count("expect") && request.body.size() < length)
            send_all(client, "HTTP/1.1 100 Continue\r\n\r\n");

        while (request.body.size() < length)
        {
            if (!read_some(client, request.body))
                return close_socket(client);
        }

        const HttpReply reply = handler_(request);

        std::string answer = "HTTP/1.1 " + std::to_string(reply.status) + " Answer\r\n";
        for (const auto& [name, value] : reply.headers)
            answer += name + ": " + value + "\r\n";

        answer += "Content-Length: " + std::to_string(reply.body.size()) + "\r\nConnection: close\r\n\r\n" + reply.body;

        send_all(client, answer);
        close_socket(client);
    }

    static HttpRequest parse_head(const std::string& head)
    {
        HttpRequest request;

        const size_t path_start = head.find(' ') + 1;
        request.path = head.substr(path_start, head.find(' ', path_start) - path_start);

        for (size_t line = head.find("\r\n"); line != std::string::npos; line = head.find("\r\n", line + 2))
        {
            const size_t end = std::min(head.find("\r\n", line + 2), head.size());
            const std::string field = head.substr(line + 2, end - line - 2);
            const size_t colon = field.find(':');

            std::string name = field.substr(0, colon);
            for (char& letter : name)
                letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));

            request.headers[name] = field.substr(std::min(field.find_first_not_of(' ', colon + 1), field.size()));
        }

        return request;
    }

    static bool read_some(Socket client, std::string& into)
    {
        char buffer[4096];
        const int count = static_cast<int>(::recv(client, buffer, sizeof(buffer), 0));

        if (count <= 0)
            return false;

        into.append(buffer, count);

        return true;
    }

    // a client that aborted has closed its end, which must not raise SIGPIPE
    static void send_all(Socket client, const std::string& data)
    {
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif

        ::send(client, data.data(), static_cast<int>(data.size()), flags);
    }

    static void close_socket(Socket socket)
    {
#ifdef _WIN32
        ::closesocket(socket);
#else
        ::close(socket);
#endif
    }
};
