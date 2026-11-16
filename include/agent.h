#pragma once

#include <string>

class Agent {
public:
    Agent();
    int run(int argc, char** argv);

private:
    int run_worker();

    std::string host_;
    std::string name_;
    std::string tag_csv_;
    int port_;
    int heartbeat_seconds_;
};
