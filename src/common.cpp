// Shared JSON, TCP socket, and RPC helpers used by the client, server, and agent.
#include "common.h"

#include <boost/property_tree/json_parser.hpp>

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace pso {

Json parse(const std::string& line) {
    Json json;
    std::istringstream input(line);
    boost::property_tree::read_json(input, json);
    return json;
}

std::string dump(const Json& object) {
    std::ostringstream output;
    boost::property_tree::write_json(output, object, false);

    std::string result = output.str();
    if (!result.empty() && result.back() == '\n') {
        result.pop_back();
    }
    return result;
}

Json error(const std::string& message) {
    Json result;
    result.put("status", "error");
    result.put("error", message);
    return result;
}

Json response(const std::string& status) {
    Json result;
    result.put("status", status);
    return result;
}

Json arr(const std::vector<std::string>& values) {
    Json result;
    for (const auto& value : values) {
        Json item;
        item.put("", value);
        result.push_back({"", item});
    }
    return result;
}

std::vector<std::string> tags(const Json& data, const std::string& key) {
    std::vector<std::string> result;
    const auto values = data.get_child_optional(key);
    if (!values) {
        return result;
    }

    for (const auto& item : *values) {
        result.push_back(item.second.get_value<std::string>());
    }
    return result;
}

void close_fd(int fd) {
    if (fd >= 0) {
        ::close(fd);
    }
}

void set_timeout(int fd, int seconds) {
    const timeval timeout{seconds, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
}

int connect_to(const std::string& host, uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* addresses = nullptr;
    const std::string service = std::to_string(port);
    if (getaddrinfo(host.c_str(), service.c_str(), &hints, &addresses) != 0) {
        return -1;
    }

    int socket_fd = -1;
    for (auto* address = addresses; address; address = address->ai_next) {
        socket_fd = ::socket(address->ai_family, address->ai_socktype,
                             address->ai_protocol);
        if (socket_fd < 0) {
            continue;
        }

        set_timeout(socket_fd);
        if (::connect(socket_fd, address->ai_addr, address->ai_addrlen) == 0) {
            break;
        }

        close_fd(socket_fd);
        socket_fd = -1;
    }

    freeaddrinfo(addresses);
    return socket_fd;
}

int listen_on(const std::string& host, uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    addrinfo* addresses = nullptr;
    const std::string service = std::to_string(port);
    const char* address = (host == "0.0.0.0" || host == "*")
                              ? nullptr
                              : host.c_str();
    if (getaddrinfo(address, service.c_str(), &hints, &addresses) != 0) {
        return -1;
    }

    int socket_fd = -1;
    for (auto* candidate = addresses; candidate;
         candidate = candidate->ai_next) {
        socket_fd = ::socket(candidate->ai_family, candidate->ai_socktype,
                             candidate->ai_protocol);
        if (socket_fd < 0) {
            continue;
        }

        int reuse_address = 1;
        setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse_address,
                   sizeof(reuse_address));
        if (::bind(socket_fd, candidate->ai_addr, candidate->ai_addrlen) == 0 &&
            ::listen(socket_fd, 64) == 0) {
            break;
        }

        close_fd(socket_fd);
        socket_fd = -1;
    }

    freeaddrinfo(addresses);
    return socket_fd;
}

bool send_line(int fd, const std::string& line) {
    const std::string message = line + "\n";
    std::size_t sent = 0;

    while (sent < message.size()) {
        const ssize_t count =
            ::send(fd, message.data() + sent, message.size() - sent,
                   MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        sent += static_cast<std::size_t>(count);
    }

    return true;
}

bool receive_line(int fd, std::string& output, std::size_t limit) {
    output.clear();

    while (output.size() < limit) {
        char character;
        const ssize_t count = ::recv(fd, &character, 1, 0);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        if (character == '\n') {
            return true;
        }

        output += character;
    }

    return false;
}

std::string token() {
    const char* value = std::getenv("PSO_TOKEN");
    return value ? value : "";
}

Json rpc(const std::string& host, uint16_t port, Json request) {
    if (!token().empty()) {
        request.put("token", token());
    }

    const int socket_fd = connect_to(host, port);
    if (socket_fd < 0) {
        throw std::runtime_error("Cannot connect to " + host + ":" +
                                 std::to_string(port));
    }

    std::string response_line;
    const bool success =
        send_line(socket_fd, dump(request)) &&
        receive_line(socket_fd, response_line);
    close_fd(socket_fd);

    if (!success) {
        throw std::runtime_error("No server response");
    }
    return parse(response_line);
}

std::string now_string() {
    const auto current_time = std::time(nullptr);
    std::ostringstream output;
    output << std::put_time(std::localtime(&current_time), "%Y-%m-%d %H:%M:%S");
    return output.str();
}

}  // namespace pso
