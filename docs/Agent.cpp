
// Implements the legacy Agent and Job data-model classes kept for reference.
#include "Agent.h"

// Constructors

Job::Job()
    : id(-1),
      j(Job_type::CUSTOM),
      js(Job_status::Pending),
      retry_count(0),
      time_count(0),
      max_retryes(3),
      payload(""),
      agent_name(""),
      agent_id(-1)
{
}

Job::Job(int id, Job_type j, Job_status js,
         int retry_count, int time_count,
         int max_retryes, const std::string& payload,
         const std::string& agent_name, int agent_id)
    : id(id),
      j(j),
      js(js),
      retry_count(retry_count),
      time_count(time_count),
      max_retryes(max_retryes),
      payload(payload),
      agent_name(agent_name),
      agent_id(agent_id)
{
}

// Destructor

Job::~Job()
{
}

// Getters

int Job::get_id() const {
    return id;
}

Job_type Job::get_j() const {
    return j;
}

Job_status Job::get_js() const {
    return js;
}

int Job::get_retry_count() const {
    return retry_count;
}

int Job::get_time_count() const {
    return time_count;
}

int Job::get_max_retryes() const {
    return max_retryes;
}

std::string Job::get_payload() const {
    return payload;
}

std::string Job::get_agent_name() const {
    return agent_name;
}

int Job::get_agent_id() const {
    return agent_id;
}

// Setters

void Job::set_id(int id) {
    this->id = id;
}

void Job::set_j(Job_type j) {
    this->j = j;
}

void Job::set_js(Job_status js) {
    this->js = js;
}

void Job::set_retry_count(int retry_count) {
    this->retry_count = retry_count;
}

void Job::set_time_count(int time_count) {
    this->time_count = time_count;
}

void Job::set_max_retryes(int max_retryes) {
    this->max_retryes = max_retryes;
}

void Job::set_payload(const std::string& payload) {
    this->payload = payload;
}

void Job::set_agent_name(const std::string& agent_name) {
    this->agent_name = agent_name;
}

void Job::set_agent_id(int agent_id) {
    this->agent_id = agent_id;
}






// Constructors

Agent::Agent()
    : id(-1),
      name(""),
      as(Agent_status::Down),
      sock_fd(-1),
      cpu_cores(0),
      treads(0),
      ram_kb(0),
      current_job_id(-1)
{
}

Agent::Agent(int id, const std::string& name,
             Agent_status as, int sock_fd,
             int cpu_cores, int treads,
             int ram_kb, int current_job_id)
    : id(id),
      name(name),
      as(as),
      sock_fd(sock_fd),
      cpu_cores(cpu_cores),
      treads(treads),
      ram_kb(ram_kb),
      current_job_id(current_job_id)
{
}

// Destructor

Agent::~Agent()
{
}

// Getters

int Agent::get_id() const {
    return id;
}

std::string Agent::get_name() const {
    return name;
}

Agent_status Agent::get_as() const {
    return as;
}

int Agent::get_sock_fd() const {
    return sock_fd;
}

int Agent::get_cpu_cores() const {
    return cpu_cores;
}

int Agent::get_treads() const {
    return treads;
}

int Agent::get_ram_kb() const {
    return ram_kb;
}

int Agent::get_current_job_id() const {
    return current_job_id;
}

// Setters

void Agent::set_id(int id) {
    this->id = id;
}

void Agent::set_name(const std::string& name) {
    this->name = name;
}

void Agent::set_as(Agent_status as) {
    this->as = as;
}

void Agent::set_sock_fd(int sock_fd) {
    this->sock_fd = sock_fd;
}

void Agent::set_cpu_cores(int cpu_cores) {
    this->cpu_cores = cpu_cores;
}

void Agent::set_treads(int treads) {
    this->treads = treads;
}

void Agent::set_ram_kb(int ram_kb) {
    this->ram_kb = ram_kb;
}

void Agent::set_current_job_id(int current_job_id) {
    this->current_job_id = current_job_id;
}