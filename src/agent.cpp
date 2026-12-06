// Registers a worker, runs assigned jobs, and reports progress through heartbeats.
#include "agent.h"
#include "common.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unistd.h>

using namespace pso;

namespace {

std::atomic<bool> alive{true};

void signal_handler(int) {
    alive = false;
}

struct Work {
    std::atomic<bool> cancel{false};
    std::atomic<bool> done{false};
    std::atomic<int> progress{0};
    std::string result;
    std::string error;
    std::string state = "finished";
    std::thread thread;
};

void run_job(Work* work, std::string type, std::string payload) {
    try {
        if (type == "sleep") {
            const int seconds = std::stoi(payload);
            if (seconds < 1 || seconds > 120) {
                throw std::runtime_error(
                    "sleep duration must be 1..120 seconds");
            }

            for (int step = 0; step < seconds * 10 && !work->cancel; ++step) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                work->progress = (step + 1) * 100 / (seconds * 10);
            }
            work->result = "slept " + std::to_string(seconds) + " seconds";
        } else if (type == "sum") {
            std::istringstream input(payload);
            std::string field;
            long long total = 0;
            int count = 0;

            while (std::getline(input, field, ',')) {
                if (work->cancel) {
                    break;
                }
                if (++count > 1000) {
                    throw std::runtime_error("maximum 1000 integers");
                }

                std::size_t position = 0;
                const long long number = std::stoll(field, &position);
                if (position != field.size()) {
                    throw std::runtime_error("invalid integer");
                }
                if (__builtin_add_overflow(total, number, &total)) {
                    throw std::runtime_error("integer overflow");
                }

                work->progress = std::min(99, count);
            }

            if (count == 0) {
                throw std::runtime_error("empty input");
            }
            work->result = std::to_string(total);
        } else if (type == "uppercase") {
            if (payload.size() > 4096) {
                throw std::runtime_error("input too long");
            }

            work->result = payload;
            for (char& character : work->result) {
                if (work->cancel) {
                    break;
                }
                if (character >= 'a' && character <= 'z') {
                    character = static_cast<char>(character - 'a' + 'A');
                }
            }
            work->progress = 100;
        } else if (type == "factorial" || type == "prime") {
            std::size_t end = 0;
            const auto n = std::stoll(payload, &end);
            if (end != payload.size() || n < 0 || n > (type == "factorial" ? 20 : 2147483647))
                throw std::runtime_error("number outside supported range");
            if (type == "factorial") {
                unsigned long long value = 1;
                for (int i = 2; i <= n; ++i) value *= i;
                work->result = std::to_string(value);
            } else {
                bool prime = n >= 2;
                for (long long i = 2; prime && i * i <= n; ++i) prime = n % i != 0;
                work->result = prime ? "true" : "false";
            }
        } else if (type == "lowercase") {
            if (payload.size() > 4096) throw std::runtime_error("input too long");
            work->result = payload;
            for (char& c : work->result)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        } else if (type == "word_count") {
            std::istringstream input(payload);
            std::string word;
            int count = 0;
            while (input >> word) ++count;
            work->result = std::to_string(count);
        } else if (type == "sort") {
            std::istringstream input(payload);
            std::vector<long long> numbers;
            long long value;
            while (true) {
                if (!(input >> value) || numbers.size() >= 1000)
                    throw std::runtime_error("expected up to 1000 comma-separated integers");
                numbers.push_back(value);
                input >> std::ws;
                if (input.eof()) break;
                if (input.get() != ',') throw std::runtime_error("expected comma");
            }
            std::sort(numbers.begin(), numbers.end());
            for (auto number : numbers) {
                if (!work->result.empty()) work->result += ',';
                work->result += std::to_string(number);
            }
        } else if (type == "fibonacci") {
            const int index = std::stoi(payload);
            if (index < 0 || index > 90) {
                throw std::runtime_error("fibonacci n must be 0..90");
            }

            unsigned long long previous = 0;
            unsigned long long current = 1;
            for (int step = 0; step < index && !work->cancel; ++step) {
                const auto next = previous + current;
                previous = current;
                current = next;
                work->progress =
                    (step + 1) * 100 / std::max(1, index);
            }
            work->result = std::to_string(previous);
        } else {
            throw std::runtime_error("unknown job type");
        }

        if (work->cancel) {
            work->state = "cancelled";
            work->result.clear();
        } else {
            work->progress = 100;
        }
    } catch (const std::exception& exception) {
        work->state = "failed";
        work->error = exception.what();
    }

    work->done = true;
}

int cpu_count() {
    const auto count = std::thread::hardware_concurrency();
    return count ? static_cast<int>(count) : 1;
}

int ram_mb() {
    std::ifstream memory_info("/proc/meminfo");
    std::string label;
    long long kilobytes;

    while (memory_info >> label >> kilobytes) {
        if (label == "MemTotal:") {
            return static_cast<int>(kilobytes / 1024);
        }
        std::getline(memory_info, label);
    }
    return 0;
}

