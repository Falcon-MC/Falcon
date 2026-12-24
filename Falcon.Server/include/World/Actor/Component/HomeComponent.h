#pragma once

#include "Core/Math/Vector3f.h"
#include "World/Level/Dimension/Dimension.h"

#include <cstdint>
#include <optional>

struct HomeComponent {
    static constexpr bool in_place_delete = true;

    // empty once the block of home_block_list is gone from there: the mob had a home and has none now
    std::optional<Vector3f> mPosition;
    // not in the older saves: wherever the mob is then
    std::optional<DimensionType> mDimension;
    // since the block was last looked at
    int32_t mCheckTicks = 0;
};
