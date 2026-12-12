#pragma once

#include <cstdint>

class ClimateAttributes {
public:
    float mTemperature = 0.5f;
    float mDownfall = 0.5f;
    bool mRain = true;
    // snow_accumulation, in blocks: falling snow builds a column up to the maximum (any height at 0), and the weather
    // melts it back down to the minimum out of the snow
    float mSnowAccumulationMin = 0.0f;
    float mSnowAccumulationMax = 0.0f;

    static const ClimateAttributes *getForBiome(int32_t biomeId);
};
