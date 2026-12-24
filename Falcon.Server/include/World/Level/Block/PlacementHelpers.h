#pragma once

#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockQuery.h"

#include <string>

namespace PlacementHelpers {
    using BlockQuery::stateAt;

    extern const std::string SLAB_SUFFIX;
    extern const std::string DOUBLE_SLAB_SUFFIX;
    extern const std::string COPPER_SLAB_SUFFIX;
    extern const std::string DOUBLE_COPPER_SLAB_SUFFIX;

    BlockState belowOf(Level &level, const Vector3i &position);

    bool hasSolidFace(const BlockState &state, int face);

    // one more in the block of `identifier` that was clicked, or that stands where the new one would go. `countState`
    // is one less than what the block holds, `last` its highest value
    PlacementMergeResult addOneMore(Level &level, const Vector3i &clickedPosition, const std::string &identifier,
                                    const char *countState, int32_t last, Vector3i &position, BlockState &state);

    std::string replaceSuffix(const std::string &identifier, const std::string &suffix, const std::string &replacement);
}
