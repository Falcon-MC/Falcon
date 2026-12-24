#pragma once

#include "Core/Math/Vector3i.h"

#include <functional>
#include <random>

class BlockManager;
class Level;
class ServerPlayer;

// what a plant or its ground grows into at once: a tree, a huge mushroom, a patch of moss
namespace PlantFeature {
    using Placer = std::function<void(BlockManager &, std::mt19937 &)>;

    // false, and nothing changed, when `place` found no room or a plugin refused the growth at `origin`
    bool grow(Level &level, const Vector3i &origin, ServerPlayer *player, const Placer &place);

    // the chance bone meal has to work, passed over by a creative player and the super fertilizer
    bool takes(float chance, const ServerPlayer *player, bool rapid);
}
