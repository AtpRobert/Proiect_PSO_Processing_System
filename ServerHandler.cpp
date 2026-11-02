#include "ServerHandler.h"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <iostream>
#include <string>

using json = nlohmann::json;

ServerHandler::ServerHandler(std::uint16_t port) : port(port) {}

ServerHandler::~ServerHandler() { stop(); }

bool ServerHandler::start() {
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return false; }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(port);

    if (bind(server_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 ||
        listen(server_fd, 10) < 0) {
        perror("bind/listen");
        stop();
        return false;
    }
    std::cout << "Server running on port " << port << '\n';
    return true;
}

void ServerHandler::stop() {
    if (server_fd >= 0) {
        close(server_fd);
        server_fd = -1;
    }
}

bool ServerHandler::receiveLine(int client_fd, std::string& line) {
    char c;
    while (line.size() < 65536) {
        ssize_t n = recv(client_fd, &c, 1, 0);
        if (n == 0) return !line.empty();
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (c == '\n') return true;
        line += c;
    }
    return false;
}

bool ServerHandler::sendAll(int client_fd, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = send(client_fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

json ServerHandler::handleRequest(const json& request) {
    if (!request.is_object()) return {{"error", "Expected JSON object"}};
    const std::string action = request.value("action", std::string{});

    if (action == "RegisterAgent") {
        int id = next_agent_id++;
        agents.emplace_back(id, request.value("name", std::string("unknown")),
                            Agent_status::Ready, -1,
                            request.value("cpu_cores", 1),
                            request.value("threads", 1),
                            request.value("ram_kb", 0), -1);
        return {{"status", "ok"}, {"agent_id", id}};
    }

    if (action == "DispatchJob") {
        int id = next_job_id++;
        jobs.emplace_back(id, Job_type::CUSTOM, Job_status::Pending,
                          0, 0, 3, request.value("payload", std::string{}), "", -1);
        job_queue.push(id);
        return {{"status", "queued"}, {"job_id", id}};
    }

    if (action == "GetJobStatus") {
        int id = request.value("job_id", -1);
        for (const auto& job : jobs) {
            if (job.get_id() == id)
                return {{"job_id", id},
                        {"status", static_cast<int>(job.get_js())},
                        {"agent_id", job.get_agent_id()}};
        }
        return {{"error", "Job not found"}};
    }

    if (action == "CancelJob") {
        int id = request.value("job_id", -1);
        for (auto& job : jobs) {
            if (job.get_id() == id && job.get_js() == Job_status::Pending) {
                job.set_js(Job_status::Stopped);
                // Job-ul ramane in coada; schedulerul viitor trebuie sa il ignore.
                return {{"status", "cancelled"}, {"job_id", id}};
            }
        }
        return {{"error", "Job not found or not pending"}};
    }

    return {{"error", "Unknown action"}};
}

void ServerHandler::run() {
    if (server_fd < 0) return;
    while (true) {
        int client_fd = accept(server_fd, nullptr, nullptr);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            break;
        }

        std::string line;
        json response;
        if (!receiveLine(client_fd, line)) {
            response = {{"error", "Could not read request"}};
        } else {
            try {
                response = handleRequest(json::parse(line));
            } catch (const std::exception& e) {
                response = {{"error", e.what()}};
            }
        }
        sendAll(client_fd, response.dump() + "\n");
        close(client_fd);
    }
}
