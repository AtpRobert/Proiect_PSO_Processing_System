// Accepts client and agent requests, schedules jobs, and tracks their status.
#include "common.h"
#include "server.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace pso;
using Clock = std::chrono::steady_clock;

namespace {

std::atomic<bool> alive{true};

void signal_handler(int) {
    alive = false;
}

struct Job {
    int id = 0;
    int priority = 0;
    int min_cpu = 1;
    int min_ram_mb = 0;
    int assigned_agent = -1;
    int attempt = 0;
    uint64_t sequence = 0;
    std::string type;
    std::string payload;
    std::string state = "queued";
    std::string result;
    std::string error;
    std::vector<std::string> required_tags;
    double progress = 0;
};

struct Agent {
    int id = 0;
    int cpu = 1;
    int ram_mb = 0;
    int job_id = -1;
    double load = 0;
    std::string name;
    std::string state = "ready";
    std::vector<std::string> tags;
    Clock::time_point last_seen = Clock::now();
};

class Service {
    std::mutex mutex_;
    std::map<int, Agent> agents_;
    std::map<int, Job> jobs_;
    int next_agent_id_ = 1;
    int next_job_id_ = 1;
    uint64_t sequence_ = 0;
    int timeout_seconds_;

    bool eligible(const Job& job, const Agent& agent) const {
        if (agent.state != "ready" || agent.cpu < job.min_cpu ||
            agent.ram_mb < job.min_ram_mb) {
            return false;
        }

        for (const auto& required_tag : job.required_tags) {
            if (std::find(agent.tags.begin(), agent.tags.end(), required_tag) ==
                agent.tags.end()) {
                return false;
            }
        }
        return true;
    }

    void schedule() {
        for (auto& [agent_id, agent] : agents_) {
            if (agent.state != "ready") {
                continue;
            }

            Job* best_job = nullptr;
            for (auto& [job_id, job] : jobs_) {
                if (job.state != "queued" || !eligible(job, agent)) {
                    continue;
                }

                const bool has_higher_priority =
                    best_job && job.priority > best_job->priority;
                const bool has_earlier_sequence =
                    best_job && job.priority == best_job->priority &&
                    job.sequence < best_job->sequence;
                if (!best_job || has_higher_priority || has_earlier_sequence) {
                    best_job = &job;
                }
            }

            if (!best_job) {
                continue;
            }

            best_job->state = "assigned";
            best_job->assigned_agent = agent_id;
            ++best_job->attempt;
            best_job->progress = 0;
            agent.job_id = best_job->id;
            agent.state = "busy";

            std::cout << "[scheduler] job=" << best_job->id
                      << " agent=" << agent_id
                      << " priority=" << best_job->priority << '\n';
        }
    }

    void cleanup() {
        const auto now = Clock::now();
        for (auto& [agent_id, agent] : agents_) {
            const auto inactive_seconds =
                std::chrono::duration_cast<std::chrono::seconds>(
                    now - agent.last_seen)
                    .count();
            if (agent.state == "down" ||
                inactive_seconds < timeout_seconds_) {
                continue;
            }

            std::cout << "[timeout] agent=" << agent_id << " down\n";
            agent.state = "down";
            if (agent.job_id > 0) {
                auto& job = jobs_.at(agent.job_id);
                if (job.assigned_agent == agent_id &&
                    (job.state == "assigned" || job.state == "running")) {
                    job.state = "queued";
                    job.assigned_agent = -1;
                    job.progress = 0;
                    job.sequence = ++sequence_;
                }
                agent.job_id = -1;
            }
        }

        schedule();
    }

    Json job_json(const Job& job) const {
        Json response = pso::response("ok");
        response.put("job_id", job.id);
        response.put("state", job.state);
        response.put("priority", job.priority);
        response.put("type", job.type);
        response.put("agent_id", job.assigned_agent);
        response.put("attempt", job.attempt);
        response.put("progress", job.progress);
        response.put("result", job.result);
        response.put("error", job.error);
        return response;
    }

public:
    explicit Service(int timeout_seconds)
        : timeout_seconds_(timeout_seconds) {}

