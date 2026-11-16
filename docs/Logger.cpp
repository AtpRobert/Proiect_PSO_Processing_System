
// Implements the legacy singleton logger kept for reference.
#include "Logger.h"
#include <fstream>
#include <iostream>

Logger* Logger::instance = nullptr;

Logger& Logger::getInstance() {
    if (instance == nullptr) {
        instance = new Logger();
    }

    return *instance;
}

void Logger::destroyInstance() {
    delete instance;
    instance = nullptr;
}

void Logger::Log_data_into_file(std::string mesaj) {
    std::ofstream fisier(nume_fisier, std::ios::app);

    if (!fisier.is_open()) {
        std::cerr << "Eroare la deschiderea fisierului!\n";
        return;
    }

    fisier << mesaj << '\n';
    fisier.close();
}
