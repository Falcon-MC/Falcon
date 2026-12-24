#pragma once

#include "World/Level/Block/BlockState.h"
#include "Core/Math/Vector3i.h"

class Level;

namespace BlockSupport {
    Vector3i supportOf(const Vector3i &position, int blockFace);

    bool isSolid(const BlockState &state);

    bool isReplaceable(const BlockState &state);

    bool isAttachable(const BlockState &support, int blockFace);

    bool isSolidOrCauldron(const BlockState &support);

    // what a hanging or standing block rests on: anything but air, liquids, plants, fire and the like
    bool canHold(const BlockState &support);

    // whether the block on that side of `position` holds it; an unloaded one is taken to
    bool isHeldFrom(Level &level, const Vector3i &position, int side);
}
