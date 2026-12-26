#include "World/Level/LevelGen/Overworld/Biome/OverworldSpawnSearch.h"

#include "World/Level/LevelGen/Overworld/Biome/OverworldBiomeParameters.h"
#include "World/Level/LevelGen/Overworld/Terrain/OverworldClimate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {
    using Parameter = OverworldBiomeParameters::Parameter;

    constexpr float FULL_TURN = 6.2831855f;
    // the climate goes first: its smallest step is worth 2048 blocks
    constexpr int64_t CLIMATE_WEIGHT = 2048 * 2048;

    Parameter span(float min, float max) {
        return Parameter{OverworldBiomeParameters::quantize(min), OverworldBiomeParameters::quantize(max)};
    }

    int64_t squaredDistance(float value, const Parameter &range) {
        // the game quantizes the climate twice, which can lose one step
        const int64_t first = OverworldBiomeParameters::quantize(value);
        const int64_t quantized = OverworldBiomeParameters::quantize((float) ((double) first / 10000.0));
        const int64_t distance = std::max({range.mMin - quantized, quantized - range.mMax, (int64_t) 0});
        return distance * distance;
    }

    int64_t distanceFromDryLand(const OverworldClimate::Column &column) {
        static const Parameter ANY = span(-1.0f, 1.0f);
        static const Parameter INLAND = span(-0.11f, 1.0f);
        // the rivers run where the ridges are close to 0
        static const Parameter ONE_BANK = span(-1.0f, -0.16f);
        static const Parameter OTHER_BANK = span(0.16f, 1.0f);

        return squaredDistance(column.mTemperature, ANY) + squaredDistance(column.mVegetation, ANY)
               + squaredDistance(column.mContinentalness, INLAND) + squaredDistance(column.mErosion, ANY)
               + std::min(squaredDistance(column.mRidges, ONE_BANK), squaredDistance(column.mRidges, OTHER_BANK));
    }

    struct Candidate {
        int32_t mX = 0;
        int32_t mZ = 0;
        int64_t mScore = 0;
    };

    Candidate candidateAt(const OverworldClimate &climate, int32_t x, int32_t z) {
        const int64_t distance = (int64_t) x * x + (int64_t) z * z;
        return Candidate{x, z, distance + distanceFromDryLand(climate.sampleColumn(x >> 2, z >> 2)) * CLIMATE_WEIGHT};
    }

    // circles around a candidate, one step apart, with a place at every step along them
    Candidate searchAround(const OverworldClimate &climate, const Candidate &center, int32_t step, int32_t farthest) {
        Candidate best = center;
        float angle = 0.0f;
        for (int32_t radius = step; radius <= farthest;) {
            const Candidate candidate = candidateAt(climate, center.mX + (int32_t) (std::sin(angle) * (float) radius),
                                                    center.mZ + (int32_t) (std::cos(angle) * (float) radius));
            if (candidate.mScore < best.mScore)
                best = candidate;

            angle += (float) step / (float) radius;
            if (angle > FULL_TURN) {
                angle = 0.0f;
                radius += step;
            }
        }
        return best;
    }
}

Vector2i OverworldSpawnSearch::find(const OverworldClimate &climate) {
    const Candidate coarse = searchAround(climate, candidateAt(climate, 0, 0), 512, 2048);
    const Candidate fine = searchAround(climate, coarse, 32, 512);
    return Vector2i(fine.mX, fine.mZ);
}