    Json handle(const Json& request) {
        std::lock_guard<std::mutex> lock(mutex_);

        if (!token().empty() &&
            request.get<std::string>("token", "") != token()) {
            return error("Unauthorized: wrong or missing PSO_TOKEN");
        }

        const auto action = request.get<std::string>("action", "");
        if (action == "RegisterAgent") {
            const std::string name = request.get<std::string>("name", "");
            if (name.empty()) {
                return error("name required");
            }

            Agent agent;
            agent.id = next_agent_id_++;
            agent.name = name;
            agent.cpu = std::max(1, request.get<int>("cpu_cores", 1));
            agent.ram_mb = std::max(0, request.get<int>("ram_mb", 0));
            agent.tags = tags(request);
            agents_[agent.id] = agent;

            schedule();
            Json response = pso::response("ok");
            response.put("agent_id", agent.id);
            response.put("heartbeat_interval", 2);
            return response;
        }

        if (action == "DispatchJob") {
            const std::string type = request.get<std::string>("type", "sleep");
            if (type != "sleep" && type != "sum" && type != "uppercase" &&
                type != "fibonacci") {
                return error("Unknown job type");
            }

            Job job;
            job.id = next_job_id_++;
            job.type = type;
            job.payload = request.get<std::string>("payload", "");
            job.priority = request.get<int>("priority", 0);
            job.min_cpu = std::max(1, request.get<int>("min_cpu", 1));
            job.min_ram_mb = std::max(0, request.get<int>("min_ram_mb", 0));
            job.required_tags = tags(request);
            job.sequence = ++sequence_;

            if (job.priority < -100 || job.priority > 100) {
                return error("priority must be between -100 and 100");
            }

            jobs_[job.id] = job;
            schedule();

            Json response = pso::response("queued");
            response.put("job_id", job.id);
            response.put("state", jobs_[job.id].state);
            return response;
        }

        if (action == "GetJobStatus") {
            const int job_id = request.get<int>("job_id", -1);
            const auto job = jobs_.find(job_id);
            return job == jobs_.end() ? error("Job not found")
                                      : job_json(job->second);
        }

        if (action == "CancelJob") {
            const int job_id = request.get<int>("job_id", -1);
            const auto job_entry = jobs_.find(job_id);
            if (job_entry == jobs_.end()) {
                return error("Job not found");
            }

            auto& job = job_entry->second;
            if (job.state == "finished" || job.state == "failed" ||
                job.state == "cancelled") {
                return error("Job already terminal");
            }

            if (job.state == "queued") {
                job.state = "cancelled";
            } else if (job.state == "assigned") {
                job.state = "cancelled";
                auto& agent = agents_.at(job.assigned_agent);
                agent.job_id = -1;
                if (agent.state != "down") {
                    agent.state = "ready";
                }
                schedule();
            } else {
                job.state = "cancelling";
            }

            Json response = pso::response("ok");
            response.put("job_id", job_id);
            response.put("state", job.state);
            return response;
        }

        if (action == "ListAgents") {
            Json response = pso::response("ok");
            Json agent_list;
            for (const auto& [agent_id, agent] : agents_) {
                Json item;
                item.put("agent_id", agent_id);
                item.put("name", agent.name);
                item.put("state", agent.state);
                item.put("cpu_cores", agent.cpu);
                item.put("ram_mb", agent.ram_mb);
                item.put("job_id", agent.job_id);
                item.put("load", agent.load);
                item.add_child("tags", arr(agent.tags));
                agent_list.push_back({"", item});
            }
            response.add_child("agents", agent_list);
            return response;
        }

        if (action == "ListJobs") {
            Json response = pso::response("ok");
            Json job_list;
            for (const auto& [job_id, job] : jobs_) {
                job_list.push_back({"", job_json(job)});
            }
            response.add_child("jobs", job_list);
            return response;
        }

        if (action == "Heartbeat" || action == "GetAssignment" ||
            action == "JobResult") {
            const int agent_id = request.get<int>("agent_id", -1);
            const auto agent_entry = agents_.find(agent_id);
            if (agent_entry == agents_.end() ||
                agent_entry->second.state == "down") {
                return error("Agent not registered or down; register again");
            }

            Agent& agent = agent_entry->second;
            agent.last_seen = Clock::now();

            if (action == "Heartbeat") {
                agent.load =
                    std::clamp(request.get<double>("load", 0.0), 0.0, 100.0);
                const int job_id = request.get<int>("job_id", -1);
                const int attempt = request.get<int>("attempt", -1);
                bool cancel = false;

                const auto job_entry = jobs_.find(job_id);
                if (job_entry != jobs_.end() &&
                    job_entry->second.assigned_agent == agent_id &&
                    job_entry->second.attempt == attempt) {
                    auto& job = job_entry->second;
                    cancel = job.state == "cancelling";
                    if (job.state == "assigned") {
                        job.state = "running";
                    }
                    if (job.state == "running") {
                        job.progress = std::clamp(
                            request.get<double>("progress", job.progress), 0.0,
                            100.0);
                    }
                } else if (job_id > 0) {
                    cancel = true;
                }

                Json response = pso::response("ok");
                response.put("cancel", cancel);
                return response;
            }

            if (action == "GetAssignment") {
                Json response = pso::response("idle");
                if (agent.job_id <= 0) {
                    return response;
                }

                auto& job = jobs_.at(agent.job_id);
                if (job.state != "assigned") {
                    return response;
                }

                response.put("status", "job");
                response.put("job_id", job.id);
                response.put("attempt", job.attempt);
                response.put("type", job.type);
                response.put("payload", job.payload);
                return response;
            }

            const int job_id = request.get<int>("job_id", -1);
            const int attempt = request.get<int>("attempt", -1);
            const auto job_entry = jobs_.find(job_id);
            if (job_entry == jobs_.end() ||
                job_entry->second.assigned_agent != agent_id ||
                job_entry->second.attempt != attempt || agent.job_id != job_id) {
                return error("Stale job result ignored");
            }

            auto& job = job_entry->second;
            if (job.state == "cancelling") {
                job.state = "cancelled";
            } else if (job.state == "assigned" || job.state == "running") {
                const auto state = request.get<std::string>("state", "failed");
                job.state =
                    (state == "finished" || state == "cancelled") ? state
                                                                   : "failed";
                job.result = request.get<std::string>("result", "");
                job.error = request.get<std::string>("error", "");
                if (job.state == "finished") {
                    job.progress = 100;
                }
            } else {
                return error("Result for terminal job ignored");
            }

            agent.job_id = -1;
            agent.state = "ready";
            schedule();
            return pso::response("ok");
        }

        return error("Unknown action");
    }

