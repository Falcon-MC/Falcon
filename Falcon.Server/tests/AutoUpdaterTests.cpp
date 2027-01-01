#include "Server/AutoUpdater.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void write(const std::filesystem::path &path, const std::string &text) {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string read(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), {});
    }

    void digests() {
        const std::string digest(64, 'a');
        require(AutoUpdater::digestIn(digest + "  FalconServer.exe\n") == digest, "a digest file was not read");
        require(AutoUpdater::digestIn(std::string(64, 'A') + "\n") == digest, "a digest in capitals was not read");
        require(AutoUpdater::digestIn("Not Found").empty() && AutoUpdater::digestIn("").empty()
                        && AutoUpdater::digestIn(std::string(63, 'a') + "g  x").empty(),
                "something else was taken for a digest");
    }

    void keptUpdate(const std::filesystem::path &folder) {
        const std::filesystem::path executable = folder / "kept";
        write(executable, "one");
        std::filesystem::permissions(executable, std::filesystem::perms::owner_all);
        std::string error;
        require(AutoUpdater::install(executable, "two", "2", error), "the update was not installed");
        require(read(executable) == "two" && read(folder / "kept.old") == "one", "the builds are not in their places");
        require((std::filesystem::status(executable).permissions() & std::filesystem::perms::owner_exec)
                        != std::filesystem::perms::none,
                "the update cannot be run");

        // a newer one before the restart: the build to come back to is still the one that runs
        AutoUpdater::confirm(executable);
        require(AutoUpdater::install(executable, "three", "3", error), "the second update was not installed");
        require(read(executable) == "three" && read(folder / "kept.old") == "one", "the running build was lost");

        require(AutoUpdater::recover(executable) == AutoUpdater::Recovery::None, "the first start came back at once");
        AutoUpdater::confirm(executable);
        require(AutoUpdater::recover(executable) == AutoUpdater::Recovery::None && read(executable) == "three",
                "an update that works was taken back");
    }

    void refusedUpdate(const std::filesystem::path &folder) {
        const std::filesystem::path executable = folder / "refused";
        write(executable, "one");
        std::string error;
        require(AutoUpdater::install(executable, "two", "2", error), "the update was not installed");
        require(AutoUpdater::recover(executable) == AutoUpdater::Recovery::None, "the first start came back at once");
        // a port in use says nothing of the build
        AutoUpdater::postpone(executable);
        require(AutoUpdater::recover(executable) == AutoUpdater::Recovery::None, "a postponed start counted");

        require(AutoUpdater::recover(executable) == AutoUpdater::Recovery::Restored && read(executable) == "one",
                "the build before did not come back after a crash");
        require(AutoUpdater::isRefused(executable, "2") && !AutoUpdater::isRefused(executable, "3"),
                "the build that crashed would be installed again");
        require(AutoUpdater::recover(executable) == AutoUpdater::Recovery::None, "it came back twice");
    }
}

int main() {
    const auto folder = std::filesystem::temp_directory_path()
                        / ("falcon-auto-updater-"
                           + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(folder);
        digests();
        keptUpdate(folder);
        refusedUpdate(folder);
        std::cout << "auto updater checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    return result;
}
