#pragma once

#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3i.h"

#include <cmath>
#include <functional>
#include <vector>

class Actor;
class Level;
class ServerNetworkHandler;

// the actors a pressure plate or a trip wire feels
class BlockOccupants {
public:
    static AxisAlignedBB boxOf(const Actor &actor);

    // living, not spectating, dropped items included
    static void forEachActor(ServerNetworkHandler &owner, Level &level, const std::function<void(Actor &)> &visit);

    static std::vector<Actor *> within(ServerNetworkHandler &owner, Level &level, const AxisAlignedBB &box);

    // the cells a box crosses, not the ones it only touches
    template <typename Visitor>
    static void forEachCell(const AxisAlignedBB &box, Visitor visit) {
        const auto low = [](float value) { return (int32_t) std::floor(value + AxisAlignedBB::CONTACT_TOLERANCE); };
        const auto high = [](float value) { return (int32_t) std::floor(value - AxisAlignedBB::CONTACT_TOLERANCE); };
        for (int32_t x = low(box.mMinX); x <= high(box.mMaxX); ++x) {
            for (int32_t z = low(box.mMinZ); z <= high(box.mMaxZ); ++z) {
                for (int32_t y = low(box.mMinY); y <= high(box.mMaxY); ++y)
                    visit(Vector3i(x, y, z));
            }
        }
    }
};
