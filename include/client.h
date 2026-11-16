#pragma once

#include "common.h"

#include <string>

class Client {
public:
    Client();
    int run(int argc, char** argv);

private:
    void print_usage() const;
    std::string get(const pso::Json& json, const std::string& key,
                    const std::string& fallback = "-") const;
    void print_response(const pso::Json& json) const;
    void print_agents(const pso::Json& response) const;
    void print_jobs(const pso::Json& response) const;

    std::string host_;
    int port_;
};
