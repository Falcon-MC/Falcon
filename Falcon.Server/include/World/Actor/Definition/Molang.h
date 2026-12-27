#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

#include "Core/NBT/Tag.h"

class Actor;

struct MolangValue {
    double mNumber = 0.0;
    std::string mString;
    bool mIsString = false;

    static MolangValue ofNumber(double number);

    static MolangValue ofString(std::string string);

    bool isTrue() const;
};

struct MolangContext {
    bool mLastHitByPlayer = false;
    int32_t mPlayerLevel = 0;
    // read by query.block_state
    const Tag *mBlockStates = nullptr;
    std::unordered_map<std::string, MolangValue> *mVariables = nullptr;
    double mAnimationTime = 0.0;
    double mStateTime = 0.0;
    bool mAnyAnimationFinished = false;
    bool mAllAnimationsFinished = false;
    std::function<bool(const std::string &)> mHasTag = {};
};

class Molang {
public:
    static MolangValue evaluate(const std::string &expression, const Actor &actor);

    static MolangValue evaluate(const std::string &expression, const Actor &actor, const MolangContext &context);

    static bool matchesTags(const std::string &expression, std::function<bool(const std::string &)> hasTag);

    // a block permutation condition: no actor, only query.block_state
    static MolangValue evaluateForBlock(const std::string &expression, const Tag &states);
};
