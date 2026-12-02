#include "World/Level/Storage/Loot/LootFunction.h"

#include "World/Item/ArrowItem.h"
#include "World/Item/DyeableItems.h"
#include "World/Level/LevelGen/Random/GameRandom.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ExplorationMaps.h"
#include "World/Item/MapItem.h"
#include "World/Item/EnchantmentHelper.h"
#include "World/Level/Storage/Loot/LegacyItemMapper.h"
#include "World/Item/PotionEffects.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace {
    const int32_t GEAR_BASE_LEVELS = 5;
    const int32_t GEAR_EXTRA_LEVELS = 18;
    const int32_t OMINOUS_BANNER_TYPE = 1;
    const int32_t OMINOUS_BANNER_DATA = 15;
    const char *EMPTY_MAP = "minecraft:empty_map";

    // the colors the game draws from, in its order: white, light gray, gray, black, brown, red, orange, yellow, lime,
    // green, cyan, light blue, blue, purple, magenta, pink
    const uint32_t DYE_COLORS[] = {0xF0F0F0, 0x9D9D97, 0x474F52, 0x1D1D21, 0x835432, 0xB02E26, 0xF9801D, 0xFED83D,
                                   0x80C71F, 0x5E7C16, 0x169C9C, 0x3AB3DA, 0x3C44AA, 0x8932B8, 0xC74EBD, 0xF38BAA};
    const int32_t DYE_COLOR_COUNT = 16;
    const float SECOND_DYE_CHANCE = 0.3f;
    const float THIRD_DYE_CHANCE = 0.2f;

    // enchantment levels are stored as shorts; a table asking for more gets this
    const double MAX_ENCHANT_LEVEL = 255.0;
    // the ominous bottle's levels, I to V
    const double MAX_OMINOUS_AMPLIFIER = 4.0;
    // the ids SuspiciousStewItem has an effect for
    const double MAX_STEW_EFFECT_ID = 12.0;

    // a loot-table value that is a finite number; anything else (a string, NaN, infinity) is not one
    bool finiteNumber(const json::Value *value, double &out) {
        if (value == nullptr || !value->isNumber() || !std::isfinite(value->mNumber))
            return false;
        out = value->mNumber;
        return true;
    }

    // a number, [min, max] or {"min", "max"} as LootRange reads it, kept as doubles so nothing is converted before
    // it is checked; false when a bound is there but isn't a finite number
    bool finiteRange(const json::Value *value, double fallback, double &low, double &high) {
        low = fallback;
        high = fallback;
        if (value == nullptr)
            return true;
        if (value->isNumber()) {
            if (!finiteNumber(value, low))
                return false;
            high = low;
            return true;
        }
        const json::Value *minimum = nullptr;
        const json::Value *maximum = nullptr;
        if (value->isArray() && !value->mArray.empty()) {
            minimum = value->mArray.front().get();
            maximum = value->mArray.back().get();
        } else if (value->isObject()) {
            minimum = value->get("min");
            maximum = value->get("max");
        } else {
            return false;
        }
        if (minimum != nullptr && !finiteNumber(minimum, low))
            return false;
        high = low;
        if (maximum != nullptr && !finiteNumber(maximum, high))
            return false;
        return true;
    }

    // a reversed range is put in order, then both ends are clamped to [floor, ceiling]
    void orderAndClamp(double &low, double &high, double floor, double ceiling) {
        if (high < low)
            std::swap(low, high);
        low = std::clamp(low, floor, ceiling);
        high = std::clamp(high, floor, ceiling);
    }

    void addDyeColor(std::mt19937 &random, float *sum) {
        const uint32_t color = DYE_COLORS[GameRandom::nextInt(random, DYE_COLOR_COUNT)];
        sum[0] += (float) ((color >> 16) & 0xFF) / 255.0f;
        sum[1] += (float) ((color >> 8) & 0xFF) / 255.0f;
        sum[2] += (float) (color & 0xFF) / 255.0f;
    }

    uint64_t randomSeed(const LootContext &context) {
        return ((uint64_t) context.mRandom() << 32) | (uint64_t) context.mRandom();
    }

    std::string withoutNamespace(const std::string &name) {
        const size_t separator = name.find(':');
        return separator == std::string::npos ? name : name.substr(separator + 1);
    }

    const std::unordered_map<std::string, std::string> &smeltingResults() {
        static const std::unordered_map<std::string, std::string> results = {
                {"minecraft:beef", "minecraft:cooked_beef"},         {"minecraft:chicken", "minecraft:cooked_chicken"},
                {"minecraft:porkchop", "minecraft:cooked_porkchop"}, {"minecraft:mutton", "minecraft:cooked_mutton"},
                {"minecraft:rabbit", "minecraft:cooked_rabbit"},     {"minecraft:cod", "minecraft:cooked_cod"},
                {"minecraft:salmon", "minecraft:cooked_salmon"},     {"minecraft:potato", "minecraft:baked_potato"}};
        return results;
    }
}

