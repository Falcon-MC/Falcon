#include "World/Level/Storage/Loot/LootCondition.h"

#include "World/Actor/ServerActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"

#include <algorithm>
#include <random>

namespace {
    bool chance(std::mt19937 &random, float probability) {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < probability;
    }

    std::string withoutNamespace(const std::string &name) {
        const size_t separator = name.find(':');
        return separator == std::string::npos ? name : name.substr(separator + 1);
    }

    // an entity named without a namespace is a vanilla one
    std::string qualified(const std::string &name) {
        return name.empty() || name.find(':') != std::string::npos ? name : "minecraft:" + name;
    }

    class EntityKilledCondition final : public LootCondition {
    public:
        explicit EntityKilledCondition(const json::Value &definition)
                : mType(qualified(definition.get("entity_type") == nullptr
                                           ? std::string() : definition.get("entity_type")->string())) {}

        bool test(const LootContext &context) const override {
            return !mType.empty() && qualified(context.mKilledIdentifier) == mType;
        }

    private:
        std::string mType;
    };

    class HasVariantCondition final : public LootCondition {
    public:
        explicit HasVariantCondition(const json::Value &definition)
                : mValue(definition.get("value") == nullptr ? 0 : definition.get("value")->integer(0)) {}

        bool test(const LootContext &context) const override {
            const auto *mob = dynamic_cast<const MobActor *>(context.mEntity);
            return mob != nullptr && mob->getVariant() == mValue;
        }

    private:
        int32_t mValue;
    };
}

std::unique_ptr<LootCondition> LootCondition::create(const json::Value &definition) {
    const json::Value *type = definition.get("condition");
    if (type == nullptr)
        return nullptr;

    const std::string name = withoutNamespace(type->string());
    if (name == "random_chance")
        return std::make_unique<RandomChanceCondition>(definition);
    if (name == "random_chance_with_looting")
        return std::make_unique<RandomChanceWithLootingCondition>(definition);
    if (name == "random_difficulty_chance")
        return std::make_unique<RandomDifficultyChanceCondition>(definition);
    if (name == "random_regional_difficulty_chance")
        return std::make_unique<RandomRegionalDifficultyChanceCondition>(definition);
    if (name == "killed_by_player")
        return std::make_unique<KilledByPlayerCondition>(false);
    if (name == "killed_by_player_or_pets")
        return std::make_unique<KilledByPlayerCondition>(true);
    if (name == "killed_by_entity")
        return std::make_unique<KilledByEntityCondition>(definition);
    if (name == "entity_killed")
        return std::make_unique<EntityKilledCondition>(definition);
    if (name == "damaged_by_entity")
        return std::make_unique<DamagedByEntityCondition>(definition);
    if (name == "has_mark_variant")
        return std::make_unique<HasMarkVariantCondition>(definition);
    if (name == "has_variant")
        return std::make_unique<HasVariantCondition>(definition);
    if (name == "entity_properties")
        return std::make_unique<EntityOnFireCondition>(definition);
    if (name == "is_baby")
        return std::make_unique<IsBabyCondition>();
    if (name == "passenger_of_entity")
        return std::make_unique<PassengerOfEntityCondition>(definition);
    if (name == "bool_property")
        return std::make_unique<BoolPropertyCondition>(definition);
    if (name == "biome_has_tag")
        return std::make_unique<BiomeHasTagCondition>(definition);

    return nullptr;
}

std::vector<std::unique_ptr<LootCondition>> LootCondition::createAll(const json::Value *definitions) {
    std::vector<std::unique_ptr<LootCondition>> conditions;
    if (definitions == nullptr || !definitions->isArray())
        return conditions;

    for (const std::unique_ptr<json::Value> &definition: definitions->mArray) {
        std::unique_ptr<LootCondition> condition = create(*definition);
        if (condition != nullptr)
            conditions.push_back(std::move(condition));
    }

    return conditions;
}

bool LootCondition::testAll(const std::vector<std::unique_ptr<LootCondition>> &conditions, const LootContext &context) {
    return std::all_of(
            conditions.begin(), conditions.end(),
            [&context](const std::unique_ptr<LootCondition> &condition) { return condition->test(context); });
}

RandomChanceCondition::RandomChanceCondition(const json::Value &definition)
        : mChance(definition.get("chance") == nullptr ? 1.0f : (float) definition.get("chance")->number(1.0)) {}

bool RandomChanceCondition::test(const LootContext &context) const {
    return chance(context.mRandom, mChance);
}

RandomChanceWithLootingCondition::RandomChanceWithLootingCondition(const json::Value &definition)
        : mChance(definition.get("chance") == nullptr ? 1.0f : (float) definition.get("chance")->number(1.0)),
          mLootingMultiplier(definition.get("looting_multiplier") == nullptr
                                     ? 0.0f
                                     : (float) definition.get("looting_multiplier")->number(0.0)) {}

