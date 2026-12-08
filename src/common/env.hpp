#pragma once

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace lockstep::config {
    inline std::string trim(std::string value) {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) {
            return {};
        }
        const auto last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    inline void loadDotEnv(const std::string &path = ".env") {
        std::filesystem::path envPath(path);
        if (envPath.is_relative() && !std::filesystem::exists(envPath)) {
            const auto parentPath = std::filesystem::current_path().parent_path() / envPath;
            if (std::filesystem::exists(parentPath)) {
                envPath = parentPath;
            }
        }

        std::ifstream input(envPath);
        if (!input) {
            if (std::filesystem::exists(envPath)) {
                throw std::runtime_error("Unable to read environment file: " + envPath.string());
            }
            return;
        }

        std::string line;
        std::size_t lineNumber = 0;
        while (std::getline(input, line)) {
            ++lineNumber;
            line = trim(std::move(line));
            if (line.empty() || line.front() == '#') {
                continue;
            }

            if (line.compare(0, 7, "export ") == 0) {
                line = trim(line.substr(7));
            }

            const auto separator = line.find('=');
            if (separator == std::string::npos) {
                throw std::runtime_error("Invalid environment entry at " + envPath.string() + ":" +
                                         std::to_string(lineNumber));
            }

            const std::string key = trim(line.substr(0, separator));
            std::string value = trim(line.substr(separator + 1));
            if (key.empty()) {
                throw std::runtime_error("Invalid environment entry at " + envPath.string() + ":" +
                                         std::to_string(lineNumber));
            }

            if (!value.empty() && (value.front() == '"' || value.front() == '\'')) {
                if (value.size() < 2 || value.back() != value.front()) {
                    throw std::runtime_error("Unterminated value at " + envPath.string() + ":" +
                                             std::to_string(lineNumber));
                }
                value = value.substr(1, value.size() - 2);
            } else {
                const auto comment = value.find(" #");
                if (comment != std::string::npos) {
                    value = trim(value.substr(0, comment));
                }
            }

            if (std::getenv(key.c_str()) == nullptr &&
                setenv(key.c_str(), value.c_str(), 0) != 0) {
                throw std::runtime_error("Unable to set environment variable: " + key);
            }
        }
        if (input.bad()) {
            throw std::runtime_error("Error reading environment file: " + envPath.string());
        }
    }

    inline std::string getEnvOr(const char *key, const std::string &fallback) {
        if (const char *val = std::getenv(key); val != nullptr && *val != '\0') {
            return std::string(val);
        }
        return fallback;
    }

    inline int getEnvIntOr(const char *key, int fallback) {
        if (const char *val = std::getenv(key); val != nullptr && *val != '\0') {
            return std::stoi(val);
        }
        return fallback;
    }

    inline std::string requireEnv(const char *key) {
        if (const char *val = std::getenv(key); val != nullptr && *val != '\0') {
            return std::string(val);
        }
        throw std::runtime_error(std::string("Missing required environment variable: ") + key);
    }
} // namespace lockstep::config
