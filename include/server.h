#pragma once

#include <memory>
#include <string>

class Server {
public:
    Server(std::string bind_address, int port, int timeout_seconds);
    ~Server();

    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    int run();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
