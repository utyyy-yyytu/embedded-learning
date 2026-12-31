#include "http_server.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cctype>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <netinet/in.h>
#include <sstream>
#include <string>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

const std::size_t kMaxHeaderBytes = 8 * 1024;
const std::size_t kMaxBodyBytes = 4 * 1024;
const std::size_t kMaxRequestBytes =
    kMaxHeaderBytes + 4 + kMaxBodyBytes;
const std::size_t kMaxConnections = 128;
const int kMaxEvents = 64;
const int kIdleTimeoutMs = 5000;

std::string lowerAscii(std::string text) {
    for (char& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

std::string trimSpaces(const std::string& text) {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return "";
    }
    const std::size_t last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

const char* reasonPhrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 202: return "Accepted";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        default: return "Error";
    }
}

std::string makeHttpResponse(const HttpServer::Response& response) {
    std::string output;
    output += "HTTP/1.1 ";
    output += std::to_string(response.status);
    output += " ";
    output += reasonPhrase(response.status);
    output += "\r\nContent-Type: ";
    output += response.content_type;
    output += "\r\nContent-Length: ";
    output += std::to_string(response.body.size());
    output += "\r\nConnection: close\r\n\r\n";
    output += response.body;
    return output;
}

bool parseUnsigned(const std::string& text, std::size_t& value) {
    if (text.empty()) {
        return false;
    }
    std::size_t result = 0;
    for (char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        const std::size_t digit = static_cast<std::size_t>(ch - '0');
        if (result > (static_cast<std::size_t>(-1) - digit) / 10) {
            return false;
        }
        result = result * 10 + digit;
    }
    value = result;
    return true;
}

bool parseRequestHead(const std::string& head, HttpServer::Request& request,
                      std::string& error) {
    const std::size_t first_end = head.find("\r\n");
    const std::string request_line =
        (first_end == std::string::npos) ? head : head.substr(0, first_end);
    std::istringstream line_stream(request_line);
    std::string version;
    std::string extra;
    if (!(line_stream >> request.method >> request.target >> version) ||
        (line_stream >> extra)) {
        error = "malformed request line";
        return false;
    }
    if (version != "HTTP/1.1" && version != "HTTP/1.0") {
        error = "unsupported HTTP version";
        return false;
    }
    if (request.method.empty() || request.target.empty() ||
        request.target[0] != '/') {
        error = "invalid request target";
        return false;
    }

    if (first_end == std::string::npos) {
        return true;
    }
    std::size_t pos = first_end + 2;
    while (pos < head.size()) {
        const std::size_t next = head.find("\r\n", pos);
        const std::string line =
            (next == std::string::npos) ? head.substr(pos)
                                        : head.substr(pos, next - pos);
        if (line.empty()) {
            break;
        }
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos || colon == 0) {
            error = "malformed header";
            return false;
        }
        std::string name = lowerAscii(trimSpaces(line.substr(0, colon)));
        const std::string value = trimSpaces(line.substr(colon + 1));
        if (name.empty() || name.find_first_of(" \t\r\n") != std::string::npos) {
            error = "malformed header name";
            return false;
        }
        if (name == "content-length" &&
            request.headers.find(name) != request.headers.end()) {
            error = "duplicate content-length";
            return false;
        }
        request.headers[name] = value;
        if (next == std::string::npos) {
            break;
        }
        pos = next + 2;
    }
    return true;
}

}  // namespace

HttpServer::HttpServer(std::string bind_address, std::uint16_t port,
                       Handler handler)
    : bind_address_(std::move(bind_address)),
      requested_port_(port),
      bound_port_(0),
      handler_(std::move(handler)),
      listen_fd_(-1),
      epoll_fd_(-1),
      wake_fd_(-1),
      running_(false) {}

HttpServer::~HttpServer() {
    stop();
}

