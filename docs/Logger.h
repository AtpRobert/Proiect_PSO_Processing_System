
#pragma once

#include <string>

class Logger {
private:
    static Logger* instance;

    std::string nume_fisier = "log_file.txt"; //oare sa il fac .csv?

    Logger() = default;
    ~Logger() = default;

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

public:
    static Logger& getInstance();
    static void destroyInstance();

    void Log_data_into_file(std::string mesaj);
};
