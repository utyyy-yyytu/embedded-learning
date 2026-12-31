#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>

class HttpServer {
public:
    struct Request {
        std::string method;
        std::string target;
        std::map<std::string, std::string> headers;
        std::string body;
    };

    struct Response {
        int status;
        std::string content_type;
        std::string body;

        Response(int code = 500,
                 const std::string& type = "text/plain; charset=utf-8",
                 const std::string& text = "")
            : status(code), content_type(type), body(text) {}
    };

    using Handler = std::function<Response(const Request&)>;

    HttpServer(std::string bind_address, std::uint16_t port, Handler handler);
    ~HttpServer();

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    // Binds the listening socket synchronously, then starts the epoll thread.
    bool start(std::string& error);
    void stop();
    std::uint16_t boundPort() const;

private:
    struct Connection {
        std::string input;
        std::string output;
        bool read_eof = false;
        bool response_pending = false;
        std::chrono::steady_clock::time_point last_activity;
    };

    void run();
    void acceptClients();
    void handleRead(int fd);
    void handleWrite(int fd);
    void tryProcess(int fd);
    void respond(int fd, const Response& response);
    void respondStatus(int fd, int status, const std::string& body);
    void flushOutput(int fd);
    void closeConnection(int fd);
    void closeIdle();

    std::string bind_address_;
    std::uint16_t requested_port_;
    std::uint16_t bound_port_;
    Handler handler_;
    int listen_fd_;
    int epoll_fd_;
    int wake_fd_;
    std::atomic<bool> running_;
    std::thread worker_;
    std::unordered_map<int, Connection> connections_;
};