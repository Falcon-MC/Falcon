#include "World/Level/Block/Actor/FurnaceBlockActor.h"

#include "World/Level/Block/FurnaceBlock.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

namespace {
    const char *TAG_KIND = "FurnaceKind";
    const char *TAG_BURN_TIME = "BurnTime";
    const char *TAG_BURN_DURATION = "BurnDuration";
    const char *TAG_COOK_TIME = "CookTime";
    const char *TAG_STORED_EXPERIENCE = "StoredXPInt";

    int32_t wholeExperience(float experience) {
        return (int32_t) std::min<double>(std::max(0.0f, experience), std::numeric_limits<int32_t>::max());
    }

    std::mt19937 &experienceRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

const char *FurnaceBlockActor::getBlockActorId() const {
    switch (mKind) {
        case FurnaceKind::BlastFurnace:
            return BLAST_FURNACE_ID;
        case FurnaceKind::Smoker:
            return SMOKER_ID;
        default:
            return BLOCK_ACTOR_ID;
    }
}

Tag FurnaceBlockActor::saveNbt() const {
    Tag data = mInventory.saveNbt();
    data.putInt(TAG_KIND, (int32_t) mKind);
    data.putShort(TAG_BURN_TIME, (int16_t) mBurnTime);
    data.putShort(TAG_BURN_DURATION, (int16_t) mMaxBurnTime);
    data.putShort(TAG_COOK_TIME, (int16_t) mCookTime);
    data.putInt(TAG_STORED_EXPERIENCE, wholeExperience(mStoredExperience));
    data.putFloat("FalconStoredXp", mStoredExperience);
    return data;
}

void FurnaceBlockActor::loadNbt(const Tag &data, const PacketCodecContext &context) {
    // a save without the kind keeps the one its id gave
    if (data.contains(TAG_KIND))
        mKind = (FurnaceKind) data.getInt(TAG_KIND);
    mBurnTime = data.getShort(TAG_BURN_TIME);
    mMaxBurnTime = data.getShort(TAG_BURN_DURATION);
    mCookTime = data.getShort(TAG_COOK_TIME);
    const int32_t legacy = data.contains("StoredXP", Tag::Type::Short)
                           ? static_cast<uint16_t>(data.getShort("StoredXP")) : data.getShort("StoredXpInt");
    const int32_t stored = data.getInt(TAG_STORED_EXPERIENCE, legacy);
    mStoredExperience = data.getFloat("FalconStoredXp", (float) stored);
    // a vanilla save can change the whole points without updating the extra fraction
    if (data.contains(TAG_STORED_EXPERIENCE) && wholeExperience(mStoredExperience) != stored)
        mStoredExperience = (float) stored;
    mInventory.loadNbt(data, context);
}

bool FurnaceBlockActor::tick(ServerNetworkHandler &owner) {
    if (mLevel == nullptr)
        return true;

    const BlockState *state = mLevel->peekBlockPtr(mPosition.x, mPosition.y, mPosition.z);
    if (state == nullptr)
        return true;

    if (!FurnaceBlock::matches(*state))
        return false;

    InventoryManager::tickStoredFurnace(owner, *this);
    return true;
}

int32_t FurnaceBlockActor::takeStoredExperience() {
    const float whole = std::floor(mStoredExperience);
    const float fraction = mStoredExperience - whole;
    const bool roundUp = std::uniform_real_distribution<float>(0.0f, 1.0f)(experienceRandom()) < fraction;
    mStoredExperience = 0.0f;
    return wholeExperience(whole + (roundUp ? 1.0f : 0.0f));
}
