#pragma once

#include "World/Level/Dimension/Dimension.h"

struct DimensionTypeComponent {
    static constexpr bool in_place_delete = true;

    DimensionType mDimensionType = DimensionType::Overworld;
};
