#pragma once

#include "Core/NBT/Tag.h"
#include "Protocol/Types/BlockDefinition.h"
#include "Protocol/Types/ItemDefinition.h"

#include <memory>
#include <string>
#include <vector>

class ItemStack {
public:
    static ItemStack air();

    bool operator==(const ItemStack &other) const {
        return mDefinition == other.mDefinition && mBlockDefinition == other.mBlockDefinition
               && mCount == other.mCount && mDamage == other.mDamage && mTag == other.mTag
               && mCanPlace == other.mCanPlace && mCanBreak == other.mCanBreak
               && mBlockingTicks == other.mBlockingTicks && mUsingNetId == other.mUsingNetId
               && mNetId == other.mNetId && mUserData == other.mUserData;
    }

    bool isAir() const {
        return mDefinition == nullptr || mDefinition->isAir();
    }

    std::shared_ptr<ItemDefinition> mDefinition;
    std::shared_ptr<BlockDefinition> mBlockDefinition;
    int mCount = 0;
    int mDamage = 0;
    Tag mTag;
    std::vector<std::string> mCanPlace;
    std::vector<std::string> mCanBreak;
    int64_t mBlockingTicks = 0;
    bool mUsingNetId = false;
    int32_t mNetId = 0;
    std::string mUserData;
};