bool RandomChanceWithLootingCondition::test(const LootContext &context) const {
    return chance(context.mRandom, mChance + mLootingMultiplier * (float) context.mLootingLevel);
}

RandomDifficultyChanceCondition::RandomDifficultyChanceCondition(const json::Value &definition) {
    static const char *const NAMES[] = {"peaceful", "easy", "normal", "hard"};

    const json::Value *fallback = definition.get("default_chance");
    const float defaultChance = fallback == nullptr ? 1.0f : (float) fallback->number(1.0);

    for (int index = 0; index < 4; ++index) {
        const json::Value *value = definition.get(NAMES[index]);
        mChances[index] = value == nullptr ? defaultChance : (float) value->number(defaultChance);
    }
}

bool RandomDifficultyChanceCondition::test(const LootContext &context) const {
    const int index = std::clamp(context.mDifficulty, 0, 3);
    return chance(context.mRandom, mChances[index]);
}

RandomRegionalDifficultyChanceCondition::RandomRegionalDifficultyChanceCondition(const json::Value &definition)
        : mMaxChance(definition.get("max_chance") == nullptr ? 1.0f
                                                             : (float) definition.get("max_chance")->number(1.0)) {}

bool RandomRegionalDifficultyChanceCondition::test(const LootContext &context) const {
    return chance(context.mRandom, mMaxChance * std::clamp(context.mRegionalDifficulty, 0.0f, 1.0f));
}

KilledByPlayerCondition::KilledByPlayerCondition(bool allowPets) : mAllowPets(allowPets) {}

bool KilledByPlayerCondition::test(const LootContext &context) const {
    return context.mKilledByPlayer || (mAllowPets && context.mKilledByPet);
}

KilledByEntityCondition::KilledByEntityCondition(const json::Value &definition)
        : mEntityType(definition.get("entity_type") == nullptr ? std::string()
                                                               : definition.get("entity_type")->string()) {}

bool KilledByEntityCondition::test(const LootContext &context) const {
    return context.mKillerIdentifier == mEntityType;
}

DamagedByEntityCondition::DamagedByEntityCondition(const json::Value &definition)
        : mEntityType(definition.get("entity_type") == nullptr ? std::string()
                                                               : definition.get("entity_type")->string()) {}

bool DamagedByEntityCondition::test(const LootContext &context) const {
    return context.mDamagingIdentifier == mEntityType;
}

HasMarkVariantCondition::HasMarkVariantCondition(const json::Value &definition)
        : mValue(definition.get("value") == nullptr ? 0 : definition.get("value")->integer(0)) {}

bool HasMarkVariantCondition::test(const LootContext &context) const {
    return context.mMarkVariant == mValue;
}

bool IsBabyCondition::test(const LootContext &context) const {
    return context.mIsBaby;
}

PassengerOfEntityCondition::PassengerOfEntityCondition(const json::Value &definition) {
    const json::Value *type = definition.get("entity_type");
    if (type != nullptr)
        mEntityType = qualified(type->string());
}

bool PassengerOfEntityCondition::test(const LootContext &context) const {
    return !context.mVehicleType.empty() && (mEntityType.empty() || context.mVehicleType == mEntityType);
}

BoolPropertyCondition::BoolPropertyCondition(const json::Value &definition) {
    const json::Value *domain = definition.get("domain");
    if (domain != nullptr)
        mProperty = domain->string();
    const json::Value *value = definition.get("value");
    if (value != nullptr)
        mValue = value->boolean(true);
}

bool BoolPropertyCondition::test(const LootContext &context) const {
    // bool properties are kept as 0 / 1; a mob without the property doesn't pass
    if (context.mEntity == nullptr || mProperty.empty() || !context.mEntity->hasIntProperty(mProperty))
        return false;
    return (context.mEntity->getIntProperty(mProperty) != 0) == mValue;
}

BiomeHasTagCondition::BiomeHasTagCondition(const json::Value &definition) {
    const json::Value *tag = definition.get("tag");
    if (tag != nullptr)
        mTag = tag->string();
    const json::Value *op = definition.get("operator");
    mNegate = op != nullptr && (op->string() == "!=" || op->string() == "not");
}

bool BiomeHasTagCondition::test(const LootContext &context) const {
    const bool has = context.mBiome >= 0 && !mTag.empty() && BiomeChunkGenDataRegistry::hasTag(context.mBiome, mTag);
    return has != mNegate;
}

EntityOnFireCondition::EntityOnFireCondition(const json::Value &definition) : mOnFire(true) {
    const json::Value *properties = definition.get("properties");
    const json::Value *onFire = properties == nullptr ? nullptr : properties->get("on_fire");
    if (onFire != nullptr)
        mOnFire = onFire->boolean(true);
}

bool EntityOnFireCondition::test(const LootContext &context) const {
    return context.mOnFire == mOnFire;
}
