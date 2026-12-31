#pragma once

#include <filesystem>
#include <string>

// puts a published build in the place of the running executable, for the next start; the one before stays beside it and
// comes back by itself when the new one does not get through its first start
namespace AutoUpdater {
    enum class Recovery { None, Restored };

    // the build of this system in a release; empty when none is published for it
    std::string assetName();

    std::filesystem::path executablePath();

    // blocking: downloads the build of that release, checks it against its published digest and installs it
    bool update(const std::string &tag, const std::string &version);

    // the digest of a .sha256 file, "<64 hex digits>  <name>"; empty when it is not one
    std::string digestIn(const std::string &text);

    bool install(const std::filesystem::path &executable, const std::string &data, const std::string &version,
                 std::string &error);

    // at start: Restored when the last start of a new build never got through, the old one is then back in its place
    Recovery recover(const std::filesystem::path &executable);

    // the running build works: it is kept
    void confirm(const std::filesystem::path &executable);

    // stopped on its own before it ran, on a port in use or a wrong setting: the next start is the first one again
    void postpone(const std::filesystem::path &executable);

    // the version that did not start: it is not installed again
    bool isRefused(const std::filesystem::path &executable, const std::string &version);

    // starts the executable again in place of this process; returns when the system cannot
    void restart(const std::filesystem::path &executable, char **arguments);
}