LootFunction::LootFunction(const json::Value &definition)
        : mConditions(LootCondition::createAll(definition.get("conditions"))) {}

void LootFunction::run(LootDrop &drop, const LootContext &context) const {
    if (LootCondition::testAll(mConditions, context))
        apply(drop, context);
}

std::unique_ptr<LootFunction> LootFunction::create(const json::Value &definition) {
    const json::Value *type = definition.get("function");
    if (type == nullptr)
        return nullptr;

    const std::string name = withoutNamespace(type->string());
    if (name == "set_count")
        return std::make_unique<SetCountFunction>(definition);
    if (name == "set_data" || name == "random_aux_value")
        return std::make_unique<SetDataFunction>(definition);
    if (name == "set_damage")
        return std::make_unique<SetDamageFunction>(definition);
    if (name == "looting_enchant")
        return std::make_unique<LootingEnchantFunction>(definition);
    if (name == "furnace_smelt")
        return std::make_unique<FurnaceSmeltFunction>(definition);
    if (name == "enchant_with_levels")
        return std::make_unique<EnchantWithLevelsFunction>(definition);
    if (name == "enchant_randomly")
        return std::make_unique<EnchantRandomlyFunction>(definition);
    if (name == "enchant_random_gear")
        return std::make_unique<EnchantRandomGearFunction>(definition);
    if (name == "set_banner_details")
        return std::make_unique<SetBannerDetailsFunction>(definition);
    if (name == "set_data_from_color_index")
        return std::make_unique<SetDataFromColorIndexFunction>(definition);
    if (name == "exploration_map")
        return std::make_unique<ExplorationMapFunction>(definition);
    if (name == "specific_enchants")
        return std::make_unique<SpecificEnchantsFunction>(definition);
    if (name == "enchant_book_for_trading")
        return std::make_unique<EnchantBookFromListFunction>(definition);
    if (name == "set_ominous_bottle_amplifier")
        return std::make_unique<SetOminousBottleAmplifierFunction>(definition);
    if (name == "set_armor_trim")
        return std::make_unique<SetArmorTrimFunction>(definition);
    if (name == "set_stew_effect")
        return std::make_unique<SetStewEffectFunction>(definition);
    if (name == "set_potion")
        return std::make_unique<SetPotionFunction>(definition);
    if (name == "random_dye")
        return std::make_unique<RandomDyeFunction>(definition);

    return nullptr;
}

std::vector<std::unique_ptr<LootFunction>> LootFunction::createAll(const json::Value *definitions) {
    std::vector<std::unique_ptr<LootFunction>> functions;
    if (definitions == nullptr || !definitions->isArray())
        return functions;

    for (const std::unique_ptr<json::Value> &definition: definitions->mArray) {
        std::unique_ptr<LootFunction> function = create(*definition);
        if (function != nullptr)
            functions.push_back(std::move(function));
    }

    return functions;
}

SetCountFunction::SetCountFunction(const json::Value &definition)
        : LootFunction(definition), mCount(LootRange::parse(definition.get("count"), 1.0f)) {}

void SetCountFunction::apply(LootDrop &drop, const LootContext &context) const {
    drop.mCount = mCount.rollInt(context.mRandom);
}

