#pragma once

#include <boost/property_tree/ptree.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pso {

using Json = boost::property_tree::ptree;

Json parse(const std::string& line);
std::string dump(const Json& object);
Json error(const std::string& message);
Json response(const std::string& status);
Json arr(const std::vector<std::string>& values);
std::vector<std::string> tags(const Json& data,
                              const std::string& key = "tags");

int connect_to(const std::string& host, uint16_t port);
int listen_on(const std::string& bind_host, uint16_t port);
bool send_line(int fd, const std::string& message);
bool receive_line(int fd, std::string& output, std::size_t limit = 65536);
void close_fd(int fd);
void set_timeout(int fd, int seconds = 5);

std::string token();
Json rpc(const std::string& host, uint16_t port, Json request);
std::string now_string();

}  // namespace pso
