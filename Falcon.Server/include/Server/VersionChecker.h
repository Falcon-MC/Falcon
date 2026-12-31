#pragma once

#include <string>

namespace VersionChecker {
    // which builds are looked at: Current follows the running one, a nightly the nightlies and a release the releases
    enum class Channel { Current, Release, Nightly };

    // of the auto-update setting; Current for off
    Channel channelOf(const std::string &setting);

    // install: a newer build is downloaded for the next start, and looked for again every few hours
    void checkForUpdatesAsync(Channel channel, bool install);

    // one look now, installing what is newer; false while another look is running
    bool updateNow(Channel channel);

    std::string takeAvailableUpdate();

}