SetDataFunction::SetDataFunction(const json::Value &definition)
        : LootFunction(definition),
          mData(LootRange::parse(definition.get("data") != nullptr ? definition.get("data") : definition.get("values"),
                                 0.0f)) {}

void SetDataFunction::apply(LootDrop &drop, const LootContext &context) const {
    drop.mData = mData.rollInt(context.mRandom);
}

SetDamageFunction::SetDamageFunction(const json::Value &definition)
        : LootFunction(definition), mDamage(LootRange::parse(definition.get("damage"), 1.0f)) {}

void SetDamageFunction::apply(LootDrop &drop, const LootContext &context) const {
    drop.mDurabilityFraction = std::clamp(mDamage.rollFloat(context.mRandom), 0.0f, 1.0f);
}

LootingEnchantFunction::LootingEnchantFunction(const json::Value &definition)
        : LootFunction(definition), mCount(LootRange::parse(definition.get("count"), 0.0f)) {}

void LootingEnchantFunction::apply(LootDrop &drop, const LootContext &context) const {
    if (context.mLootingLevel <= 0)
        return;

    drop.mCount += (int32_t) std::lround(mCount.rollFloat(context.mRandom) * (float) context.mLootingLevel);
}

FurnaceSmeltFunction::FurnaceSmeltFunction(const json::Value &definition) : LootFunction(definition) {}

void FurnaceSmeltFunction::apply(LootDrop &drop, const LootContext &context) const {
    (void) context;

    const auto result = smeltingResults().find(drop.mIdentifier);
    if (result != smeltingResults().end())
        drop.mIdentifier = result->second;
}

EnchantWithLevelsFunction::EnchantWithLevelsFunction(const json::Value &definition)
        : LootFunction(definition), mLevels(LootRange::parse(definition.get("levels"), 1.0f)),
          mTreasure(definition.get("treasure") != nullptr && definition.get("treasure")->boolean(false)) {}

void EnchantWithLevelsFunction::apply(LootDrop &drop, const LootContext &context) const {
    const std::string identifier = LegacyItemMapper::getInstance().resolve(drop.mIdentifier, drop.mData);
    drop.mEnchantments = EnchantmentHelper::enchantWithLevels(identifier, mLevels.rollInt(context.mRandom), mTreasure,
                                                              randomSeed(context));
}

EnchantRandomlyFunction::EnchantRandomlyFunction(const json::Value &definition)
        : LootFunction(definition),
          mTreasure(definition.get("treasure") != nullptr && definition.get("treasure")->boolean(false)) {}

void EnchantRandomlyFunction::apply(LootDrop &drop, const LootContext &context) const {
    const std::string identifier = LegacyItemMapper::getInstance().resolve(drop.mIdentifier, drop.mData);
    drop.mEnchantments = EnchantmentHelper::enchantRandomly(identifier, mTreasure, randomSeed(context));
}

EnchantRandomGearFunction::EnchantRandomGearFunction(const json::Value &definition)
        : LootFunction(definition),
          mChance(definition.get("chance") == nullptr ? 1.0f : (float) definition.get("chance")->number(1.0)) {}

void EnchantRandomGearFunction::apply(LootDrop &drop, const LootContext &context) const {
    const float regional = std::clamp(context.mRegionalDifficulty, 0.0f, 1.0f);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(context.mRandom) >= mChance * regional)
        return;

    const int32_t levels = GEAR_BASE_LEVELS
                           + (int32_t) (regional
                                        * (float) std::uniform_int_distribution<int32_t>(0, GEAR_EXTRA_LEVELS - 1)(
                                                context.mRandom));
    const std::string identifier = LegacyItemMapper::getInstance().resolve(drop.mIdentifier, drop.mData);
    drop.mEnchantments = EnchantmentHelper::enchantWithLevels(identifier, levels, false, randomSeed(context));
}

SetBannerDetailsFunction::SetBannerDetailsFunction(const json::Value &definition)
        : LootFunction(definition), mType(definition.get("type") == nullptr ? 0 : definition.get("type")->integer(0)) {}