void pause(int milliseconds) {
    for (int elapsed = 0; elapsed < milliseconds && alive; elapsed += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

}  // namespace

Agent::Agent()
    : host_("127.0.0.1"),
      name_("linux-agent-" + std::to_string(getpid())),
      port_(50067),
      heartbeat_seconds_(2) {}

int Agent::run(int argc, char** argv) {

    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index];
        if (option == "--host" && index + 1 < argc) {
            host_ = argv[++index];
        } else if (option == "--port" && index + 1 < argc) {
            port_ = std::stoi(argv[++index]);
        } else if (option == "--name" && index + 1 < argc) {
            name_ = argv[++index];
        } else if (option == "--tags" && index + 1 < argc) {
            tag_csv_ = argv[++index];
        } else if (option == "--heartbeat" && index + 1 < argc) {
            heartbeat_seconds_ = std::stoi(argv[++index]);
        } else {
            std::cerr << "Usage: pso_agent --host SERVER_IP [--port 50067] "
                         "[--name NAME] [--tags cpu,fast] [--heartbeat 2]\n";
            return 1;
        }
    }

    if (port_ < 1 || port_ > 65535 || heartbeat_seconds_ < 1 ||
        heartbeat_seconds_ > 10) {
        std::cerr << "Invalid port/heartbeat\n";
        return 1;
    }

    return run_worker();
}

int Agent::run_worker() {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    Json registration;
    registration.put("action", "RegisterAgent");
    registration.put("name", name_);
    registration.put("cpu_cores", cpu_count());
    registration.put("ram_mb", ram_mb());

    std::vector<std::string> tag_list;
    std::stringstream tag_stream(tag_csv_);
    std::string tag;
    while (std::getline(tag_stream, tag, ',')) {
        if (!tag.empty()) {
            tag_list.push_back(tag);
        }
    }
    registration.add_child("tags", arr(tag_list));

    int delay = 1000;
    while (alive) {
        int agent_id = -1;
        try {
            const auto response =
                rpc(host_, static_cast<uint16_t>(port_), registration);
            if (response.get<std::string>("status", "") != "ok") {
                throw std::runtime_error(
                    response.get<std::string>("error", "registration denied"));
            }
            agent_id = response.get<int>("agent_id");
        } catch (const std::exception& exception) {
            std::cerr << "[agent] registration error: " << exception.what() << '\n';
            pause(delay);
            delay = std::min(delay * 2, 10000);
            continue;
        }

        std::cout << "[agent] registered #" << agent_id << " (" << name_
                  << ") with " << cpu_count() << " CPU cores, " << ram_mb()
                  << " MB RAM\n";

        delay = 1000;
        Work work;
        int job_id = -1;
        int attempt = -1;
        auto next_heartbeat = std::chrono::steady_clock::now();

        while (alive) {
            try {
                const auto now = std::chrono::steady_clock::now();
                if (now >= next_heartbeat) {
                    Json heartbeat;
                    heartbeat.put("action", "Heartbeat");
                    heartbeat.put("agent_id", agent_id);
                    heartbeat.put("job_id", job_id);
                    heartbeat.put("attempt", attempt);
                    heartbeat.put("progress", work.progress.load());
                    heartbeat.put("load", job_id > 0 ? 100 : 0);
                    heartbeat.put("running", job_id > 0);

                    const auto response =
                        rpc(host_, static_cast<uint16_t>(port_), heartbeat);
                    if (response.get<std::string>("status", "") != "ok") {
                        throw std::runtime_error(
                            response.get<std::string>("error", "heartbeat rejected"));
                    }
                    if (response.get<bool>("cancel", false)) {
                        work.cancel = true;
                    }
                    next_heartbeat =
                        now + std::chrono::seconds(heartbeat_seconds_);
                }

                if (job_id > 0 && work.done) {
                    if (work.thread.joinable()) {
                        work.thread.join();
                    }

                    Json result;
                    result.put("action", "JobResult");
                    result.put("agent_id", agent_id);
                    result.put("job_id", job_id);
                    result.put("attempt", attempt);
                    result.put("state", work.state);
                    result.put("result", work.result);
                    result.put("error", work.error);

                    const auto response =
                        rpc(host_, static_cast<uint16_t>(port_), result);
                    std::cout << "[agent] job #" << job_id << " -> " << work.state
                              << (work.error.empty() ? "" : " (" + work.error + ")")
                              << '\n';
                    if (response.get<std::string>("status", "") == "error") {
                        throw std::runtime_error(response.get<std::string>("error", "result rejected"));
                    }

                    job_id = -1;
                    attempt = -1;
                    work.cancel = false;
                    work.done = false;
                    work.progress = 0;
                    work.state = "finished";
                    work.result.clear();
                    work.error.clear();
                }

                if (job_id < 0) {
                    Json request;
                    request.put("action", "GetAssignment");
                    request.put("agent_id", agent_id);

                    const auto response =
                        rpc(host_, static_cast<uint16_t>(port_), request);
                    const auto status = response.get<std::string>("status", "");
                    if (status == "error") {
                        throw std::runtime_error(
                            response.get<std::string>("error", "assignment rejected"));
                    }

                    if (status == "job") {
                        job_id = response.get<int>("job_id");
                        attempt = response.get<int>("attempt");
                        const auto type = response.get<std::string>("type");
                        const auto payload = response.get<std::string>("payload");

                        std::cout << "[agent] starting job #" << job_id << " ("
                                  << type << ", attempt " << attempt << ")\n";
                        work.thread =
                            std::thread(run_job, &work, type, payload);
                    }
                }
            } catch (const std::exception& exception) {
                std::cerr << "[agent] connection error: " << exception.what()
                          << '\n';
                work.cancel = true;
                break;
            }

            pause(250);
        }

        work.cancel = true;
        if (work.thread.joinable()) {
            work.thread.join();
        }
        if (alive) pause(delay);
    }
    std::cout << "[agent] stopped\n";
    return 0;
}

int main(int argc, char** argv) {
    Agent agent;
    return agent.run(argc, argv);
}