bool HttpServer::start(std::string& error) {
    error.clear();
    if (running_.load()) {
        return true;
    }

    int listen_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
                             0);
    if (listen_fd < 0) {
        error = std::string("socket: ") + std::strerror(errno);
        return false;
    }

    int reuse = 1;
    if (::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse,
                     sizeof(reuse)) < 0) {
        error = std::string("setsockopt: ") + std::strerror(errno);
        ::close(listen_fd);
        return false;
    }

    sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(requested_port_);
    if (::inet_pton(AF_INET, bind_address_.c_str(), &address.sin_addr) != 1) {
        error = "bind address must be a numeric IPv4 address";
        ::close(listen_fd);
        return false;
    }

    if (::bind(listen_fd, reinterpret_cast<sockaddr*>(&address),
               sizeof(address)) < 0) {
        error = std::string("bind: ") + std::strerror(errno);
        ::close(listen_fd);
        return false;
    }
    if (::listen(listen_fd, 128) < 0) {
        error = std::string("listen: ") + std::strerror(errno);
        ::close(listen_fd);
        return false;
    }

    socklen_t address_length = sizeof(address);
    if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&address),
                      &address_length) == 0) {
        bound_port_ = ntohs(address.sin_port);
    } else {
        bound_port_ = requested_port_;
    }

    const int epoll_fd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd < 0) {
        error = std::string("epoll_create1: ") + std::strerror(errno);
        ::close(listen_fd);
        return false;
    }

    const int wake_fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wake_fd < 0) {
        error = std::string("eventfd: ") + std::strerror(errno);
        ::close(epoll_fd);
        ::close(listen_fd);
        return false;
    }

    epoll_event event;
    std::memset(&event, 0, sizeof(event));
    event.events = EPOLLIN;
    event.data.fd = listen_fd;
    if (::epoll_ctl(epoll_fd, EPOLL_CTL_ADD, listen_fd, &event) < 0) {
        error = std::string("epoll_ctl(listen): ") + std::strerror(errno);
        ::close(wake_fd);
        ::close(epoll_fd);
        ::close(listen_fd);
        return false;
    }
    std::memset(&event, 0, sizeof(event));
    event.events = EPOLLIN;
    event.data.fd = wake_fd;
    if (::epoll_ctl(epoll_fd, EPOLL_CTL_ADD, wake_fd, &event) < 0) {
        error = std::string("epoll_ctl(wake): ") + std::strerror(errno);
        ::close(wake_fd);
        ::close(epoll_fd);
        ::close(listen_fd);
        return false;
    }

    listen_fd_ = listen_fd;
    epoll_fd_ = epoll_fd;
    wake_fd_ = wake_fd;
    running_.store(true);
    try {
        worker_ = std::thread(&HttpServer::run, this);
    } catch (const std::exception& exception) {
        running_.store(false);
        ::close(wake_fd);
        ::close(epoll_fd);
        ::close(listen_fd);
        listen_fd_ = -1;
        epoll_fd_ = -1;
        wake_fd_ = -1;
        error = std::string("thread: ") + exception.what();
        return false;
    }
    return true;
}

void HttpServer::stop() {
    const bool was_running = running_.exchange(false);
    if (was_running && wake_fd_ >= 0) {
        const std::uint64_t one = 1;
        const ssize_t ignored = ::write(wake_fd_, &one, sizeof(one));
        (void)ignored;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (epoll_fd_ >= 0) {
        ::close(epoll_fd_);
        epoll_fd_ = -1;
    }
    if (wake_fd_ >= 0) {
        ::close(wake_fd_);
        wake_fd_ = -1;
    }
}

std::uint16_t HttpServer::boundPort() const {
    return bound_port_;
}

void HttpServer::run() {
    epoll_event events[kMaxEvents];
    while (running_.load()) {
        const int count =
            ::epoll_wait(epoll_fd_, events, kMaxEvents, 500);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        for (int i = 0; i < count; ++i) {
            const int fd = events[i].data.fd;
            const std::uint32_t flags = events[i].events;
            if (fd == wake_fd_) {
                std::uint64_t value = 0;
                while (::read(wake_fd_, &value, sizeof(value)) > 0) {
                }
                running_.store(false);
                break;
            }
            if (fd == listen_fd_) {
                acceptClients();
                continue;
            }
            if (connections_.find(fd) == connections_.end()) {
                continue;
            }
            if ((flags & EPOLLERR) != 0) {
                closeConnection(fd);
                continue;
            }
            if ((flags & EPOLLIN) != 0) {
                handleRead(fd);
                if (connections_.find(fd) == connections_.end()) {
                    continue;
                }
            }
            if ((flags & EPOLLOUT) != 0) {
                handleWrite(fd);
                if (connections_.find(fd) == connections_.end()) {
                    continue;
                }
            }
            if ((flags & EPOLLHUP) != 0) {
                closeConnection(fd);
            }
        }
        closeIdle();
    }

    for (auto& entry : connections_) {
        ::epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, entry.first, nullptr);
        ::close(entry.first);
    }
    connections_.clear();
}

void HttpServer::acceptClients() {
    for (;;) {
        const int fd =
            ::accept4(listen_fd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if (connections_.size() >= kMaxConnections) {
            ::close(fd);
            continue;
        }

        Connection connection;
        connection.last_activity = std::chrono::steady_clock::now();
        epoll_event event;
        std::memset(&event, 0, sizeof(event));
        event.events = EPOLLIN;
        event.data.fd = fd;
        if (::epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, fd, &event) < 0) {
            ::close(fd);
            continue;
        }
        connections_.emplace(fd, std::move(connection));
    }
}

