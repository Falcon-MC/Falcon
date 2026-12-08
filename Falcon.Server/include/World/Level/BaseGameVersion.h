#pragma once

#include <cstdint>
#include <string>

// the game version a world's gameplay is pinned to, level.dat's baseGameVersion; "*" follows the running game
class BaseGameVersion {
public:
    // "*", an empty or a malformed value follow the running game
    static BaseGameVersion parse(const std::string &text);

    // never for a world that follows the running game
    bool isBefore(int32_t major, int32_t minor, int32_t patch) const;

private:
    bool mAny = true;
    int32_t mMajor = 0;
    int32_t mMinor = 0;
    int32_t mPatch = 0;
};