void SetBannerDetailsFunction::apply(LootDrop &drop, const LootContext &context) const {
    (void) context;

    drop.mExtraData.putInt("Type", mType);
    if (mType == OMINOUS_BANNER_TYPE)
        drop.mData = OMINOUS_BANNER_DATA;
}

SetDataFromColorIndexFunction::SetDataFromColorIndexFunction(const json::Value &definition)
        : LootFunction(definition) {}

void SetDataFromColorIndexFunction::apply(LootDrop &drop, const LootContext &context) const {
    drop.mData = context.mColorIndex;
}

EnchantBookFromListFunction::EnchantBookFromListFunction(const json::Value &definition)
        : LootFunction(definition) {
    const json::Value *enchantments = definition.get("enchantments");
    if (enchantments == nullptr || !enchantments->isArray())
        return;

    for (const std::unique_ptr<json::Value> &enchantment: enchantments->mArray) {
        const json::Value *name = enchantment->get("name");
        const EnchantmentData *data = name == nullptr ? nullptr : EnchantmentTable::findByName(name->string());
        if (data == nullptr)
            continue;
        // a bound that isn't a finite number drops the entry; the rest are put in order and kept to 1-255
        double low = 1.0;
        double high = 1.0;
        const json::Value *min = enchantment->get("min");
        const json::Value *max = enchantment->get("max");
        if (min != nullptr && !finiteNumber(min, low))
            continue;
        high = low;
        if (max != nullptr && !finiteNumber(max, high))
            continue;
        orderAndClamp(low, high, 1.0, MAX_ENCHANT_LEVEL);
        mEnchantments.push_back(Entry{data->mId, (int32_t) low, (int32_t) high});
    }
}

void EnchantBookFromListFunction::apply(LootDrop &drop, const LootContext &context) const {
    if (mEnchantments.empty())
        return;
    const Entry &chosen =
            mEnchantments[(size_t) GameRandom::nextInt(context.mRandom, (int32_t) mEnchantments.size())];
    const int32_t level = chosen.mMin + GameRandom::nextInt(context.mRandom, chosen.mMax - chosen.mMin + 1);
    // a book with enchantments drops as an enchanted book (LootItems::toItemStack)
    drop.mEnchantments.push_back(EnchantmentInstance{chosen.mId, level});
}

SetOminousBottleAmplifierFunction::SetOminousBottleAmplifierFunction(const json::Value &definition)
        : LootFunction(definition) {
    // an amplifier that isn't a finite number gives level I; the rest is put in order and kept to I-V
    double low = 0.0;
    double high = 0.0;
    if (!finiteRange(definition.get("amplifier"), 0.0, low, high)) {
        low = 0.0;
        high = 0.0;
    }
    orderAndClamp(low, high, 0.0, MAX_OMINOUS_AMPLIFIER);
    mAmplifier.mMin = (float) low;
    mAmplifier.mMax = (float) high;
}

void SetOminousBottleAmplifierFunction::apply(LootDrop &drop, const LootContext &context) const {
    drop.mData = std::max(0, std::min(4, mAmplifier.rollInt(context.mRandom)));
}

SetArmorTrimFunction::SetArmorTrimFunction(const json::Value &definition)
        : LootFunction(definition),
          mMaterial(definition.get("material") == nullptr ? std::string() : definition.get("material")->string()),
          mPattern(definition.get("pattern") == nullptr ? std::string() : definition.get("pattern")->string()) {}

void SetArmorTrimFunction::apply(LootDrop &drop, const LootContext &context) const {
    (void) context;
    if (mMaterial.empty() || mPattern.empty())
        return;
    // as the smithing table writes it
    Tag trim = Tag::ofCompound();
    trim.putString("Pattern", mPattern);
    trim.putString("Material", mMaterial);
    drop.mExtraData.put("Trim", std::move(trim));
}

SetStewEffectFunction::SetStewEffectFunction(const json::Value &definition) : LootFunction(definition) {
    const json::Value *effects = definition.get("effects");
    if (effects == nullptr || !effects->isArray())
        return;
    for (const std::unique_ptr<json::Value> &effect: effects->mArray) {
        // only a whole number the stew has an effect for; anything else is left out
        double id = 0.0;
        if (!finiteNumber(effect->get("id"), id) || id != std::floor(id) || id < 0.0 || id > MAX_STEW_EFFECT_ID)
            continue;
        mEffects.push_back((int32_t) id);
    }
}

