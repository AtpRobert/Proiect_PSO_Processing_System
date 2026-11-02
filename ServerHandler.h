#pragma once

#include <queue>
#include <vector>
#include <cstdint>
#include <nlohmann/json.hpp>
#include "Agent.h"

class ServerHandler {
private:
    int server_fd = -1;
    std::uint16_t port;
    int next_agent_id = 1;
    int next_job_id = 1;

    std::vector<Agent> agents;
    std::vector<Job> jobs;
    std::queue<int> job_queue;

    nlohmann::json handleRequest(const nlohmann::json& request);
    bool receiveLine(int client_fd, std::string& line);
    bool sendAll(int client_fd, const std::string& data);

public:
    explicit ServerHandler(std::uint16_t port = 8080);
    ~ServerHandler();

    bool start();
    void run();
    void stop();

    //to implement : heartbeat
    //and json
    //and the rest of stuff - Antip
};
