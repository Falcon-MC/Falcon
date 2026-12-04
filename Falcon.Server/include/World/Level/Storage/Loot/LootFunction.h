#pragma once

#include "Core/Json/Json.h"
#include "World/Level/Storage/Loot/LootCondition.h"
#include "World/Level/Storage/Loot/LootContext.h"
#include "World/Level/Storage/Loot/LootRange.h"

#include <memory>
#include <string>
#include <vector>

class LootFunction {
public:
    explicit LootFunction(const json::Value &definition);

    virtual ~LootFunction() = default;

    void run(LootDrop &drop, const LootContext &context) const;

    static std::unique_ptr<LootFunction> create(const json::Value &definition);

    static std::vector<std::unique_ptr<LootFunction>> createAll(const json::Value *definitions);

protected:
    virtual void apply(LootDrop &drop, const LootContext &context) const = 0;

private:
    std::vector<std::unique_ptr<LootCondition>> mConditions;
};

class SetCountFunction final : public LootFunction {
public:
    explicit SetCountFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    LootRange mCount;
};

class SetDataFunction final : public LootFunction {
public:
    explicit SetDataFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    LootRange mData;
};

class SetDamageFunction final : public LootFunction {
public:
    explicit SetDamageFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    LootRange mDamage;
};

class LootingEnchantFunction final : public LootFunction {
public:
    explicit LootingEnchantFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    LootRange mCount;
};

class FurnaceSmeltFunction final : public LootFunction {
public:
    explicit FurnaceSmeltFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;
};

class EnchantWithLevelsFunction final : public LootFunction {
public:
    explicit EnchantWithLevelsFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    LootRange mLevels;
    bool mTreasure;
};

class EnchantRandomlyFunction final : public LootFunction {
public:
    explicit EnchantRandomlyFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    bool mTreasure;
};

class EnchantRandomGearFunction final : public LootFunction {
public:
    explicit EnchantRandomGearFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    float mChance;
};

class SetBannerDetailsFunction final : public LootFunction {
public:
    explicit SetBannerDetailsFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    int32_t mType;
};

class SetDataFromColorIndexFunction final : public LootFunction {
public:
    explicit SetDataFromColorIndexFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;
};

// trial chamber vaults: a book with one of the listed enchantments, at a level in its range
class EnchantBookFromListFunction final : public LootFunction {
public:
    explicit EnchantBookFromListFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    struct Entry {
        int32_t mId;
        int32_t mMin;
        int32_t mMax;
    };

    std::vector<Entry> mEnchantments;
};

// the Bad Omen level an ominous bottle gives, kept in its data value
class SetOminousBottleAmplifierFunction final : public LootFunction {
public:
    explicit SetOminousBottleAmplifierFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    LootRange mAmplifier;
};

// the trim trial chamber mobs' armor comes with
class SetArmorTrimFunction final : public LootFunction {
public:
    explicit SetArmorTrimFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    std::string mMaterial;
    std::string mPattern;
};

// a suspicious stew's effect: one of the listed ids, kept in its data value
class SetStewEffectFunction final : public LootFunction {
public:
    explicit SetStewEffectFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    std::vector<int32_t> mEffects;
};

class SpecificEnchantsFunction final : public LootFunction {
public:
    explicit SpecificEnchantsFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    struct Entry {
        int32_t mId;
        LootRange mLevel;
    };

    std::vector<Entry> mEnchants;
};

class SetPotionFunction final : public LootFunction {
public:
    explicit SetPotionFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    int32_t mPotionId;
};

class ExplorationMapFunction final : public LootFunction {
public:
    explicit ExplorationMapFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;

private:
    std::string mDestination;
};

// leather armor in one dye color, sometimes a mix of two or three
class RandomDyeFunction final : public LootFunction {
public:
    explicit RandomDyeFunction(const json::Value &definition);

protected:
    void apply(LootDrop &drop, const LootContext &context) const override;
};