    void tick() {
        std::lock_guard<std::mutex> lock(mutex_);
        cleanup();
    }
};

void serve(int socket_fd, Service& service) {
    set_timeout(socket_fd, 5);

    std::string line;
    Json result;
    try {
        if (!receive_line(socket_fd, line)) {
            result = error("Invalid or oversized request");
        } else {
            result = service.handle(parse(line));
        }
    } catch (const std::exception& exception) {
        result = error(exception.what());
    }

    send_line(socket_fd, dump(result));
    close_fd(socket_fd);
}

}  // namespace

class Server::Impl {
public:
    Impl(std::string bind_address, int port, int timeout_seconds)
        : bind_address_(std::move(bind_address)),
          port_(port),
          timeout_seconds_(timeout_seconds) {}

    int run() {
        if (port_ < 1 || port_ > 65535 || timeout_seconds_ < 4) {
            std::cerr << "Invalid port or timeout\n";
            return 1;
        }

        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);

        const int server_socket =
            listen_on(bind_address_, static_cast<uint16_t>(port_));
        if (server_socket < 0) {
            std::cerr << "Cannot bind " << bind_address_ << ':' << port_
                      << '\n';
            return 1;
        }

        Service service(timeout_seconds_);
        std::cout << "[server] listening at " << bind_address_ << ':' << port_
                  << " (LAN-ready)\n";
        if (token().empty()) {
            std::cerr << "[security] WARNING: PSO_TOKEN is unset; use only on "
                         "a trusted LAN!\n";
        }

        std::thread watchdog([&service] {
            while (alive) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                service.tick();
            }
        });

        while (alive) {
            fd_set readable_sockets;
            FD_ZERO(&readable_sockets);
            FD_SET(server_socket, &readable_sockets);
            timeval timeout{1, 0};

            const int ready =
                select(server_socket + 1, &readable_sockets, nullptr, nullptr,
                       &timeout);
            if (ready <= 0) {
                continue;
            }

            const int client_socket = accept(server_socket, nullptr, nullptr);
            if (client_socket >= 0) {
                std::thread(serve, client_socket, std::ref(service)).detach();
            }
        }

        close_fd(server_socket);
        watchdog.join();
        return 0;
    }

private:
    std::string bind_address_;
    int port_;
    int timeout_seconds_;
};

Server::Server(std::string bind_address, int port, int timeout_seconds)
    : impl_(std::make_unique<Impl>(std::move(bind_address), port,
                                   timeout_seconds)) {}

Server::~Server() = default;

int Server::run() {
    return impl_->run();
}

int main(int argc, char** argv) {
    std::string bind_address = "0.0.0.0";
    int port = 50067;
    int timeout_seconds = 12;

    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index];
        if (option == "--bind" && index + 1 < argc) {
            bind_address = argv[++index];
        } else if (option == "--port" && index + 1 < argc) {
            port = std::stoi(argv[++index]);
        } else if (option == "--timeout" && index + 1 < argc) {
            timeout_seconds = std::stoi(argv[++index]);
        } else {
            std::cerr << "Usage: pso_server [--bind 0.0.0.0] [--port 50067] "
                         "[--timeout 12]\n";
            return 1;
        }
    }

    Server server(bind_address, port, timeout_seconds);
    return server.run();
}
