#pragma once

#include "World/Level/Block/BlockState.h"

#include <cstdint>

namespace BlockLightProperties {

    int32_t packed(const BlockState &state);

    inline int lightLevel(int32_t packed) {
        return packed & 0xFF;
    }

    inline int lightFilter(int32_t packed) {
        return (packed >> 8) & 0xFF;
    }

    // everything but the emission: blocks with the same value let light through alike
    inline int32_t passage(int32_t packed) {
        return packed >> 8;
    }

    inline bool diffusesSkyLight(int32_t packed) {
        return (packed & (1 << 16)) != 0;
    }

    // whether the sky stops lighting a column in full at this block: the heightmap is above it
    inline bool holdsSkyLight(int32_t packed) {
        return lightFilter(packed) > 1 || diffusesSkyLight(packed);
    }

    inline bool isTransparent(int32_t packed) {
        return (packed & (1 << 17)) != 0;
    }

}
