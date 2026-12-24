#pragma once

#include <string>

struct UserEntityIdentifierComponent {
    static constexpr bool in_place_delete = true;

    std::string mUuid;
    std::string mXuid;
    std::string mPlayFabId;
};
