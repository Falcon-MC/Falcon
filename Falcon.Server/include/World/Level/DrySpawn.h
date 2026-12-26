#pragma once

#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <optional>

class Level;

// keeps the players who start in a world out of the water: main thread only
class DrySpawn {
public:
    // the nearest dry ground to a column, which loads the chunks it looks at; nullopt when there is none around
    static std::optional<Vector3i> findAround(Level &level, int32_t x, int32_t z);

    // the spawn itself, or the dry ground next to one over a liquid: set there, or picked there by an older version
    Vector3i settle(Level &level, const Vector3i &spawn);

private:
    static bool _isDryGround(Level &level, const Vector3i &place);

    // the last search, kept as long as its answer holds
    std::optional<Vector3i> mSpawn;
    std::optional<Vector3i> mGround;
};
