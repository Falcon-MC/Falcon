#pragma once

#include <string>
#include <vector>

struct FogCommandComponent {
    static constexpr bool in_place_delete = true;

    struct Entry {
        std::string mId;
        std::string mTag;
    };

    // bottom first
    std::vector<Entry> mStack;
};
