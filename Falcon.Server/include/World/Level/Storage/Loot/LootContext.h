#pragma once

#include "Core/NBT/Tag.h"
#include "World/Item/ItemEnchantments.h"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

class ServerActor;

struct LootContext {
    explicit LootContext(std::mt19937 &random) : mRandom(random) {}

    std::mt19937 &mRandom;
    int32_t mLootingLevel = 0;
    int32_t mDifficulty = 2;
    float mRegionalDifficulty = 0.0f;
    float mLuck = 0.0f;
    bool mKilledByPlayer = false;
    bool mKilledByPet = false;
    bool mOnFire = false;
    bool mIsBaby = false;
    // what the dead mob was riding, with its namespace (minecraft:chicken); empty when nothing
    std::string mVehicleType;
    // the dead mob, for its properties
    const ServerActor *mEntity = nullptr;
    // the biome a container's loot is rolled in, -1 when unknown
    int32_t mBiome = -1;
    int32_t mMarkVariant = 0;
    int32_t mColorIndex = 0;
    // the fatal hit's entity and the one it came through, such as an arrow or a fireball
    std::string mKillerIdentifier;
    std::string mDamagingIdentifier;
    std::string mKilledIdentifier;
};

struct LootDrop {
    std::string mIdentifier;
    int32_t mData = 0;
    int32_t mCount = 1;
    float mDurabilityFraction = 1.0f;
    std::vector<EnchantmentInstance> mEnchantments;
    Tag mExtraData = Tag::ofCompound();
};
