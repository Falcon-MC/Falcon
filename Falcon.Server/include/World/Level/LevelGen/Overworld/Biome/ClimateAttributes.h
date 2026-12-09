#pragma once

#include <cstdint>

class ClimateAttributes {
public:
    float mTemperature = 0.5f;
    float mDownfall = 0.5f;
    bool mRain = true;
    // snow_accumulation's minimum, in blocks: a snow column above it melts down to it out of the snow
    float mSnowAccumulationMin = 0.0f;

    static const ClimateAttributes *getForBiome(int32_t biomeId);
};
