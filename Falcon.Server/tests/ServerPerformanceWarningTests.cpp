#include "Server/PropertiesSettings.h"
#include "Server/ServerPerformanceWarning.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    using namespace std::chrono_literals;

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    PropertiesSettings settings(const std::filesystem::path &directory, const std::string &contents) {
        const auto path = directory / "test.properties";
        std::ofstream(path) << contents;
        return PropertiesSettings(path.string());
    }

    // the dedicated server's defaults: a warning past 125 ms, then none for 2 minutes
    void checkProperties(const std::filesystem::path &directory) {
        PropertiesSettings defaults;
        require(defaults.getServerPerformanceWarningThresholdMs() == 125, "the default threshold is not 125 ms");
        require(defaults.getServerPerformanceWarningCooldownMinutes() == 2, "the default cooldown is not 2 minutes");
        const std::string generated = PropertiesSettings::getDefaultContents();
        require(generated.find("server-performance-warning-threshold-ms=125\n") != std::string::npos
                        && generated.find("server-performance-warning-cooldown-minutes=2\n") != std::string::npos,
                "generated properties omit the performance warning settings");

        auto disabled = settings(directory, "server-performance-warning-threshold-ms=-5\n"
                                            "server-performance-warning-cooldown-minutes=0\n");
        require(disabled.getInvalidProperties().empty(), "a negative threshold or a zero cooldown was refused");
        require(disabled.getServerPerformanceWarningThresholdMs() == -5, "a negative threshold was not kept");

        auto negative = settings(directory, "server-performance-warning-cooldown-minutes=-1\n");
        require(!negative.getInvalidProperties().empty(), "a negative cooldown was accepted");
    }

    void checkWarnings() {
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        ServerPerformanceWarning warning;
        require(!warning.onTick(125ms, start, 125, 2), "a tick of exactly the threshold warned");
        require(warning.onTick(126ms, start, 125, 2), "the first slow tick did not warn");
        require(!warning.onTick(500ms, start + 119s, 125, 2), "a slow tick within the cooldown warned");
        require(warning.onTick(126ms, start + 120s, 125, 2), "a slow tick after the cooldown did not warn");

        ServerPerformanceWarning off;
        require(!off.onTick(10s, start, 0, 2) && !off.onTick(10s, start, -1, 2),
                "a threshold of 0 or less still warned");

        ServerPerformanceWarning everyTick;
        require(everyTick.onTick(200ms, start, 125, 0) && everyTick.onTick(200ms, start, 125, 0),
                "a cooldown of 0 did not warn on every slow tick");
    }
}

int main() {
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-performance-warning-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        checkProperties(directory);
        checkWarnings();
        std::cout << "server performance warning checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
