
#pragma once

#include <iostream>
#include <string>

enum class Job_type {
    COMPUTE,
    FILE_PROCESSING,
    SCRIPT,
    CUSTOM
};

enum class Job_status {
    Working,
    Pending,
    Stalled,
    Stopping,
    Stopped,
    Failed,
    Finished
};

enum class Agent_status {
    Ready,
    Busy,
    Down
};

class Job {
private:
    int id; //process-id
    Job_type j;
    Job_status js;

    int retry_count;
    int time_count;
    int max_retryes;

    std::string payload;
    std::string agent_name;
    int agent_id;

public:
    // Constructor / Destructor
    Job();
    Job(int id, Job_type j, Job_status js,
        int retry_count, int time_count,
        int max_retryes, const std::string& payload,
        const std::string& agent_name, int agent_id);

    ~Job();

    // Getters
    int get_id() const;
    Job_type get_j() const;
    Job_status get_js() const;

    int get_retry_count() const;
    int get_time_count() const;
    int get_max_retryes() const;

    std::string get_payload() const;
    std::string get_agent_name() const;
    int get_agent_id() const;

    // Setters
    void set_id(int id);
    void set_j(Job_type j);
    void set_js(Job_status js);

    void set_retry_count(int retry_count);
    void set_time_count(int time_count);
    void set_max_retryes(int max_retryes);

    void set_payload(const std::string& payload);
    void set_agent_name(const std::string& agent_name);
    void set_agent_id(int agent_id);
};

class Agent {
private:
    int id;
    std::string name;

    Agent_status as;

    int sock_fd;
    int cpu_cores;
    int treads;
    int ram_kb;

    int current_job_id;

public:
    // Constructor / Destructor
    Agent();
    Agent(int id, const std::string& name,
          Agent_status as, int sock_fd,
          int cpu_cores, int treads,
          int ram_kb, int current_job_id);

    ~Agent();

    // Getters
    int get_id() const;
    std::string get_name() const;

    Agent_status get_as() const;

    int get_sock_fd() const;
    int get_cpu_cores() const;
    int get_treads() const;
    int get_ram_kb() const;
    int get_current_job_id() const;

    // Setters
    void set_id(int id);
    void set_name(const std::string& name);

    void set_as(Agent_status as);

    void set_sock_fd(int sock_fd);
    void set_cpu_cores(int cpu_cores);
    void set_treads(int treads);
    void set_ram_kb(int ram_kb);
    void set_current_job_id(int current_job_id);
};
