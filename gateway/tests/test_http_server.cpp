#include "http_server.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace {

int connectTo(std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    timeval timeout;
    std::memset(&timeout, 0, sizeof(timeout));
    timeout.tv_sec = 2;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) {
        ::close(fd);
        return -1;
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&address),
                  sizeof(address)) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool sendAll(int fd, const std::string& data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n =
            ::send(fd, data.data() + offset, data.size() - offset,
                   MSG_NOSIGNAL);
        if (n > 0) {
            offset += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

std::string receiveAll(int fd) {
    std::string output;
    char buffer[4096];
    for (;;) {
        const ssize_t n = ::recv(fd, buffer, sizeof(buffer), 0);
        if (n > 0) {
            output.append(buffer, static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    return output;
}

std::string requestOnce(std::uint16_t port, const std::string& request) {
    const int fd = connectTo(port);
    assert(fd >= 0);
    const bool sent = sendAll(fd, request);
    assert(sent);
    ::shutdown(fd, SHUT_WR);
    const std::string response = receiveAll(fd);
    ::close(fd);
    return response;
}

bool startsWith(const std::string& text, const std::string& prefix) {
    return text.compare(0, prefix.size(), prefix) == 0;
}

}  // namespace

int main() {
    std::atomic<int> ingest_count(0);
    HttpServer server(
        "127.0.0.1", 0,
        [&ingest_count](const HttpServer::Request& request) {
            assert(request.method == "POST");
            assert(request.target == "/ingest");
            ingest_count.fetch_add(1);
            return HttpServer::Response(202, "text/plain; charset=utf-8",
                                        "accepted\n");
        });

    std::string error;
    if (!server.start(error)) {
        std::cerr << "server start failed: " << error << '\n';
        return 1;
    }
    const std::uint16_t port = server.boundPort();
    assert(port != 0);

    {
        const std::string response = requestOnce(
            port, "GET /health HTTP/1.1\r\nHost: localhost\r\n\r\n");
        assert(startsWith(response, "HTTP/1.1 200 OK"));
        assert(response.find("\r\n\r\nok\n") != std::string::npos);
    }

    {
        const std::string body =
            "source=http.sensor&metric=temperature&value=26.5";
        const std::string request =
            "POST /ingest HTTP/1.1\r\nHost: localhost\r\n"
            "Content-Type: application/x-www-form-urlencoded\r\n"
            "Content-Length: " +
            std::to_string(body.size()) + "\r\n\r\n" + body;
        const std::string response = requestOnce(port, request);
        assert(startsWith(response, "HTTP/1.1 202 Accepted"));
        assert(ingest_count.load() == 1);

        // The same request, split across two sends.
        const int fd = connectTo(port);
        assert(fd >= 0);
        const bool first_sent = sendAll(fd, request.substr(0, 24));
        assert(first_sent);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const bool second_sent = sendAll(fd, request.substr(24));
        assert(second_sent);
        ::shutdown(fd, SHUT_WR);
        const std::string split_response = receiveAll(fd);
        ::close(fd);
        assert(startsWith(split_response, "HTTP/1.1 202 Accepted"));
        assert(ingest_count.load() == 2);
    }

    {
        const std::string response = requestOnce(
            port, "GET /health BAD\r\nHost: localhost\r\n\r\n");
        assert(startsWith(response, "HTTP/1.1 400 Bad Request"));
    }

    {
        const std::string response = requestOnce(
            port, "GET /missing HTTP/1.1\r\nHost: localhost\r\n\r\n");
        assert(startsWith(response, "HTTP/1.1 404 Not Found"));
    }

    {
        const int slow_fd = connectTo(port);
        assert(slow_fd >= 0);
        const bool slow_sent =
            sendAll(slow_fd,
                    "POST /ingest HTTP/1.1\r\nHost: localhost\r\n"
                    "Content-Length: 10\r\n\r\n");
        assert(slow_sent);

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto begin = std::chrono::steady_clock::now();
        const std::string response = requestOnce(
            port, "GET /health HTTP/1.1\r\nHost: localhost\r\n\r\n");
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - begin)
                .count();
        ::close(slow_fd);

        assert(startsWith(response, "HTTP/1.1 200 OK"));
        assert(elapsed < 1000);
    }

    server.stop();
    std::cout << "http_server tests passed\n";
    return 0;
}