void SetStewEffectFunction::apply(LootDrop &drop, const LootContext &context) const {
    if (mEffects.empty())
        return;
    drop.mData = mEffects[(size_t) GameRandom::nextInt(context.mRandom, (int32_t) mEffects.size())];
}

SpecificEnchantsFunction::SpecificEnchantsFunction(const json::Value &definition) : LootFunction(definition) {
    const json::Value *enchants = definition.get("enchants");
    if (enchants == nullptr || !enchants->isArray())
        return;

    for (const std::unique_ptr<json::Value> &enchant: enchants->mArray) {
        const json::Value *id = enchant->isString() ? enchant.get() : enchant->get("id");
        const EnchantmentData *data = id == nullptr ? nullptr : EnchantmentTable::findByName(id->string());
        if (data == nullptr)
            continue;

        mEnchants.push_back(
                Entry{data->mId, LootRange::parse(enchant->isString() ? nullptr : enchant->get("level"), 1.0f)});
    }
}

void SpecificEnchantsFunction::apply(LootDrop &drop, const LootContext &context) const {
    for (const Entry &entry: mEnchants)
        drop.mEnchantments.push_back(
                EnchantmentInstance{entry.mId, std::max(1, entry.mLevel.rollInt(context.mRandom))});
}

SetPotionFunction::SetPotionFunction(const json::Value &definition)
        : LootFunction(definition),
          mPotionId(definition.get("id") == nullptr ? -1 : findPotionId(definition.get("id")->string())) {}

void SetPotionFunction::apply(LootDrop &drop, const LootContext &context) const {
    (void) context;
    if (mPotionId < 0)
        return;
    // a tipped arrow keeps the potion one past its id: 0 is the plain arrow
    drop.mData = ArrowItem::matches(drop.mIdentifier) ? mPotionId + 1 : mPotionId;
}

ExplorationMapFunction::ExplorationMapFunction(const json::Value &definition)
        : LootFunction(definition),
          mDestination(definition.get("destination") == nullptr ? std::string()
                                                                : definition.get("destination")->string()) {}

void ExplorationMapFunction::apply(LootDrop &drop, const LootContext &context) const {
    (void) context;

    const ExplorationMaps::Entry *entry = ExplorationMaps::findByDestination(mDestination);
    if (entry == nullptr) {
        drop.mIdentifier = EMPTY_MAP;
        drop.mData = 0;
        return;
    }

    // the game flags loot maps with map_regenerate: the first player to carry one searches from where he is
    drop.mIdentifier = MapItem::IDENTIFIER;
    drop.mData = entry->mAux;
    drop.mExtraData.putByte(MapItem::TAG_REGENERATE, 1);
}

RandomDyeFunction::RandomDyeFunction(const json::Value &definition) : LootFunction(definition) {}

void RandomDyeFunction::apply(LootDrop &drop, const LootContext &context) const {
    if (!DyeableItems::takesColor(drop.mIdentifier))
        return;

    float sum[3] = {0.0f, 0.0f, 0.0f};
    int32_t colors = 1;
    addDyeColor(context.mRandom, sum);
    if (GameRandom::nextFloat(context.mRandom) < SECOND_DYE_CHANCE) {
        addDyeColor(context.mRandom, sum);
        ++colors;
    }
    if (GameRandom::nextFloat(context.mRandom) < THIRD_DYE_CHANCE) {
        addDyeColor(context.mRandom, sum);
        ++colors;
    }

    // the mix is the mean color, each channel truncated to a byte, fully opaque
    uint32_t argb = 0xFF000000u;
    for (int32_t channel = 0; channel < 3; ++channel) {
        const float value = std::clamp(sum[channel] / (float) colors, 0.0f, 1.0f);
        argb |= (uint32_t) (value * 255.0f) << (16 - 8 * channel);
    }
    drop.mExtraData.putInt(DyeableItems::TAG_CUSTOM_COLOR, (int32_t) argb);
}
