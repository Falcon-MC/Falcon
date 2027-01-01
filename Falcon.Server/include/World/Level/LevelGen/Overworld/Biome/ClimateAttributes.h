#pragma once

#include <cstdint>
#include <optional>

class ClimateAttributes {
public:
    float mTemperature = 0.5f;
    float mDownfall = 0.5f;
    bool mRain = true;
    // snow_accumulation, in blocks: falling snow builds a column up to the maximum (any height at 0), and the weather
    // melts it back down to the minimum out of the snow
    float mSnowAccumulationMin = 0.0f;
    float mSnowAccumulationMax = 0.0f;

    // is_humid of minecraft:humidity; without it the downfall decides
    std::optional<bool> mHumid;

    // fire burns and spreads less readily in a humid biome
    bool isHumid() const {
        return mHumid.value_or(mDownfall > HUMID_DOWNFALL);
    }

    static const ClimateAttributes *getForBiome(int32_t biomeId);

private:
    static constexpr float HUMID_DOWNFALL = 0.85f;
};
