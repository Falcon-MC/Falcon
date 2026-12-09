#include "World/Level/BaseGameVersion.h"

#include <array>
#include <cctype>
#include <tuple>

BaseGameVersion BaseGameVersion::parse(const std::string &text) {
    BaseGameVersion version;
    std::array<int32_t, 3> parts{};
    size_t part = 0;
    size_t digits = 0;
    for (const char c: text) {
        if (c == '.') {
            if (digits == 0 || ++part == parts.size())
                return version;
            digits = 0;
            continue;
        }
        if (!std::isdigit((unsigned char) c) || digits == 9)
            return version;
        parts[part] = parts[part] * 10 + (c - '0');
        ++digits;
    }
    if (digits == 0)
        return version;

    version.mAny = false;
    version.mMajor = parts[0];
    version.mMinor = parts[1];
    version.mPatch = parts[2];
    return version;
}

bool BaseGameVersion::isBefore(int32_t major, int32_t minor, int32_t patch) const {
    return !mAny && std::tie(mMajor, mMinor, mPatch) < std::tie(major, minor, patch);
}