void HttpServer::handleRead(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) {
        return;
    }
    Connection& connection = it->second;

    char buffer[4096];
    for (;;) {
        const ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
        if (count > 0) {
            connection.input.append(buffer, static_cast<std::size_t>(count));
            connection.last_activity = std::chrono::steady_clock::now();
            if (connection.input.size() > kMaxRequestBytes) {
                const std::size_t end =
                    connection.input.find("\r\n\r\n");
                const bool header_too_large =
                    end == std::string::npos || end > kMaxHeaderBytes;
                respondStatus(fd, header_too_large ? 431 : 413,
                              header_too_large
                                  ? "request headers too large\n"
                                  : "request too large\n");
                return;
            }
            continue;
        }
        if (count == 0) {
            connection.read_eof = true;
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        }
        closeConnection(fd);
        return;
    }

    tryProcess(fd);
    if (connections_.find(fd) == connections_.end()) {
        return;
    }
    if (connections_[fd].response_pending) {
        flushOutput(fd);
        return;
    }
    if (connections_[fd].read_eof) {
        closeConnection(fd);
    }
}

void HttpServer::handleWrite(int fd) {
    flushOutput(fd);
}

void HttpServer::tryProcess(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) {
        return;
    }
    Connection& connection = it->second;
    if (connection.response_pending) {
        return;
    }

    const std::size_t header_end = connection.input.find("\r\n\r\n");
    if (header_end == std::string::npos) {
        if (connection.input.size() > kMaxHeaderBytes) {
            respondStatus(fd, 431, "request headers too large\n");
        } else if (connection.read_eof) {
            respondStatus(fd, 400, "incomplete request\n");
        }
        return;
    }
    if (header_end > kMaxHeaderBytes) {
        respondStatus(fd, 431, "request headers too large\n");
        return;
    }

    Request request;
    std::string error;
    if (!parseRequestHead(connection.input.substr(0, header_end), request,
                          error)) {
        respondStatus(fd, 400, error + "\n");
        return;
    }

    const auto transfer_encoding = request.headers.find("transfer-encoding");
    if (transfer_encoding != request.headers.end() &&
        lowerAscii(transfer_encoding->second) != "identity") {
        respondStatus(fd, 501, "transfer-encoding is not supported\n");
        return;
    }

    std::size_t content_length = 0;
    const auto content_length_it = request.headers.find("content-length");
    if (content_length_it != request.headers.end()) {
        if (!parseUnsigned(trimSpaces(content_length_it->second),
                           content_length)) {
            respondStatus(fd, 400, "invalid content-length\n");
            return;
        }
        if (content_length > kMaxBodyBytes) {
            respondStatus(fd, 413, "request body too large\n");
            return;
        }
    } else if (request.method == "POST") {
        respondStatus(fd, 411, "content-length required\n");
        return;
    }

    const std::size_t body_start = header_end + 4;
    if (connection.input.size() < body_start + content_length) {
        if (connection.read_eof) {
            respondStatus(fd, 400, "incomplete request body\n");
        }
        return;
    }
    request.body = connection.input.substr(body_start, content_length);

    if (request.target == "/health") {
        if (request.method == "GET") {
            respondStatus(fd, 200, "ok\n");
        } else {
            respondStatus(fd, 405, "method not allowed\n");
        }
        return;
    }
    if (request.target == "/ingest") {
        if (request.method != "POST") {
            respondStatus(fd, 405, "method not allowed\n");
            return;
        }
        Response response;
        try {
            response = handler_(request);
        } catch (...) {
            response = Response(500, "text/plain; charset=utf-8",
                                "internal error\n");
        }
        respond(fd, response);
        return;
    }
    respondStatus(fd, 404, "not found\n");
}

void HttpServer::respond(int fd, const Response& response) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) {
        return;
    }
    it->second.output = makeHttpResponse(response);
    it->second.response_pending = true;

    epoll_event event;
    std::memset(&event, 0, sizeof(event));
    event.events = EPOLLOUT;
    event.data.fd = fd;
    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_MOD, fd, &event) < 0) {
        closeConnection(fd);
        return;
    }
    flushOutput(fd);
}

void HttpServer::respondStatus(int fd, int status, const std::string& body) {
    respond(fd, Response(status, "text/plain; charset=utf-8", body));
}

void HttpServer::flushOutput(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) {
        return;
    }
    Connection& connection = it->second;
    for (;;) {
        if (connection.output.empty()) {
            closeConnection(fd);
            return;
        }
        const ssize_t count =
            ::send(fd, connection.output.data(), connection.output.size(),
                   MSG_NOSIGNAL);
        if (count > 0) {
            connection.output.erase(0, static_cast<std::size_t>(count));
            connection.last_activity = std::chrono::steady_clock::now();
            if (connection.output.empty()) {
                closeConnection(fd);
                return;
            }
            continue;
        }
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        closeConnection(fd);
        return;
    }
}

void HttpServer::closeConnection(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) {
        return;
    }
    ::epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    connections_.erase(it);
}

void HttpServer::closeIdle() {
    const auto now = std::chrono::steady_clock::now();
    for (auto it = connections_.begin(); it != connections_.end();) {
        const auto idle =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - it->second.last_activity)
                .count();
        if (idle > kIdleTimeoutMs) {
            ::epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, it->first, nullptr);
            ::close(it->first);
            it = connections_.erase(it);
        } else {
            ++it;
        }
    }
}