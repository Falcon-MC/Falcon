#include "World/Level/LevelGen/Overworld/Terrain/LatticeNoise.h"

#include "World/Level/LevelGen/Noise/NoiseMath.h"

#include <array>
#include <cmath>
#include <vector>

namespace {

    const float GRADIENTS[16][3] = {{1.0f, 1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {-1.0f, -1.0f, 0.0f},
                                    {1.0f, 0.0f, 1.0f}, {-1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, -1.0f},
                                    {0.0f, 1.0f, 1.0f}, {0.0f, -1.0f, 1.0f}, {0.0f, 1.0f, -1.0f}, {0.0f, -1.0f, -1.0f},
                                    {1.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 1.0f}, {-1.0f, 1.0f, 0.0f}, {0.0f, -1.0f, -1.0f}};

    float fadePolynomial(float t) {
        return (t * 6.0f + -15.0f) * t + 10.0f;
    }

    struct LatticeY {
        int32_t mSection;
        float mFade;
        float mGradient;
        bool mUseOrigin;
    };

}

LatticeNoise::LatticeNoise(XoroshiroRandom &random) : mPermutation() {
    const float x = random.nextFloat();
    const float y = random.nextFloat();
    const float z = random.nextFloat();
    mOriginX = x * 256.0f;
    mOriginY = y * 256.0f;
    mOriginZ = z * 256.0f;

    for (int32_t i = 0; i < 256; i++)
        mPermutation[static_cast<size_t>(i)] = i;

    for (int32_t i = 0; i < 256; i++) {
        const int32_t j = i + random.nextExclusiveInt(256 - i);
        const int32_t swapped = mPermutation[static_cast<size_t>(i)];
        mPermutation[static_cast<size_t>(i)] = mPermutation[static_cast<size_t>(j)];
        mPermutation[static_cast<size_t>(j)] = swapped;
        mPermutation[static_cast<size_t>(i + 256)] = mPermutation[static_cast<size_t>(i)];
    }

    // adjacent z corners share a lookup, with the permutation wrapping after entry 255
    for (int32_t i = 0; i < 256; ++i) {
        for (int32_t j = 0; j < 2; ++j) {
            const float *gradient = GRADIENTS[_permutation(i + j) & 15];
            GradientPair &pair = mGradients[(size_t) i];
            pair.mX[j] = gradient[0];
            pair.mY[j] = gradient[1];
            pair.mZ[j] = gradient[2];
        }
    }
}

void LatticeNoise::addLattice(float *output, const float *start, int32_t countX, int32_t countY, int32_t countZ,
                              const float *scale, float frequency) const {
    const float amplitude = 1.0f / frequency;

    // y lattice points in the origin's own unit keep the origin's fraction instead of their own
    const float originY = scale[1] * 0.0f + mOriginY;
    const int32_t originSection = NoiseMath::truncateToInt(originY);
    const float originFraction = originY - static_cast<float>(originSection);

    // these values depend only on y; the corner cache still walks points in their original order
    std::array<LatticeY, 64> localPoints;
    std::vector<LatticeY> extendedPoints;
    if (countY > static_cast<int32_t>(localPoints.size()))
        extendedPoints.resize(static_cast<size_t>(countY));
    LatticeY *const points = extendedPoints.empty() ? localPoints.data() : extendedPoints.data();
    for (int32_t iy = 0; iy < countY; iy++) {
        const float fy = (static_cast<float>(iy) + start[1]) * scale[1] + mOriginY;
        const float floorY = std::floor(fy);
        const float localY = fy - floorY;
        const int32_t section = NoiseMath::truncateToInt(floorY) & 0xFF;
        const bool useOrigin = originSection == NoiseMath::truncateToInt(fy);
        const float gradientY = useOrigin ? originFraction : localY - std::floor(localY / scale[1]) * scale[1];
        const float fadeY = (localY * localY * localY) * fadePolynomial(localY);
        points[iy] = {section, fadeY, gradientY, useOrigin};
    }

    // set once per call like the game: a column can reuse the previous column's corners
    int32_t cachedSection = -1;
    using Four = float __attribute__((vector_size(16)));
    Four corners{};
    size_t index = 0;

    for (int32_t ix = 0; ix < countX; ix++) {
        const float fx = (static_cast<float>(ix) + start[0]) * scale[0] + mOriginX;
        const float floorX = std::floor(fx);
        const int32_t sectionX = NoiseMath::truncateToInt(floorX) & 0xFF;
        const float localX = fx - floorX;
        const float fadeX = fadePolynomial(localX) * (localX * localX * localX);
        const float localX1 = localX + -1.0f;

        for (int32_t iz = 0; iz < countZ; iz++) {
            const float fz = (static_cast<float>(iz) + start[2]) * scale[2] + mOriginZ;
            const float floorZ = std::floor(fz);
            const int32_t sectionZ = NoiseMath::truncateToInt(floorZ) & 0xFF;
            const float localZ = fz - floorZ;
            const float fadeZ = fadePolynomial(localZ) * (localZ * localZ * localZ);
            const float localZ1 = localZ + -1.0f;

            for (int32_t iy = 0; iy < countY; iy++) {
                const LatticeY &point = points[iy];
                const int32_t sectionY = point.mSection;

                // the game reuses the corner values of the first point of a y section
                if (point.mUseOrigin || sectionY != cachedSection) {
                    const float gradientY = point.mGradient;
                    const int32_t a = _permutation(sectionX) + sectionY;
                    const int32_t b = _permutation(sectionX + 1) + sectionY;
                    const int32_t aa = _permutation(a) + sectionZ;
                    const int32_t ab = _permutation(a + 1) + sectionZ;
                    const int32_t ba = _permutation(b) + sectionZ;
                    const int32_t bb = _permutation(b + 1) + sectionZ;
                    const float gradientY1 = gradientY + -1.0f;

                    const Four ys = {gradientY, gradientY, gradientY1, gradientY1};
                    const Four zs = {localZ, localZ1, localZ, localZ1};
                    const auto plane = [&](int32_t bottom, int32_t top, float x) {
                        const GradientPair &low = mGradients[(size_t) (bottom & 255)];
                        const GradientPair &high = mGradients[(size_t) (top & 255)];
                        const Four gx = {low.mX[0], low.mX[1], high.mX[0], high.mX[1]};
                        const Four gy = {low.mY[0], low.mY[1], high.mY[0], high.mY[1]};
                        const Four gz = {low.mZ[0], low.mZ[1], high.mZ[0], high.mZ[1]};
                        return gz * zs + (gy * ys + gx * x);
                    };
                    const Four low = plane(aa, ab, localX);
                    const Four high = plane(ba, bb, localX1);
                    corners = (high - low) * fadeX + low;
                    cachedSection = sectionY;
                }

                const float fadeY = point.mFade;
                const float farZ = (corners[3] - corners[1]) * fadeY + corners[1];
                const float nearZ = (corners[2] - corners[0]) * fadeY + corners[0];
                const float value = (farZ - nearZ) * fadeZ + nearZ;
                output[index] = value * amplitude + output[index];
                index++;
            }
        }
    }
}
