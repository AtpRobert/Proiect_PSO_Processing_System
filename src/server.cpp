// Accepts client and agent requests, schedules jobs, and tracks their status.
#include "common.h"
#include "server.h"

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <fcntl.h>
#include <sys/file.h>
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
    Clock::time_point assigned_at;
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

    bool dirty_ = false;
    std::string path_;
    int lock_fd_ = -1;

    void retry(Job& job, const std::string& reason) {
        dirty_ = true;
        job.assigned_agent = -1;
        job.progress = 0;
        job.result.clear();
        if (job.state == "cancelling") {
            job.state = "cancelled";
            job.error.clear();
            return;
        }
        job.error = reason;
        job.state = job.attempt < 3 ? "queued" : "failed";
        if (job.state == "queued") job.sequence = ++sequence_;
    }

    void save() {
        if (!dirty_) return;
        try {
            Json root, rows;
            root.put("next_agent", next_agent_id_);
            for (const auto& entry : jobs_) {
                const Job& job = entry.second;
                Json row = job_json(job);
                row.put("payload", job.payload);
                row.put("sequence", job.sequence);
                row.put("min_cpu", job.min_cpu);
                row.put("min_ram_mb", job.min_ram_mb);
                row.add_child("tags", arr(job.required_tags));
                rows.push_back({"", row});
            }
            root.add_child("jobs", rows);
            const auto bytes = dump(root);
            const auto tmp = path_ + ".tmp";
            int fd = open(tmp.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_NOFOLLOW, 0600);
            if (fd < 0) throw std::runtime_error("open failed");
            size_t offset = 0;
            while (offset < bytes.size()) {
                auto n = write(fd, bytes.data() + offset, bytes.size() - offset);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                offset += n;
            }
            bool ok = offset == bytes.size() && fsync(fd) == 0;
            if (close(fd) || !ok || rename(tmp.c_str(), path_.c_str()))
                throw std::runtime_error("snapshot failed");
            auto parent = std::filesystem::path(path_).parent_path();
            int dir = open(parent.empty() ? "." : parent.c_str(), O_RDONLY | O_DIRECTORY);
            if (dir < 0 || fsync(dir) || close(dir)) throw std::runtime_error("directory sync failed");
            dirty_ = false;
        } catch (const std::exception& e) {
            std::cerr << path_ << ": " << e.what() << std::endl;
            std::_Exit(EXIT_FAILURE);
        }
    }

    void restore() {
        lock_fd_ = open((path_ + ".lock").c_str(), O_CREAT | O_RDWR, 0600);
        if (lock_fd_ < 0 || flock(lock_fd_, LOCK_EX | LOCK_NB))
            throw std::runtime_error("Cannot lock " + path_);
        if (!std::filesystem::exists(path_)) return;
        std::ifstream input(path_);
        std::ostringstream bytes;
        bytes << input.rdbuf();
        auto root = parse(bytes.str());
        next_agent_id_ = root.get<int>("next_agent");
        for (const auto& entry : root.get_child("jobs")) {
            const auto& row = entry.second;
            Job job;
            job.id = row.get<decltype(job.id)>("job_id");
            job.assigned_agent = row.get<decltype(job.assigned_agent)>("agent_id");
            job.priority = row.get<decltype(job.priority)>("priority");
            job.attempt = row.get<decltype(job.attempt)>("attempt");
            job.min_cpu = row.get<decltype(job.min_cpu)>("min_cpu");
            job.min_ram_mb = row.get<decltype(job.min_ram_mb)>("min_ram_mb");
            job.sequence = row.get<decltype(job.sequence)>("sequence");
            job.type = row.get<decltype(job.type)>("type");
            job.payload = row.get<decltype(job.payload)>("payload");
            job.state = row.get<decltype(job.state)>("state");
            job.result = row.get<decltype(job.result)>("result");
            job.error = row.get<decltype(job.error)>("error");
            job.progress = row.get<decltype(job.progress)>("progress");
            job.required_tags = tags(row);
            sequence_ = std::max(sequence_, job.sequence);
            next_job_id_ = std::max(next_job_id_, job.id + 1);
            if (!jobs_.emplace(job.id, job).second) throw std::runtime_error("Duplicate job");
        }
        for (auto& entry : jobs_) {
            auto& job = entry.second;
            if (job.state == "assigned" || job.state == "running" || job.state == "cancelling")
                retry(job, "Server restarted");
        }
        save();
    }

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
            dirty_ = true;
            ++best_job->attempt;
            best_job->progress = 0;
            agent.assigned_at = Clock::now();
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
            const bool expired = agent.job_id > 0 &&
                now - agent.assigned_at >= std::chrono::minutes(3);
            if (agent.state == "down" ||
                (!expired && inactive_seconds < timeout_seconds_)) {
                continue;
            }

            std::cout << "[timeout] agent=" << agent_id << " down\n";
            agent.state = "down";
            if (agent.job_id > 0) {
                auto& job = jobs_.at(agent.job_id);
                if (job.assigned_agent == agent_id) retry(job, expired ? "Execution timed out" : "Agent disconnected");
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
    Service(int timeout_seconds, int port) : timeout_seconds_(timeout_seconds) {
        const char* file = std::getenv("PSO_STATE_FILE");
        path_ = file && *file ? file : "pso_jobs_" + std::to_string(port) + ".json";
        restore();
    }

    ~Service() { close(lock_fd_); }

    Json handle(const Json& request) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto result = dispatch(request);
        save();
        return result;
    }

    Json dispatch(const Json& request) {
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
            dirty_ = true;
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
                type != "fibonacci" &&
                type != "factorial" &&
                type != "prime" &&
                type != "lowercase" &&
                type != "word_count" &&
                type != "sort") {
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

            dirty_ = true;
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

            dirty_ = true;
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
                        dirty_ = true;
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
                job.state = state == "finished" ? state : "failed";
                job.result = request.get<std::string>("result", "");
                job.error = request.get<std::string>("error", "");
                if (job.state == "finished") {
                    job.progress = 100;
                    job.error.clear();
                } else {
                    retry(job, job.error.empty() ? "Execution interrupted" : job.error);
                }
            } else {
                return error("Result for terminal job ignored");
            }

            dirty_ = true;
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
        save();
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

        auto service = std::make_shared<Service>(timeout_seconds_, port_);
        std::cout << "[server] listening at " << bind_address_ << ':' << port_
                  << " (LAN-ready)\n";
        if (token().empty()) {
            std::cerr << "[security] WARNING: PSO_TOKEN is unset; use only on "
                         "a trusted LAN!\n";
        }

        std::thread watchdog([&service] {
            while (alive) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                service->tick();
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
                std::thread([client_socket, service] { serve(client_socket, *service); }).detach();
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
    try {
        return server.run();
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
