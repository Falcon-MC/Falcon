#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <optional>

class Level;
class MobActor;

// what the blocks say to a mob that follows a path
namespace PathTerrain {

    // the ground a straight walk asks for under the body
    enum class Ground { Any, Solid, NotLiquid };

    struct Walk {
        int32_t mWidth;
        int32_t mHeight;
        Ground mGround;
    };

    Vector3i blockAt(const Vector3f &position);

    // the block behind a point of a path: the low corner of the blocks a body of that width fills
    Vector3i blockOfPoint(const Vector3f &point, float width);

    // only air in the blocks a body of this width fills at that height; an unloaded block is not air
    bool isFootprintAir(Level &level, const Vector3f &position, float width);

    // the highest of the position and of the blocks a body of the mob's width fills at that height
    float groundUnder(Level &level, const MobActor &mob, const Vector3f &position);

    // the top of the collision box in that block; empty without one
    std::optional<float> topOf(Level &level, const MobActor &mob, const Vector3i &block);

    // the same for a box lower than a full block that leaves the top of its block open: a bottom slab, a snow layer
    std::optional<float> lowTopOf(Level &level, const MobActor &mob, const Vector3i &block);

    bool isWater(Level &level, const Vector3i &block);

    // only water in the blocks between the two ends
    bool isWaterWay(Level &level, const Vector3f &from, const Vector3f &to);

    // a straight line on x and z at the height of `from`
    bool isWalkWay(Level &level, const MobActor &mob, const Vector3f &from, const Vector3f &to, const Walk &walk);

}
