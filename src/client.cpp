// Implements the command-line interface for submitting and monitoring jobs.
#include "client.h"
#include "common.h"

#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

using namespace pso;

void Client::print_usage() const {
    std::cout << R"(PSO CLI - Linux terminal client
Usage: pso_client [--host SERVER_IP] [--port 50067] COMMAND [options]
Commands:
  submit TYPE PAYLOAD [--priority N] [--cpu N] [--ram MB] [--tags a,b]
  status JOB_ID
  cancel JOB_ID
  jobs
  agents
  help
Types: sleep, sum, uppercase, fibonacci, factorial, prime, lowercase, word_count, sort
Examples:
  pso_client submit sort '7,1,4'
  pso_client submit sleep 5 --priority 10
  pso_client submit sum '2,3,5' --tags math
  pso_client submit uppercase 'hello world'
  pso_client status 1
  pso_client cancel 2
)";
}

std::string Client::get(const Json& json, const std::string& key,
                        const std::string& fallback) const {
    return json.get<std::string>(key, fallback);
}

void Client::print_response(const Json& json) const {
    for (const auto& [key, node] : json) {
        if (node.empty()) {
            std::cout << "  " << key << ": " << node.data() << '\n';
        }
    }
}

void Client::print_agents(const Json& response) const {
    std::cout << std::left << std::setw(6) << "ID" << std::setw(22) << "NAME"
              << std::setw(10) << "STATE" << std::setw(8) << "CPU"
              << std::setw(12) << "RAM(MB)" << std::setw(9) << "JOB"
              << "TAGS\n";

    const auto agents = response.get_child_optional("agents");
    if (!agents) {
        return;
    }

    for (const auto& item : *agents) {
        const auto& agent = item.second;
        std::string agent_tags;
        if (const auto tags = agent.get_child_optional("tags")) {
            for (const auto& tag : *tags) {
                if (!agent_tags.empty()) {
                    agent_tags += ',';
                }
                agent_tags += tag.second.data();
            }
        }

        std::cout << std::setw(6) << get(agent, "agent_id")
                  << std::setw(22) << get(agent, "name") << std::setw(10)
                  << get(agent, "state") << std::setw(8)
                  << get(agent, "cpu_cores") << std::setw(12)
                  << get(agent, "ram_mb") << std::setw(9)
                  << get(agent, "job_id") << agent_tags << '\n';
    }
}

void Client::print_jobs(const Json& response) const {
    std::cout << std::left << std::setw(7) << "ID" << std::setw(13) << "STATE"
              << std::setw(12) << "TYPE" << std::setw(10) << "PRIORITY"
              << std::setw(9) << "AGENT" << std::setw(10) << "ATTEMPT" << "PROGRESS\n";

    const auto jobs = response.get_child_optional("jobs");
    if (!jobs) {
        return;
    }

    for (const auto& item : *jobs) {
        const auto& job = item.second;
        std::cout << std::setw(7) << get(job, "job_id") << std::setw(13)
                  << get(job, "state") << std::setw(12) << get(job, "type")
                  << std::setw(10) << get(job, "priority") << std::setw(9)
                  << get(job, "agent_id") << std::setw(10) << get(job, "attempt")
                  << get(job, "progress") << "%\n";
    }
}

Client::Client() : host_("127.0.0.1"), port_(50067) {}

int Client::run(int argc, char** argv) {
    int index = 1;

    while (index < argc) {
        const std::string option = argv[index];
        if (option == "--host" && index + 1 < argc) {
            host_ = argv[index + 1];
            index += 2;
        } else if (option == "--port" && index + 1 < argc) {
            port_ = std::stoi(argv[index + 1]);
            index += 2;
        } else {
            break;
        }
    }

    if (index >= argc || std::string(argv[index]) == "help" ||
        std::string(argv[index]) == "--help") {
        print_usage();
        return 0;
    }

    if (port_ < 1 || port_ > 65535) {
        std::cerr << "Invalid port\n";
        return 1;
    }

    const std::string command = argv[index++];
    Json request;

    try {
        if (command == "submit") {
            if (index + 1 >= argc) {
                print_usage();
                return 1;
            }

            request.put("action", "DispatchJob");
            request.put("type", argv[index++]);
            request.put("payload", argv[index++]);

            std::string tag_csv;
            while (index < argc) {
                const std::string option = argv[index++];
                if (index >= argc) {
                    throw std::runtime_error("Missing value for " + option);
                }
                const std::string value = argv[index++];

                if (option == "--priority") {
                    request.put("priority", std::stoi(value));
                } else if (option == "--cpu") {
                    request.put("min_cpu", std::stoi(value));
                } else if (option == "--ram") {
                    request.put("min_ram_mb", std::stoi(value));
                } else if (option == "--tags") {
                    tag_csv = value;
                } else {
                    throw std::runtime_error("Unknown option " + option);
                }
            }

            std::stringstream tag_stream(tag_csv);
            std::vector<std::string> tag_values;
            std::string tag;
            while (std::getline(tag_stream, tag, ',')) {
                if (!tag.empty()) {
                    tag_values.push_back(tag);
                }
            }
            request.add_child("tags", arr(tag_values));
        } else if (command == "status" || command == "cancel") {
            if (index >= argc) {
                throw std::runtime_error("Job ID required");
            }

            request.put("action",
                        command == "status" ? "GetJobStatus" : "CancelJob");
            request.put("job_id", std::stoi(argv[index++]));
        } else if (command == "jobs") {
            request.put("action", "ListJobs");
        } else if (command == "agents") {
            request.put("action", "ListAgents");
        } else {
            print_usage();
            return 1;
        }

        const auto response =
            rpc(host_, static_cast<uint16_t>(port_), request);
        if (get(response, "status") == "error") {
            std::cerr << "Error: " << get(response, "error") << '\n';
            return 2;
        }

        if (command == "agents") {
            print_agents(response);
        } else if (command == "jobs") {
            print_jobs(response);
        } else {
            print_response(response);
        }
    } catch (const std::exception& exception) {
        std::cerr << "Error: " << exception.what() << '\n';
        return 1;
    }

    return 0;
}

int main(int argc, char** argv) {
    Client client;
    return client.run(argc, argv);
}
