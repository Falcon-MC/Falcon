#pragma once

#include "Core/Math/Vector3f.h"

#include <algorithm>
#include <cmath>

struct AxisAlignedBB {
    // a box rebuilt from its actor's position is off by a rounding: this deep, two boxes still only touch
    static constexpr float CONTACT_TOLERANCE = 1.0e-3f;

    float mMinX = 0.0f;
    float mMinY = 0.0f;
    float mMinZ = 0.0f;
    float mMaxX = 0.0f;
    float mMaxY = 0.0f;
    float mMaxZ = 0.0f;

    AxisAlignedBB() = default;

    AxisAlignedBB(float minX, float minY, float minZ, float maxX, float maxY, float maxZ)
            : mMinX(minX), mMinY(minY), mMinZ(minZ), mMaxX(maxX), mMaxY(maxY), mMaxZ(maxZ) {
    }

    bool isEmpty() const {
        return mMinX >= mMaxX || mMinY >= mMaxY || mMinZ >= mMaxZ;
    }

    // the gap between the two boxes, 0 when they touch or overlap: how the game measures actor to actor ranges
    float distanceTo(const AxisAlignedBB &other) const {
        const auto gap = [](float minA, float maxA, float minB, float maxB) {
            return minA > maxB ? minA - maxB : minB > maxA ? minB - maxA : 0.0f;
        };
        const float x = gap(mMinX, mMaxX, other.mMinX, other.mMaxX);
        const float y = gap(mMinY, mMaxY, other.mMinY, other.mMaxY);
        const float z = gap(mMinZ, mMaxZ, other.mMinZ, other.mMaxZ);
        return std::sqrt(x * x + y * y + z * z);
    }

    AxisAlignedBB offset(float x, float y, float z) const {
        return AxisAlignedBB(mMinX + x, mMinY + y, mMinZ + z, mMaxX + x, mMaxY + y, mMaxZ + z);
    }

    AxisAlignedBB expand(float x, float y, float z) const {
        return AxisAlignedBB(mMinX - x, mMinY - y, mMinZ - z, mMaxX + x, mMaxY + y, mMaxZ + z);
    }

    AxisAlignedBB addCoord(float x, float y, float z) const {
        AxisAlignedBB result = *this;
        if (x < 0.0f)
            result.mMinX += x;
        else
            result.mMaxX += x;

        if (y < 0.0f)
            result.mMinY += y;
        else
            result.mMaxY += y;

        if (z < 0.0f)
            result.mMinZ += z;
        else
            result.mMaxZ += z;

        return result;
    }

    float calculateXOffset(const AxisAlignedBB &other, float x) const {
        if (_passesBy(other.mMinY, other.mMaxY, mMinY, mMaxY) || _passesBy(other.mMinZ, other.mMaxZ, mMinZ, mMaxZ))
            return x;
        return _clip(other.mMinX, other.mMaxX, mMinX, mMaxX, x);
    }

    float calculateYOffset(const AxisAlignedBB &other, float y) const {
        if (_passesBy(other.mMinX, other.mMaxX, mMinX, mMaxX) || _passesBy(other.mMinZ, other.mMaxZ, mMinZ, mMaxZ))
            return y;
        return _clip(other.mMinY, other.mMaxY, mMinY, mMaxY, y);
    }

    float calculateZOffset(const AxisAlignedBB &other, float z) const {
        if (_passesBy(other.mMinX, other.mMaxX, mMinX, mMaxX) || _passesBy(other.mMinY, other.mMaxY, mMinY, mMaxY))
            return z;
        return _clip(other.mMinZ, other.mMaxZ, mMinZ, mMaxZ, z);
    }

    bool isVectorInside(float x, float y, float z) const {
        return x >= mMinX && x <= mMaxX && y >= mMinY && y <= mMaxY && z >= mMinZ && z <= mMaxZ;
    }

    bool isVectorInside(const Vector3f &position) const {
        return isVectorInside(position.x, position.y, position.z);
    }

    bool intersectsWith(const AxisAlignedBB &other, float epsilon) const {
        if (other.mMaxX - mMinX <= epsilon || mMaxX - other.mMinX <= epsilon)
            return false;

        if (other.mMaxY - mMinY <= epsilon || mMaxY - other.mMinY <= epsilon)
            return false;

        return other.mMaxZ - mMinZ > epsilon && mMaxZ - other.mMinZ > epsilon;
    }

    bool intersectsWith(const AxisAlignedBB &other) const {
        return intersectsWith(other, 1.0E-5f);
    }

    float getAverageEdgeLength() const {
        return ((mMaxX - mMinX) + (mMaxY - mMinY) + (mMaxZ - mMinZ)) / 3.0f;
    }

private:
    static bool _passesBy(float moverMin, float moverMax, float min, float max) {
        return moverMax <= min + CONTACT_TOLERANCE || moverMin >= max - CONTACT_TOLERANCE;
    }

    // how much of the move is left before the mover touches this side; a box already inside is not held
    static float _clip(float moverMin, float moverMax, float min, float max, float move) {
        if (move > 0.0f && moverMax <= min + CONTACT_TOLERANCE)
            return std::min(move, std::max(min - moverMax, 0.0f));
        if (move < 0.0f && moverMin >= max - CONTACT_TOLERANCE)
            return std::max(move, std::min(max - moverMin, 0.0f));
        return move;
    }
};
