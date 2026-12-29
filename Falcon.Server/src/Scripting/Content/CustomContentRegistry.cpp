#include "Scripting/Content/CustomContentRegistry.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Core/Json/PackJson.h"
#include "Core/Text/StringUtil.h"
#include "Falcon/Plugin/PluginContentRegistry.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/Item.h"
#include "World/Item/SpawnEggItem.h"
#include "World/Item/StringToItemParser.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Types/BlockDefinition.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "Scripting/BehaviorPackManager.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/Molang.h"
#include "World/Level/Block/Actor/DataDrivenBlockActor.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/BlockTags.h"
#include "World/Level/Block/NoteBlock.h"
#include "World/Level/Block/VoxelShapeRegistry.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <regex>
#include <sstream>
#include <utility>

namespace {
    std::string readFile(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
            return std::string();

        std::ostringstream buffer;
        buffer << file.rdbuf();
        return buffer.str();
    }

    // a "major.minor.patch" format_version at or past the given one; anything else is older
    bool formatAtLeast(const json::Value &root, int major, int minor, int patch) {
        const json::Value *format = root.get("format_version");
        if (format == nullptr || !format->isString())
            return false;
        int parts[3] = {0, 0, 0};
        if (std::sscanf(format->string().c_str(), "%d.%d.%d", &parts[0], &parts[1], &parts[2]) != 3)
            return false;
        const int wanted[3] = {major, minor, patch};
        for (int index = 0; index < 3; ++index) {
            if (parts[index] != wanted[index])
                return parts[index] > wanted[index];
        }
        return true;
    }

    std::string qualify(const std::string &identifier) {
        if (identifier.find(':') != std::string::npos)
            return identifier;
        return "minecraft:" + identifier;
    }

    CustomEntityPlacerFilter readEntityPlacerFilter(const json::Value *value, const std::string &identifier) {
        CustomEntityPlacerFilter filter;
        if (value == nullptr || (value->isArray() && value->mArray.empty()))
            return filter;

        filter.mAnyBlock = false;
        const auto read = [&](const json::Value &entry) {
            if (const json::Value *tags = entry.get("tags")) {
                if (entry.get("name") == nullptr && entry.get("states") == nullptr
                    && tags->isString() && !tags->mString.empty())
                    filter.mTagExpressions.push_back(tags->mString);
                return;
            }
            BlockPlacementFilter::Match match;
            if (BlockPlacementFilter::parseMatch(entry, identifier, match))
                filter.mBlocks.push_back(std::move(match));
        };
        if (value->isArray()) {
            for (const auto &entry: value->mArray)
                read(*entry);
        } else {
            read(*value);
        }
        return filter;
    }

    std::string prettify(const std::string &identifier) {
        const size_t colon = identifier.find(':');
        std::string base = colon == std::string::npos ? identifier : identifier.substr(colon + 1);

        std::string result;
        bool capitalize = true;
        for (char character: base) {
            if (character == '_') {
                result.push_back(' ');
                capitalize = true;
                continue;
            }
            if (capitalize) {
                result.push_back((char) std::toupper((unsigned char) character));
                capitalize = false;
            } else {
                result.push_back(character);
            }
        }
        return result;
    }

    void readVec3(const json::Value *array, float *out) {
        if (array == nullptr || !array->isArray())
            return;
        for (size_t i = 0; i < 3 && i < array->mArray.size(); ++i)
            out[i] = (float) array->mArray[i]->number(out[i]);
    }

    // a color the game reads as [r, g, b] in 0-255 or a hex string: it skips the first character and parses the
    // rest as hex, alpha dropped
    bool readColor255(const json::Value *value, uint32_t &rgb) {
        if (value == nullptr)
            return false;

        if (value->isString()) {
            const std::string &text = value->mString;
            if (text.empty()) {
                rgb = 0;
                return true;
            }
            const unsigned long parsed = std::strtoul(text.c_str() + 1, nullptr, 16);
            rgb = (uint32_t) std::min<unsigned long>(parsed, 0xFFFFFFFFul) & 0xFFFFFFu;
            return true;
        }

        if (!value->isArray() || value->mArray.size() != 3)
            return false;
        uint32_t channels = 0;
        for (const std::unique_ptr<json::Value> &channel: value->mArray) {
            if (!channel->isNumber())
                return false;
            channels = (channels << 8) | (uint32_t) std::clamp(channel->integer(0), 0, 255);
        }
        rgb = channels;
        return true;
    }

    ArmorSlot armorSlotOf(const std::string &slotName) {
        if (slotName == "slot.armor.head")
            return ArmorSlot::Head;
        if (slotName == "slot.armor.chest")
            return ArmorSlot::Chest;
        if (slotName == "slot.armor.legs")
            return ArmorSlot::Legs;
        if (slotName == "slot.armor.feet")
            return ArmorSlot::Feet;
        return ArmorSlot::None;
    }

    // shapeName: the block may name a voxel shape in place of a box
    void parseBox(const json::Value *value, CustomBlockBox &box, bool shapeName) {
        if (value == nullptr)
            return;

        if (value->mType == json::Value::Type::Boolean) {
            box.mEnabled = value->boolean(true);
            box.mVoxelShape.clear();
            return;
        }

        if (value->isString()) {
            const std::string identifier = value->string();
            // the game refuses a shape name without the experiment from format 1.26.70
            if (!shapeName) {
                LOG_ERROR(LogAreaID::Script,
                          "Voxel shape \"%s\" in minecraft:collision_box needs format 1.26.70 or later and the Voxel "
                          "Shapes experiment, the box is kept",
                          identifier.c_str());
                return;
            }
            const std::vector<AxisAlignedBB> *boxes = VoxelShapeRegistry::findBoxes(identifier);
            if (boxes == nullptr) {
                LOG_ERROR(LogAreaID::Script, "Unknown voxel shape \"%s\" in minecraft:collision_box",
                          identifier.c_str());
                return;
            }
            box.mVoxelShape = identifier;
            box.mEnabled = !boxes->empty();
            return;
        }

        if (!value->isObject())
            return;

        box.mEnabled = true;
        box.mVoxelShape.clear();
        readVec3(value->get("origin"), box.mOrigin);
        readVec3(value->get("size"), box.mSize);
    }

    // keep the compact ItemTag descriptor for a single tag
    bool readItemSpeedItem(const json::Value *item, CustomBlockItemSpeed &speed) {
        if (item == nullptr)
            return false;
        if (item->mType == json::Value::Type::String) {
            speed.mItemName = item->mString;
            return !speed.mItemName.empty();
        }
        if (!item->isObject())
            return false;
        if (const json::Value *name = item->get("name"); name != nullptr && name->mType == json::Value::Type::String) {
            speed.mItemName = name->mString;
            return !speed.mItemName.empty();
        }
        const json::Value *tags = item->get("tags");
        if (tags == nullptr || !tags->isString() || tags->mString.empty())
            return false;
        static const std::regex SINGLE_TAG(R"(^\s*(?:q|query)\.any_tag\(\s*'([^']+)'\s*\)\s*$)");
        std::smatch match;
        if (std::regex_match(tags->mString, match, SINGLE_TAG))
            speed.mItemTag = match[1].str();
        else
            speed.mTagExpression = tags->mString;
        return true;
    }

    CustomBlockTransformation readTransformation(const json::Value &value) {
        CustomBlockTransformation transformation;
        transformation.mDeclared = true;
        readVec3(value.get("translation"), transformation.mTranslation);
        readVec3(value.get("scale"), transformation.mScale);
        readVec3(value.get("scale_pivot"), transformation.mScalePivot);
        readVec3(value.get("rotation_pivot"), transformation.mRotationPivot);

        // the nearest quarter turn, like the game
        float degrees[3] = {0.0f, 0.0f, 0.0f};
        readVec3(value.get("rotation"), degrees);
        for (int axis = 0; axis < 3; ++axis)
            transformation.mRotation[axis] = (int32_t) (std::lround(degrees[axis] / 90.0f) & 3);
        return transformation;
    }

    void applyBlockTraits(const json::Value &components, const std::string &identifier, bool voxelShapes,
                          CustomBlockTraits &traits) {
        const json::Value *destructible = components.get("minecraft:destructible_by_mining");
        if (destructible != nullptr && destructible->isObject()) {
            // seconds_to_destroy is the name before format 1.26.70
            const json::Value *time = destructible->get("base_time_to_destroy");
            if (time == nullptr)
                time = destructible->get("seconds_to_destroy");
            if (time != nullptr) {
                traits.mDestroyTime = (float) time->number(0.5);
                traits.mHasDestroyTime = true;
            }
            const json::Value *speeds = destructible->get("item_specific_speeds");
            if (speeds != nullptr && speeds->mType == json::Value::Type::Array) {
                traits.mItemSpeeds.clear();
                for (const auto &entry: speeds->mArray) {
                    CustomBlockItemSpeed speed;
                    if (entry == nullptr || !entry->isObject() || !readItemSpeedItem(entry->get("item"), speed)) {
                        LOG_ERROR(LogAreaID::Script,
                                  "Skipping item_specific_speeds entry of %s without an item name or tags",
                                  identifier.c_str());
                        continue;
                    }
                    if (const json::Value *destroySpeed = entry->get("destroy_speed"); destroySpeed != nullptr)
                        speed.mDestroySpeed = (float) destroySpeed->number(0.0);
                    traits.mItemSpeeds.push_back(std::move(speed));
                }
            }
        }

        parseBox(components.get("minecraft:collision_box"), traits.mCollision, voxelShapes);

        const json::Value *transformation = components.get("minecraft:transformation");
        if (transformation != nullptr && transformation->isObject())
            traits.mTransformation = readTransformation(*transformation);

        const json::Value *emission = components.get("minecraft:light_emission");
        if (emission != nullptr)
            traits.mLightEmission = std::clamp(emission->integer(0), 0, 15);

        const json::Value *dampening = components.get("minecraft:light_dampening");
        if (dampening != nullptr)
            traits.mLightDampening = std::clamp(dampening->integer(15), 0, 15);
    }

    bool changesTraits(const json::Value &components) {
        return components.get("minecraft:destructible_by_mining") != nullptr
               || components.get("minecraft:collision_box") != nullptr
               || components.get("minecraft:transformation") != nullptr
               || components.get("minecraft:light_emission") != nullptr
               || components.get("minecraft:light_dampening") != nullptr;
    }

    // worked out once: collisions and light ask for them all the time
    void resolveStateTraits(CustomBlockDefinition &block) {
        std::vector<std::pair<std::string, std::unique_ptr<json::Value>>> changes;
        for (const CustomBlockPermutation &permutation: block.mPermutations) {
            std::unique_ptr<json::Value> components = json::parse(permutation.mComponents);
            if (components != nullptr && components->isObject() && changesTraits(*components))
                changes.emplace_back(permutation.mCondition, std::move(components));
        }

        block.mStateTraits.clear();
        if (changes.empty())
            return;
        for (const Tag &states: CustomContentRegistry::permutationsOf(block)) {
            CustomBlockTraits traits = block;
            for (const auto &[condition, components]: changes) {
                if (Molang::evaluateForBlock(condition, states).isTrue())
                    applyBlockTraits(*components, block.mIdentifier, block.mVoxelShapeCollision, traits);
            }
            block.mStateTraits.emplace(BlockStateHasher::hash(block.mIdentifier, states), std::move(traits));
        }
    }

    // each member is a material, or the name of the one a face borrows
    void readMaterialInstances(const json::Value &instances, CustomBlockDefinition &definition) {
        definition.mMaterials.clear();
        definition.mMaterialMappings.clear();
        for (const std::string &name: instances.mKeys) {
            const json::Value *instance = instances.get(name);
            if (instance == nullptr)
                continue;
            if (instance->isString()) {
                definition.mMaterialMappings.emplace_back(name, instance->mString);
                continue;
            }
            if (!instance->isObject())
                continue;

            CustomBlockMaterial material;
            material.mName = name;
            material.mTexture = definition.mTexture;
            if (const json::Value *texture = instance->get("texture"); texture != nullptr)
                material.mTexture = texture->string(material.mTexture);
            if (const json::Value *method = instance->get("render_method"); method != nullptr)
                material.mRenderMethod = method->string(material.mRenderMethod);
            if (const json::Value *tint = instance->get("tint_method"); tint != nullptr)
                material.mTintMethod = tint->string(material.mTintMethod);
            // a boolean, or the exponent itself
            if (const json::Value *occlusion = instance->get("ambient_occlusion"); occlusion != nullptr)
                material.mAmbientOcclusion =
                        occlusion->isNumber() ? (float) occlusion->mNumber : (occlusion->boolean(true) ? 1.0f : 0.0f);
            if (const json::Value *dimming = instance->get("face_dimming"); dimming != nullptr)
                material.mFaceDimming = dimming->boolean(true);
            if (const json::Value *isotropic = instance->get("isotropic"); isotropic != nullptr)
                material.mIsotropic = isotropic->boolean(false);
            definition.mMaterials.push_back(std::move(material));
        }
    }

    // the components the client draws and collides with; the block's own, then each permutation's over them
    void applyBlockComponents(const json::Value &components, CustomBlockDefinition &definition) {
        const json::Value *explosion = components.get("minecraft:destructible_by_explosion");
        if (explosion != nullptr && explosion->isObject() && explosion->get("explosion_resistance") != nullptr) {
            definition.mExplosionResistance = (float) explosion->get("explosion_resistance")->number(1.0);
            definition.mHasExplosionResistance = true;
        }

        applyBlockTraits(components, definition.mIdentifier, definition.mVoxelShapeCollision, definition);

        const json::Value *friction = components.get("minecraft:friction");
        if (friction != nullptr && friction->isObject())
            friction = friction->get("value");
        if (friction != nullptr && friction->isNumber()) {
            definition.mFriction = (float) friction->mNumber;
            definition.mHasFriction = true;
        }

        const json::Value *material = components.get("minecraft:material_instances");
        if (material != nullptr && material->isObject())
            readMaterialInstances(*material, definition);

        parseBox(components.get("minecraft:selection_box"), definition.mSelection, false);

        const json::Value *geometry = components.get("minecraft:geometry");
        if (geometry != nullptr && geometry->isString())
            definition.mGeometry = geometry->string(definition.mGeometry);
        else if (geometry != nullptr && geometry->isObject() && geometry->get("identifier") != nullptr)
            definition.mGeometry = geometry->get("identifier")->string(definition.mGeometry);

        const json::Value *displayName = components.get("minecraft:display_name");
        if (displayName != nullptr && displayName->isString())
            definition.mDisplayName = displayName->string(definition.mDisplayName);
    }

    // a list of booleans, integers or strings, or {"values": {"min", "max"}} for an integer range; a state the game
    // refuses is left out
    void readStateValues(const std::string &block, const std::string &name, const json::Value &value,
                         std::vector<CustomBlockStateValues> &out) {
        const auto refuse = [&](const char *reason) {
            LOG_WARN(LogAreaID::Script, "Skipping block state %s of %s: %s", name.c_str(), block.c_str(), reason);
        };
        CustomBlockStateValues state;
        state.mName = name;
        if (value.isArray()) {
            if (value.mArray.size() <= 1)
                return refuse("Block State enum array must have more than 1 value");
            if (value.mArray.size() > 16)
                return refuse("Block State enum array must have 16 or less elements");
            const json::Value::Type type = value.mArray.front()->mType;
            for (const std::unique_ptr<json::Value> &entry: value.mArray) {
                if (entry->mType != type)
                    return refuse("Block State enum array values are not all of one type");
                if (entry->mType == json::Value::Type::Boolean)
                    state.mValues.push_back(Tag::ofByte(entry->mBoolean ? 1 : 0));
                else if (entry->isNumber())
                    state.mValues.push_back(Tag::ofInt(entry->integer(0)));
                else if (entry->isString())
                    state.mValues.push_back(Tag::ofString(entry->string()));
                else
                    return refuse("Block State invalid values");
            }
            for (size_t i = 0; i < state.mValues.size(); ++i) {
                for (size_t j = i + 1; j < state.mValues.size(); ++j) {
                    if (state.mValues[i] == state.mValues[j])
                        return refuse(type == json::Value::Type::Boolean
                                              ? "Block State enum array of bools cannot both be the same value"
                                              : "Duplicate values not allowed in property enum");
                }
            }
        } else if (value.isObject() && value.get("values") != nullptr && value.get("values")->isObject()) {
            const json::Value &range = *value.get("values");
            const int64_t min = range.get("min") != nullptr ? range.get("min")->integer(0) : 0;
            const int64_t max = range.get("max") != nullptr ? range.get("max")->integer(0) : 0;
            if (max <= min)
                return refuse("Block State enum range values error. Max must be greater than min");
            if (max - min > 15)
                return refuse("Block State enum range cannot be greater than 16");
            for (int64_t entry = min; entry <= max; ++entry)
                state.mValues.push_back(Tag::ofInt((int32_t) entry));
        }
        if (!state.mValues.empty())
            out.push_back(std::move(state));
    }

    int32_t bitsFor(size_t values) {
        int32_t bits = 0;
        while (((size_t) 1 << bits) < values)
            ++bits;
        return bits;
    }

    // a block's states share 16 bits: a state past them is not applied
    void fitStateBits(const std::string &block, std::vector<CustomBlockStateValues> &states) {
        int32_t total = 0;
        for (const CustomBlockStateValues &state: states)
            total += bitsFor(state.mValues.size());
        if (total <= 16)
            return;
        LOG_WARN(LogAreaID::Script,
                 "Block %s has %u states that use %u bits. The maximum supported number of bits is 16 (2^16 "
                 "permutations). Some specified states may not be applied to this block.",
                 block.c_str(), (unsigned) states.size(), (unsigned) total);
        int32_t used = 0;
        std::vector<CustomBlockStateValues> kept;
        for (CustomBlockStateValues &state: states) {
            const int32_t bits = bitsFor(state.mValues.size());
            if (used + bits > 16)
                continue;
            used += bits;
            kept.push_back(std::move(state));
        }
        states = std::move(kept);
    }

    // 1.x lists names under minecraft:custom_components; 2.x declares each one as a key holding its params
    std::vector<CustomComponentUse> readCustomComponents(const json::Value &components) {
        std::vector<CustomComponentUse> uses;
        const json::Value *legacy = components.get("minecraft:custom_components");
        if (legacy != nullptr && legacy->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: legacy->mArray) {
                if (entry->isString())
                    uses.push_back({entry->string(), std::string()});
            }
        }
        for (const std::string &key: components.mKeys) {
            if (key.find(':') == std::string::npos || key.compare(0, 10, "minecraft:") == 0)
                continue;
            uses.push_back({key, json::stringify(*components.get(key))});
        }
        return uses;
    }

}

CustomContentRegistry &CustomContentRegistry::getInstance() {
    static CustomContentRegistry instance;
    return instance;
}

void CustomContentRegistry::reset() {
    for (const std::string &egg: mSpawnEggs)
        PluginContentRegistry::getInstance().removePackItemType(egg);
    *this = CustomContentRegistry();
}

bool CustomContentRegistry::isCustomBlock(const std::string &identifier) const {
    for (const CustomBlockDefinition &block: mBlocks) {
        if (block.mIdentifier == identifier)
            return true;
    }
    return false;
}

const CustomBlockDefinition *CustomContentRegistry::findBlock(const std::string &identifier) const {
    for (const CustomBlockDefinition &block: mBlocks) {
        if (block.mIdentifier == identifier)
            return &block;
    }
    return nullptr;
}

std::vector<Tag> CustomContentRegistry::permutationsOf(const CustomBlockDefinition &block) {
    std::vector<Tag> permutations(1, Tag::ofCompound());
    for (const CustomBlockStateValues &state: block.mStates) {
        std::vector<Tag> expanded;
        for (const Tag &base: permutations) {
            for (const Tag &value: state.mValues) {
                Tag next = base;
                next.put(state.mName, value);
                expanded.push_back(std::move(next));
            }
        }
        permutations = std::move(expanded);
    }
    return permutations;
}

Tag CustomContentRegistry::defaultStatesOf(const CustomBlockDefinition &block) {
    Tag states = Tag::ofCompound();
    for (const CustomBlockStateValues &state: block.mStates) {
        if (!state.mValues.empty())
            states.put(state.mName, state.mValues.front());
    }
    return states;
}

std::vector<CustomComponentUse> CustomContentRegistry::componentsFor(const CustomBlockDefinition &block,
                                                                     const Tag &states) {
    std::vector<CustomComponentUse> uses = block.mCustomComponents;
    for (const CustomBlockPermutation &permutation: block.mPermutations) {
        if (permutation.mCustomComponents.empty() || !Molang::evaluateForBlock(permutation.mCondition, states).isTrue())
            continue;
        for (const CustomComponentUse &use: permutation.mCustomComponents) {
            const auto same = std::find_if(uses.begin(), uses.end(),
                                           [&](const CustomComponentUse &other) { return other.mName == use.mName; });
            if (same != uses.end())
                *same = use;
            else
                uses.push_back(use);
        }
    }
    return uses;
}

const ActorPropertyDescription *CustomActorDefinition::findProperty(const std::string &name) const {
    return ActorPropertySchema::find(mProperties, name);
}

int32_t CustomContentRegistry::getItemMaxStackSize(const std::string &identifier) const {
    for (const CustomItemDefinition &item: mItems) {
        if (item.mIdentifier == identifier)
            return item.mMaxStackSize;
    }
    for (const CustomBlockDefinition &block: mBlocks) {
        if (block.mIdentifier == identifier)
            return 64;
    }
    return 0;
}

const CustomItemDefinition *CustomContentRegistry::findItem(const std::string &identifier) const {
    for (const CustomItemDefinition &item: mItems) {
        if (item.mIdentifier == identifier)
            return &item;
    }
    return nullptr;
}

bool CustomEntityPlacerFilter::matches(const BlockState &block) const {
    if (mAnyBlock)
        return true;
    for (const BlockPlacementFilter::Match &match: mBlocks) {
        if (BlockPlacementFilter::matches(match, block))
            return true;
    }
    const auto hasTag = [&](const std::string &tag) { return BlockTags::has(block, tag); };
    for (const std::string &expression: mTagExpressions) {
        if (Molang::matchesTags(expression, hasTag))
            return true;
    }
    return false;
}

float CustomBlockTraits::hardnessFor(const std::string &heldItem) const {
    if (!heldItem.empty()) {
        const auto hasTag = [&](const std::string &tag) {
            const auto &tags = CraftingRecipeTable::getItemTags(heldItem);
            return std::find(tags.begin(), tags.end(), tag) != tags.end();
        };
        for (const CustomBlockItemSpeed &speed: mItemSpeeds) {
            if ((!speed.mItemName.empty() && qualify(speed.mItemName) == heldItem)
                || (!speed.mItemTag.empty() && hasTag(speed.mItemTag))
                || (!speed.mTagExpression.empty() && Molang::matchesTags(speed.mTagExpression, hasTag)))
                return speed.mDestroySpeed;
        }
    }
    return mHasDestroyTime ? mDestroyTime : 0.0f;
}

int32_t CustomContentRegistry::getDiggerSpeed(const std::string &itemId, const BlockState &block,
                                              bool &useEfficiency) const {
    useEfficiency = false;
    const CustomItemDefinition *item = findItem(itemId);
    if (item == nullptr || !item->mHasDigger)
        return 0;

    const auto hasTag = [&](const std::string &tag) { return BlockTags::has(block, tag); };
    for (const CustomDiggerSpeed &speed: item->mDiggerSpeeds) {
        if (!speed.mBlock.empty() && speed.mBlock != block.mName)
            continue;
        if (!speed.mTags.empty() && !Molang::matchesTags(speed.mTags, hasTag))
            continue;
        const auto &keys = speed.mStates.getKeys();
        if (!std::all_of(keys.begin(), keys.end(), [&](const std::string &key) {
                const Tag *actual = block.mStates.get(key);
                return actual != nullptr && *actual == *speed.mStates.get(key);
            }))
            continue;
        useEfficiency = item->mDiggerUseEfficiency;
        return speed.mSpeed;
    }
    return 0;
}

const CustomActorDefinition *CustomContentRegistry::getActorDefinition(const std::string &identifier) const {
    for (const CustomActorDefinition &actor: mActors) {
        if (actor.mIdentifier == identifier)
            return &actor;
    }
    return nullptr;
}

bool CustomContentRegistry::hasIdentifier(const std::string &identifier) const {
    for (const CustomItemDefinition &item: mItems) {
        if (item.mIdentifier == identifier)
            return true;
    }
    return isSpawnEgg(identifier) || isCustomBlock(identifier) || getActorDefinition(identifier) != nullptr;
}

const CustomItemDefinition *CustomContentRegistry::registerItem(const CustomItemDefinition &item,
                                                                ItemDefinitionRegistry &items) {
    if (mItemsFrozen || hasIdentifier(item.mIdentifier) || items.getDefinition(item.mIdentifier) != nullptr)
        return nullptr;

    _registerItem(item, items);
    return &mItems.back();
}

const CustomBlockDefinition *CustomContentRegistry::registerBlock(const CustomBlockDefinition &block,
                                                                  ItemDefinitionRegistry &items,
                                                                  BlockDefinitionRegistry &blocks) {
    if (mFrozen || hasIdentifier(block.mIdentifier) || items.getDefinition(block.mIdentifier) != nullptr
        || blocks.getDefinition(block.mIdentifier) != nullptr)
        return nullptr;

    _registerBlock(block, items, blocks);
    return &mBlocks.back();
}

const CustomActorDefinition *CustomContentRegistry::registerActor(const CustomActorDefinition &actor) {
    if (mFrozen || hasIdentifier(actor.mIdentifier))
        return nullptr;

    mActors.push_back(actor);
    return &mActors.back();
}

void CustomContentRegistry::load(const BehaviorPackManager &packs, ItemDefinitionRegistry &items,
                                 BlockDefinitionRegistry &blocks) {
    for (const BehaviorPack &pack: packs.getPacks()) {
        _loadPackItems(pack.mPath, items);
        _loadPackBlocks(pack.mPath, items, blocks);
        _loadPackActors(pack.mPath);
        _loadPackRecipes(pack.mPath);
    }
    for (const CustomActorDefinition &actor: mActors)
        _registerSpawnEgg(actor, items);
}

namespace {
    // neighbor_directions: an array of down, up, north, south, west, east (0 to 5) or all
    bool readNeighborDirections(const json::Value &component, uint8_t &directions) {
        static const char *const NAMES[] = {"down", "up", "north", "south", "west", "east"};
        directions = 0;
        if (!component.isObject())
            return false;
        const json::Value *list = component.get("neighbor_directions");
        if (list == nullptr)
            return true;
        if (!list->isArray())
            return false;
        for (const std::unique_ptr<json::Value> &value: list->mArray) {
            if (!value->isString())
                return false;
            const std::string name = value->string();
            if (name == "all") {
                directions = 0x3F;
                continue;
            }
            int face = 0;
            while (face < 6 && name != NAMES[face])
                ++face;
            if (face == 6)
                return false;
            directions |= (uint8_t) (1 << face);
        }
        return true;
    }

    CustomRecipeIngredient parseIngredient(const json::Value *value) {
        CustomRecipeIngredient ingredient;
        if (value == nullptr) {
            ingredient.mEmpty = true;
            return ingredient;
        }

        if (value->isString()) {
            ingredient.mItemId = value->string();
        } else if (value->isObject()) {
            const json::Value *item = value->get("item");
            if (item != nullptr)
                ingredient.mItemId = item->string();
            const json::Value *count = value->get("count");
            if (count != nullptr)
                ingredient.mCount = count->integer(1);
        }

        ingredient.mEmpty = ingredient.mItemId.empty();
        return ingredient;
    }

    bool parseResult(const json::Value *result, std::string &item, int32_t &count) {
        if (result == nullptr)
            return false;

        const json::Value *object = result;
        if (result->isArray() && !result->mArray.empty())
            object = result->mArray[0].get();

        const json::Value *itemValue = object->get("item");
        if (itemValue == nullptr)
            return false;

        item = itemValue->string();
        const json::Value *countValue = object->get("count");
        count = countValue != nullptr ? countValue->integer(1) : 1;
        return !item.empty();
    }
}

void CustomContentRegistry::_loadPackRecipes(const std::string &packPath) {
    std::error_code error;
    const std::filesystem::path directory = std::filesystem::path(packPath) / "recipes";
    if (!std::filesystem::exists(directory, error))
        return;

    for (const std::filesystem::directory_entry &entry:
         std::filesystem::recursive_directory_iterator(directory, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".json")
            continue;

        const std::string contents = readFile(entry.path());
        std::unique_ptr<json::Value> root = json::parsePackFile(contents);
        if (root == nullptr || !root->isObject())
            continue;

        const json::Value *shaped = root->get("minecraft:recipe_shaped");
        const json::Value *shapeless = root->get("minecraft:recipe_shapeless");

        CustomRecipe recipe;

        if (shaped != nullptr && shaped->isObject()) {
            recipe.mShaped = true;

            const json::Value *pattern = shaped->get("pattern");
            const json::Value *key = shaped->get("key");
            if (pattern == nullptr || !pattern->isArray() || key == nullptr)
                continue;

            std::vector<std::string> rows;
            size_t width = 0;
            for (const std::unique_ptr<json::Value> &row: pattern->mArray) {
                const std::string text = row->string();
                rows.push_back(text);
                width = std::max(width, text.size());
            }

            recipe.mWidth = (int32_t) width;
            recipe.mHeight = (int32_t) rows.size();

            for (const std::string &row: rows) {
                for (size_t x = 0; x < width; ++x) {
                    const char symbol = x < row.size() ? row[x] : ' ';
                    if (symbol == ' ') {
                        CustomRecipeIngredient empty;
                        empty.mEmpty = true;
                        recipe.mInputs.push_back(empty);
                        continue;
                    }

                    const std::string keyName(1, symbol);
                    recipe.mInputs.push_back(parseIngredient(key->get(keyName)));
                }
            }

            if (!parseResult(shaped->get("result"), recipe.mResultItem, recipe.mResultCount))
                continue;

            const json::Value *description = shaped->get("description");
            if (description != nullptr && description->get("identifier") != nullptr)
                recipe.mIdentifier = description->get("identifier")->string();
        } else if (shapeless != nullptr && shapeless->isObject()) {
            recipe.mShaped = false;

            const json::Value *ingredients = shapeless->get("ingredients");
            if (ingredients != nullptr && ingredients->isArray()) {
                for (const std::unique_ptr<json::Value> &ingredient: ingredients->mArray)
                    recipe.mInputs.push_back(parseIngredient(ingredient.get()));
            }

            if (!parseResult(shapeless->get("result"), recipe.mResultItem, recipe.mResultCount))
                continue;

            const json::Value *description = shapeless->get("description");
            if (description != nullptr && description->get("identifier") != nullptr)
                recipe.mIdentifier = description->get("identifier")->string();
        } else {
            continue;
        }

        recipe.mResultItem = qualify(recipe.mResultItem);
        mRecipes.push_back(recipe);
    }
}

void CustomContentRegistry::_loadPackActors(const std::string &packPath) {
    std::error_code error;
    const std::filesystem::path directory = std::filesystem::path(packPath) / "entities";
    if (!std::filesystem::exists(directory, error))
        return;

    for (const std::filesystem::directory_entry &entry:
         std::filesystem::recursive_directory_iterator(directory, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".json")
            continue;

        const std::string contents = readFile(entry.path());
        std::unique_ptr<json::Value> root = json::parsePackFile(contents);
        if (root == nullptr || !root->isObject())
            continue;

        const json::Value *actor = root->get("minecraft:entity");
        if (actor == nullptr || !actor->isObject())
            continue;

        const json::Value *description = actor->get("description");
        if (description == nullptr)
            continue;

        const json::Value *identifierValue = description->get("identifier");
        if (identifierValue == nullptr || !identifierValue->isString())
            continue;

        CustomActorDefinition definition;
        definition.mIdentifier = identifierValue->string();

        const json::Value *runtimeIdentifier = description->get("runtime_identifier");
        if (runtimeIdentifier != nullptr && runtimeIdentifier->isString())
            definition.mRuntimeIdentifier = runtimeIdentifier->string();

        const json::Value *summonable = description->get("is_summonable");
        if (summonable != nullptr)
            definition.mIsSummonable = summonable->boolean(true);

        const json::Value *spawnable = description->get("is_spawnable");
        if (spawnable != nullptr)
            definition.mIsSpawnable = spawnable->boolean(false);

        const json::Value *experimental = description->get("is_experimental");
        if (experimental != nullptr)
            definition.mIsExperimental = experimental->boolean(false);

        const json::Value *components = actor->get("components");
        if (components != nullptr && components->isObject()) {
            const json::Value *typeFamily = components->get("minecraft:type_family");
            if (typeFamily != nullptr) {
                const json::Value *families = typeFamily->get("family");
                if (families != nullptr && families->isArray()) {
                    for (const std::unique_ptr<json::Value> &family: families->mArray) {
                        if (family->isString())
                            definition.mTypeFamilies.push_back(family->string());
                    }
                }
            }

            const json::Value *projectile = components->get("minecraft:projectile");
            if (projectile != nullptr) {
                definition.mIsProjectile = true;
                definition.mHasProjectileComponent = true;
                const EntityDefinitions::FormatVersion format =
                        EntityDefinitions::parseFormatVersion(root->get("format_version"));
                definition.mProjectileComponent =
                        ProjectileComponent::read(*projectile, format >= ProjectileComponent::IMPACT_DAMAGE_FORMAT);
            }

            const json::Value *collision = components->get("minecraft:collision_box");
            if (collision != nullptr && collision->isObject()) {
                if (collision->get("width") != nullptr)
                    definition.mCollisionWidth = (float) collision->get("width")->number(0.6);
                if (collision->get("height") != nullptr)
                    definition.mCollisionHeight = (float) collision->get("height")->number(1.8);
            }
        }

        const json::Value *properties = description->get("properties");
        if (properties != nullptr)
            definition.mProperties = ActorPropertySchema::parse(*properties);

        bool duplicate = false;
        for (const CustomActorDefinition &existing: mActors) {
            if (existing.mIdentifier == definition.mIdentifier) {
                duplicate = true;
                break;
            }
        }
        if (duplicate)
            continue;

        LOG_TRACE(LogAreaID::Script, "Custom actor %s registered (%zu properties)", definition.mIdentifier.c_str(),
                  definition.mProperties.size());
        mActors.push_back(definition);
    }
}

void CustomContentRegistry::_loadPackItems(const std::string &packPath, ItemDefinitionRegistry &items) {
    std::error_code error;
    const std::filesystem::path directory = std::filesystem::path(packPath) / "items";
    if (!std::filesystem::exists(directory, error))
        return;

    for (const std::filesystem::directory_entry &entry:
         std::filesystem::recursive_directory_iterator(directory, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".json")
            continue;

        const std::string contents = readFile(entry.path());
        std::unique_ptr<json::Value> root = json::parsePackFile(contents);
        if (root == nullptr || !root->isObject())
            continue;

        const json::Value *item = root->get("minecraft:item");
        if (item == nullptr || !item->isObject())
            continue;

        const json::Value *description = item->get("description");
        if (description == nullptr)
            continue;

        const json::Value *identifierValue = description->get("identifier");
        if (identifierValue == nullptr || !identifierValue->isString())
            continue;

        CustomItemDefinition definition;
        definition.mIdentifier = qualify(identifierValue->string());
        definition.mDisplayName = prettify(definition.mIdentifier);

        const json::Value *menuCategory = description->get("menu_category");
        if (menuCategory != nullptr && menuCategory->isObject()) {
            if (menuCategory->get("category") != nullptr)
                definition.mCreativeCategory = menuCategory->get("category")->string(definition.mCreativeCategory);
            if (menuCategory->get("group") != nullptr)
                definition.mCreativeGroup = menuCategory->get("group")->string();
        }

        // an unset minimum_critical_power is -1 from format 1.26.70, no critical hit at all
        if (formatAtLeast(*root, 1, 26, 70))
            definition.mMinimumCriticalPower = -1.0f;
        readItemComponents(definition, item->get("components"));
        definition.mPlacerCanSetSpawner = definition.mHasEntityPlacer && formatAtLeast(*root, 1, 19, 80);

        if (definition.mIcon.empty())
            definition.mIcon = definition.mIdentifier.substr(definition.mIdentifier.find(':') + 1);

        _registerItem(definition, items);
    }
}

void CustomContentRegistry::readBlockComponents(CustomBlockDefinition &definition, const json::Value *components) {
    if (components != nullptr && components->isObject())
        applyBlockComponents(*components, definition);
}

void CustomContentRegistry::readItemComponents(CustomItemDefinition &definition, const json::Value *components) {
    if (components == nullptr || !components->isObject())
        return;

    const auto integer = [](const json::Value *value, int32_t fallback = 0) {
        const double number = value == nullptr ? fallback : value->number(fallback);
        return number >= INT32_MIN && number <= INT32_MAX ? (int32_t) number : fallback;
    };
    const auto real = [](const json::Value *value, float fallback = 0.0f) {
        const double number = value == nullptr ? fallback : value->number(fallback);
        constexpr double limit = std::numeric_limits<float>::max();
        return number >= -limit && number <= limit ? (float) number : fallback;
    };
    const auto duration = [&real](const json::Value *value) {
        const float seconds = real(value);
        const float limit = std::nextafter((float) INT32_MAX / 20.0f, 0.0f);
        return seconds >= 0.0f && seconds <= limit ? seconds : 0.0f;
    };

    const json::Value *icon = components->get("minecraft:icon");
    if (icon != nullptr) {
        if (icon->isString())
            definition.mIcon = icon->string();
        else if (icon->isObject() && icon->get("texture") != nullptr)
            definition.mIcon = icon->get("texture")->string();
    }

    const json::Value *displayName = components->get("minecraft:display_name");
    if (displayName != nullptr && displayName->get("value") != nullptr)
        definition.mDisplayName = displayName->get("value")->string(definition.mDisplayName);

    const json::Value *maxStack = components->get("minecraft:max_stack_size");
    if (maxStack != nullptr && maxStack->isObject())
        maxStack = maxStack->get("value");
    if (maxStack != nullptr)
        definition.mMaxStackSize = integer(maxStack, definition.mMaxStackSize);

    const json::Value *cooldown = components->get("minecraft:cooldown");
    if (cooldown != nullptr && cooldown->isObject()) {
        if (cooldown->get("category") != nullptr)
            definition.mCooldownCategory = cooldown->get("category")->string();
        if (cooldown->get("duration") != nullptr) {
            definition.mCooldownDuration = duration(cooldown->get("duration"));
            definition.mCooldownTicks = (int32_t) (definition.mCooldownDuration * 20.0f);
        }
        if (cooldown->get("type") != nullptr && cooldown->get("type")->string() == "attack")
            definition.mCooldownType = "attack";
    }

    const json::Value *food = components->get("minecraft:food");
    if (food != nullptr && food->isObject()) {
        definition.mIsFood = true;
        definition.mNutrition = std::max(0, integer(food->get("nutrition")));
        if (food->get("saturation_modifier") != nullptr)
            definition.mSaturationModifier = real(food->get("saturation_modifier"), 0.6f);
        if (food->get("can_always_eat") != nullptr)
            definition.mCanAlwaysEat = food->get("can_always_eat")->boolean(false);
        if (const json::Value *convertsTo = food->get("using_converts_to")) {
            if (convertsTo->isObject())
                convertsTo = convertsTo->get("name");
            if (convertsTo != nullptr && convertsTo->isString() && !convertsTo->mString.empty())
                definition.mUsingConvertsTo = qualify(convertsTo->mString);
        }
        if (const auto *silent = food->get("falcon:silent"))
            definition.mSilentFood = silent->boolean(false);
    }

    // the game takes these as the value itself or wrapped in an object
    const json::Value *handEquipped = components->get("minecraft:hand_equipped");
    if (handEquipped != nullptr && handEquipped->isObject())
        handEquipped = handEquipped->get("value");
    if (handEquipped != nullptr)
        definition.mHandEquipped = handEquipped->boolean(false);

    const std::pair<const char *, bool *> flags[] = {
            {"minecraft:allow_off_hand", &definition.mAllowOffHand},
            {"minecraft:can_destroy_in_creative", &definition.mCanDestroyInCreative},
            {"minecraft:glint", &definition.mGlint},
            {"minecraft:liquid_clipped", &definition.mLiquidClipped},
            {"minecraft:should_despawn", &definition.mShouldDespawn},
            {"minecraft:stacked_by_data", &definition.mStackedByData},
            {"minecraft:fire_resistant", &definition.mFireResistant},
    };
    for (const auto &flag: flags) {
        const json::Value *value = components->get(flag.first);
        if (value != nullptr && value->isObject())
            value = value->get("value");
        if (value != nullptr)
            *flag.second = value->boolean(*flag.second);
    }

    const json::Value *hoverTextColor = components->get("minecraft:hover_text_color");
    if (hoverTextColor != nullptr && hoverTextColor->isObject())
        hoverTextColor = hoverTextColor->get("value");
    if (hoverTextColor != nullptr && hoverTextColor->isString())
        definition.mHoverTextColor = hoverTextColor->string();

    const json::Value *damage = components->get("minecraft:damage");
    if (damage != nullptr && damage->isObject())
        damage = damage->get("value");
    if (damage != nullptr)
        definition.mDamage = integer(damage);

    const json::Value *tags = components->get("minecraft:tags");
    if (tags != nullptr && tags->isObject())
        tags = tags->get("tags");
    if (tags != nullptr && tags->isArray()) {
        for (const std::unique_ptr<json::Value> &tag: tags->mArray) {
            if (tag->isString()
                && std::find(definition.mTags.begin(), definition.mTags.end(), tag->string())
                           == definition.mTags.end())
                definition.mTags.push_back(tag->string());
        }
    }

    const json::Value *dyeable = components->get("minecraft:dyeable");
    if (dyeable != nullptr && dyeable->isObject()) {
        definition.mHasDyeable = true;
        readColor255(dyeable->get("default_color"), definition.mDyeableDefaultColor);
    }

    // a string is the button text; a bool keeps the default text
    const json::Value *interactButton = components->get("minecraft:interact_button");
    if (interactButton != nullptr) {
        if (interactButton->isString()) {
            definition.mHasInteractButton = true;
            definition.mInteractButtonText = interactButton->string();
        } else if (interactButton->mType == json::Value::Type::Boolean) {
            definition.mHasInteractButton = true;
        }
    }

    // block and each use_on entry are a block name or an object holding one
    const json::Value *blockPlacer = components->get("minecraft:block_placer");
    if (blockPlacer != nullptr && blockPlacer->isObject() && blockPlacer->get("block") != nullptr) {
        const auto blockName = [](const json::Value *value) {
            if (value != nullptr && value->isObject())
                value = value->get("name");
            return value != nullptr && value->isString() ? qualify(value->string()) : std::string();
        };
        definition.mPlacerBlock = blockName(blockPlacer->get("block"));
        definition.mHasBlockPlacer = !definition.mPlacerBlock.empty();
        const json::Value *useOn = blockPlacer->get("use_on");
        if (useOn != nullptr && useOn->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: useOn->mArray) {
                const std::string name = blockName(entry.get());
                if (!name.empty())
                    definition.mPlacerUseOn.push_back(name);
            }
        }
        if (blockPlacer->get("replace_block_item") != nullptr)
            definition.mPlacerReplacesBlockItem = blockPlacer->get("replace_block_item")->boolean(false);
        if (blockPlacer->get("aligned_placement") != nullptr)
            definition.mPlacerAligned = blockPlacer->get("aligned_placement")->boolean(false);
    }

    const json::Value *entityPlacer = components->get("minecraft:entity_placer");
    if (entityPlacer != nullptr && entityPlacer->isObject()) {
        const json::Value *entity = entityPlacer->get("entity");
        if (entity != nullptr && entity->isString()) {
            const std::string &identifier = entity->mString;
            const size_t eventStart = identifier.find('<');
            const std::string name = identifier.substr(0, eventStart);
            if (!name.empty()) {
                definition.mHasEntityPlacer = true;
                definition.mPlacerEntity = qualify(name);
                if (eventStart != std::string::npos && identifier.back() == '>')
                    definition.mPlacerSpawnEvent = identifier.substr(eventStart + 1,
                                                                     identifier.size() - eventStart - 2);
                definition.mEntityPlacerUseOn = readEntityPlacerFilter(entityPlacer->get("use_on"),
                                                                      definition.mIdentifier);
                definition.mEntityPlacerDispenseOn = readEntityPlacerFilter(entityPlacer->get("dispense_on"),
                                                                           definition.mIdentifier);
            }
        }
    }

    const json::Value *throwable = components->get("minecraft:throwable");
    if (throwable != nullptr && throwable->isObject()) {
        definition.mHasThrowable = true;
        definition.mLaunchPowerScale = real(throwable->get("launch_power_scale"), 1.0f);
        definition.mMaxLaunchPower = real(throwable->get("max_launch_power"), 1.0f);
        definition.mMinDrawDuration = duration(throwable->get("min_draw_duration"));
        definition.mMaxDrawDuration = duration(throwable->get("max_draw_duration"));
        if (throwable->get("do_swing_animation") != nullptr)
            definition.mThrowSwings = throwable->get("do_swing_animation")->boolean(false);
        if (throwable->get("scale_power_by_draw_duration") != nullptr)
            definition.mScalePowerByDraw = throwable->get("scale_power_by_draw_duration")->boolean(false);
    }

    const json::Value *projectile = components->get("minecraft:projectile");
    if (projectile != nullptr && projectile->isObject() && projectile->get("projectile_entity") != nullptr
        && projectile->get("projectile_entity")->isString()) {
        definition.mHasProjectile = true;
        definition.mProjectileEntity = qualify(projectile->get("projectile_entity")->string());
        if (projectile->get("minimum_critical_power") != nullptr)
            definition.mMinimumCriticalPower = real(projectile->get("minimum_critical_power"));
    }

    // each ammunition item is an item name or an object holding one
    const json::Value *shooter = components->get("minecraft:shooter");
    if (shooter != nullptr && shooter->isObject()) {
        definition.mHasShooter = true;
        const json::Value *ammunition = shooter->get("ammunition");
        if (ammunition != nullptr && ammunition->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: ammunition->mArray) {
                if (!entry->isObject())
                    continue;
                const json::Value *item = entry->get("item");
                if (item != nullptr && item->isObject())
                    item = item->get("name");
                if (item == nullptr || !item->isString())
                    continue;

                CustomAmmunition ammo;
                ammo.mItem = qualify(item->string());
                const auto flag = [&entry](const char *key) {
                    const json::Value *value = entry->get(key);
                    return value != nullptr && value->boolean(false);
                };
                ammo.mUseOffhand = flag("use_offhand");
                ammo.mSearchInventory = flag("search_inventory");
                ammo.mUseInCreative = flag("use_in_creative");
                definition.mAmmunition.push_back(std::move(ammo));
            }
        }
        if (shooter->get("max_draw_duration") != nullptr)
            definition.mShooterMaxDrawDuration = duration(shooter->get("max_draw_duration"));
        if (shooter->get("scale_power_by_draw_duration") != nullptr)
            definition.mShooterScalePowerByDraw = shooter->get("scale_power_by_draw_duration")->boolean(false);
        if (shooter->get("charge_on_draw") != nullptr)
            definition.mChargeOnDraw = shooter->get("charge_on_draw")->boolean(false);
    }

    const json::Value *fuel = components->get("minecraft:fuel");
    if (fuel != nullptr && fuel->isObject() && fuel->get("duration") != nullptr) {
        definition.mHasFuel = true;
        definition.mFuelDuration = duration(fuel->get("duration"));
    }

    const json::Value *compostable = components->get("minecraft:compostable");
    if (compostable != nullptr && compostable->isObject() && compostable->get("composting_chance") != nullptr) {
        definition.mHasCompostable = true;
        definition.mCompostingChance = std::clamp(integer(compostable->get("composting_chance")), 0, 100);
    }

    const json::Value *useModifiers = components->get("minecraft:use_modifiers");
    if (useModifiers != nullptr && useModifiers->isObject() && useModifiers->get("use_duration") != nullptr) {
        definition.mHasUseModifiers = true;
        definition.mUseDuration = duration(useModifiers->get("use_duration"));
        if (useModifiers->get("movement_modifier") != nullptr)
            definition.mMovementModifier = real(useModifiers->get("movement_modifier"), 1.0f);
        if (useModifiers->get("emit_vibrations") != nullptr)
            definition.mEmitVibrations = useModifiers->get("emit_vibrations")->boolean(true);
        if (useModifiers->get("start_sound") != nullptr && useModifiers->get("start_sound")->isString())
            definition.mUseStartSound = useModifiers->get("start_sound")->string();
        if (useModifiers->get("start_using") != nullptr && useModifiers->get("start_using")->isString())
            definition.mStartUsing = useModifiers->get("start_using")->string();
    }

    const json::Value *useAnimation = components->get("minecraft:use_animation");
    if (useAnimation != nullptr && useAnimation->isObject())
        useAnimation = useAnimation->get("value");
    if (useAnimation != nullptr && useAnimation->isString())
        definition.mUseAnimation = useAnimation->string();

    const json::Value *wearable = components->get("minecraft:wearable");
    if (wearable != nullptr && wearable->isObject() && wearable->get("slot") != nullptr
        && wearable->get("slot")->isString()) {
        definition.mHasWearable = true;
        definition.mWearableSlotName = wearable->get("slot")->string();
        definition.mWearableSlot = armorSlotOf(definition.mWearableSlotName);
        if (wearable->get("protection") != nullptr)
            definition.mProtection = integer(wearable->get("protection"));
        if (wearable->get("hides_player_location") != nullptr)
            definition.mHidesPlayerLocation = wearable->get("hides_player_location")->boolean(false);

        // older items keep their protection in minecraft:armor; the game moves it into the wearable
        const json::Value *armor = components->get("minecraft:armor");
        if (wearable->get("protection") == nullptr && armor != nullptr && armor->isObject()
            && armor->get("protection") != nullptr)
            definition.mProtection = integer(armor->get("protection"));
    }

    const json::Value *durability = components->get("minecraft:durability");
    if (durability != nullptr && durability->isObject() && durability->get("max_durability") != nullptr)
        definition.mMaxDurability = integer(durability->get("max_durability"));

    // the hits it takes wear it down: the game rejects the component on an item without durability
    const json::Value *damageAbsorption = components->get("minecraft:damage_absorption");
    if (damageAbsorption != nullptr && damageAbsorption->isObject()) {
        const json::Value *causes = damageAbsorption->get("absorbable_causes");
        if (definition.mMaxDurability <= 0) {
            LOG_WARN(LogAreaID::Script,
                     "Ignoring minecraft:damage_absorption of %s: it needs a minecraft:durability with a positive "
                     "max_durability",
                     definition.mIdentifier.c_str());
        } else if (causes != nullptr && causes->isArray()) {
            for (const std::unique_ptr<json::Value> &cause: causes->mArray) {
                if (cause->isString() && !cause->string().empty())
                    definition.mAbsorbableCauses.push_back(cause->string());
            }
        }
    }

    const json::Value *enchantable = components->get("minecraft:enchantable");
    if (enchantable != nullptr && enchantable->isObject()) {
        definition.mHasEnchantable = true;
        if (enchantable->get("value") != nullptr)
            definition.mEnchantableValue = integer(enchantable->get("value"));
        if (enchantable->get("slot") != nullptr)
            definition.mEnchantableSlot = StringUtil::toLowerCase(enchantable->get("slot")->string("none"));
    }

    // minecraft:repairable: each repair_items entry lists items (names or {"name": ...})
    // and a repair_amount: number or Molang expression
    const json::Value *repairable = components->get("minecraft:repairable");
    const json::Value *repairItems = repairable != nullptr && repairable->isObject()
                                             ? repairable->get("repair_items")
                                             : nullptr;
    if (repairItems != nullptr && repairItems->isArray()) {
        for (const std::unique_ptr<json::Value> &entry: repairItems->mArray) {
            if (!entry->isObject())
                continue;

            CustomRepairEntry repair;
            const json::Value *itemList = entry->get("items");
            if (itemList != nullptr && itemList->isArray()) {
                for (const std::unique_ptr<json::Value> &item: itemList->mArray) {
                    if (item->isString())
                        repair.mItems.push_back(qualify(item->string()));
                    else if (item->isObject() && item->get("name") != nullptr)
                        repair.mItems.push_back(qualify(item->get("name")->string()));
                }
            }

            const json::Value *amount = entry->get("repair_amount");
            if (amount != nullptr && amount->isString())
                repair.mAmount = amount->string();
            else if (amount != nullptr && amount->isNumber())
                repair.mAmount = std::to_string(amount->number(0.0));
            else if (amount != nullptr && amount->isObject() && amount->get("expression") != nullptr)
                repair.mAmount = amount->get("expression")->string();

            if (!repair.mItems.empty() && !repair.mAmount.empty())
                definition.mRepairItems.push_back(std::move(repair));
        }
    }

    definition.mCustomComponents = readCustomComponents(*components);

    const json::Value *digger = components->get("minecraft:digger");
    if (digger != nullptr && digger->isObject()) {
        definition.mHasDigger = true;
        if (digger->get("use_efficiency") != nullptr)
            definition.mDiggerUseEfficiency = digger->get("use_efficiency")->boolean(false);

        const json::Value *destroySpeeds = digger->get("destroy_speeds");
        if (destroySpeeds != nullptr && destroySpeeds->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: destroySpeeds->mArray) {
                if (!entry->isObject())
                    continue;

                const json::Value *speedValue = entry->get("speed");
                const int32_t speed = integer(speedValue);
                if (speed <= 0)
                    continue;

                const json::Value *block = entry->get("block");
                if (block == nullptr)
                    continue;

                CustomDiggerSpeed rule;
                rule.mSpeed = speed;
                const json::Value *name = block->isString() ? block : block->get("name");
                const json::Value *tags = block->get("tags");
                if (name != nullptr && !name->string().empty())
                    rule.mBlock = qualify(name->string());
                if (tags != nullptr)
                    rule.mTags = tags->string();
                if (rule.mBlock.empty() && rule.mTags.empty())
                    continue;

                if (const json::Value *states = block->get("states"); states != nullptr) {
                    if (!states->isObject())
                        continue;
                    for (const auto &key: states->mKeys) {
                        const json::Value *value = states->get(key);
                        if (value->isString())
                            rule.mStates.putString(key, value->mString);
                        else if (value->isNumber())
                            rule.mStates.putInt(key, value->integer(0));
                        else if (value->mType == json::Value::Type::Boolean)
                            rule.mStates.putBool(key, value->mBoolean);
                    }
                    if (rule.mStates.getKeys().size() != states->mKeys.size())
                        continue;
                }
                definition.mDiggerSpeeds.push_back(std::move(rule));
            }
        }
    }
}

bool CustomContentRegistry::isSpawnEgg(const std::string &identifier) const {
    return std::find(mSpawnEggs.begin(), mSpawnEggs.end(), identifier) != mSpawnEggs.end();
}

void CustomContentRegistry::_registerSpawnEgg(const CustomActorDefinition &actor, ItemDefinitionRegistry &items) {
    if (!actor.mIsSpawnable)
        return;

    const std::string identifier = SpawnEggItem::eggOf(actor.mIdentifier);
    if (hasIdentifier(identifier) || items.getDefinition(identifier) != nullptr)
        return;

    const int32_t networkId = mNextItemNetworkId++;
    // no components: the client takes the egg's look from the actor's resource pack
    items.registerDefinition(std::make_shared<ItemDefinition>(identifier, networkId, false, Tag::ofCompound()));
    const std::string name = prettify(identifier);
    StringToItemParser::getInstance().registerItem(
            identifier, [networkId, identifier, name]() { return Item(networkId, identifier, name, 64); });
    PluginContentRegistry::getInstance().addItemType(Item(networkId, identifier, name, 64));
    mSpawnEggs.push_back(identifier);
}

void CustomContentRegistry::_registerItem(const CustomItemDefinition &item, ItemDefinitionRegistry &items) {
    for (const CustomItemDefinition &existing: mItems) {
        if (existing.mIdentifier == item.mIdentifier) {
            LOG_WARN(LogAreaID::Script, "Skipping duplicate custom item %s", item.mIdentifier.c_str());
            return;
        }
    }

    CustomItemDefinition stored = item;
    stored.mNetworkId = mNextItemNetworkId++;

    Tag componentData = _buildItemComponentData(stored, items);
    // Keep a server-side label without overriding the client's language file.
    if (stored.mDisplayName.empty())
        stored.mDisplayName = stored.mIdentifier.substr(stored.mIdentifier.find(':') + 1);
    items.registerDefinition(
            std::make_shared<ItemDefinition>(stored.mIdentifier, stored.mNetworkId, true, componentData));

    const std::string identifier = stored.mIdentifier;
    const std::string name = stored.mDisplayName;
    const int32_t networkId = stored.mNetworkId;
    const int32_t maxStackSize = stored.mMaxStackSize;
    const int32_t damage = stored.mDamage;
    const ArmorSlot wearableSlot = stored.mWearableSlot;
    const int32_t protection = stored.mProtection;
    StringToItemParser::getInstance().registerItem(
            identifier, [networkId, identifier, name, maxStackSize, damage, wearableSlot, protection]() {
                Item item(networkId, identifier, name, maxStackSize);
                item.getComponent<DamageItemComponent>()->mDamage = damage;
                if (wearableSlot != ArmorSlot::None)
                    item.setArmor(wearableSlot, protection);
                return item;
            });

    mItems.push_back(stored);
    LOG_TRACE(LogAreaID::Script, "Custom item %s registered (network id %d)", stored.mIdentifier.c_str(),
              stored.mNetworkId);
}

namespace {
    // LeafSupportingInFirstSolidBlockBelow, one below NumValidVersions
    const int16_t MOLANG_VERSION_LATEST = 12;
    const int8_t HIDDEN_IN_COMMANDS_DEFAULT = 2;
}

Tag CustomContentRegistry::_buildItemComponentData(const CustomItemDefinition &item, ItemDefinitionRegistry &items) {
    (void) items;

    int32_t creativeCategoryId = 4;
    if (item.mCreativeCategory == "construction")
        creativeCategoryId = 1;
    else if (item.mCreativeCategory == "nature")
        creativeCategoryId = 2;
    else if (item.mCreativeCategory == "equipment")
        creativeCategoryId = 3;

    Tag icon = Tag::ofCompound();
    Tag textures = Tag::ofCompound();
    textures.putString("default", item.mIcon);
    icon.put("textures", textures);

    Tag itemProperties = Tag::ofCompound();
    itemProperties.putInt("creative_category", creativeCategoryId);
    itemProperties.putString("creative_group", item.mCreativeGroup);
    // the value every data-driven item of the game carries
    itemProperties.putByte("hidden_in_commands", HIDDEN_IN_COMMANDS_DEFAULT);
    itemProperties.putString("enchantable_slot", item.mEnchantableSlot);
    itemProperties.putInt("enchantable_value", item.mEnchantableValue);
    itemProperties.putBool("allow_off_hand", item.mAllowOffHand);
    itemProperties.putBool("can_destroy_in_creative", item.mCanDestroyInCreative);
    itemProperties.putInt("damage", item.mDamage);
    itemProperties.putBool("foil", item.mGlint);
    itemProperties.putInt("frame_count", 1);
    itemProperties.putBool("hand_equipped", item.mHandEquipped);
    itemProperties.putBool("liquid_clipped", item.mLiquidClipped);
    itemProperties.putInt("max_stack_size", item.mMaxStackSize);
    itemProperties.putFloat("mining_speed", 1.0f);
    itemProperties.putBool("should_despawn", item.mShouldDespawn);
    itemProperties.putBool("stacked_by_data", item.mStackedByData);
    // eat is the one animation whose number the game's own items show
    itemProperties.putInt("use_animation", item.mUseAnimation == "eat" ? 1 : 0);
    itemProperties.putInt("use_duration", item.mHasUseModifiers ? (int32_t) std::lround(item.mUseDuration * 20.0f) : 0);
    itemProperties.put("minecraft:icon", icon);

    // the game leaves the key out for an item without a color
    if (!item.mHoverTextColor.empty())
        itemProperties.putString("hover_text_color", item.mHoverTextColor);

    if (item.mMaxDurability > 0)
        itemProperties.putInt("max_damage", item.mMaxDurability);

    Tag components = Tag::ofCompound();
    components.put("item_properties", itemProperties);

    // the client reads its item tags from item_tags; the game sends it even empty
    Tag itemTags = Tag::ofList(Tag::Type::String);
    for (const std::string &tag: item.mTags)
        itemTags.addToList(Tag::ofString(tag));
    components.put("item_tags", itemTags);

    if (!item.mTags.empty()) {
        Tag tagsComponent = Tag::ofCompound();
        tagsComponent.put("tags", itemTags);
        components.put("minecraft:tags", tagsComponent);
    }

    if (item.mHandEquipped) {
        Tag handEquipped = Tag::ofCompound();
        handEquipped.putBool("value", true);
        components.put("minecraft:hand_equipped", handEquipped);
    }

    // the one flag the game keeps as a component rather than an item property
    if (item.mFireResistant) {
        Tag fireResistant = Tag::ofCompound();
        fireResistant.putBool("value", true);
        components.put("minecraft:fire_resistant", fireResistant);
    }

    // use_on goes out empty: the game's own items only show the empty list, the server enforces the names
    if (item.mHasBlockPlacer) {
        Tag blockPlacer = Tag::ofCompound();
        blockPlacer.putBool("alignedPlacement", item.mPlacerAligned);
        blockPlacer.putString("block", item.mPlacerBlock);
        blockPlacer.putBool("canUseBlockAsIcon", item.mIcon.empty());
        blockPlacer.putBool("replaceBlockItem", item.mPlacerReplacesBlockItem);
        blockPlacer.put("use_on", Tag::ofList(Tag::Type::End));
        components.put("minecraft:block_placer", blockPlacer);
    }

    if (item.mHasThrowable) {
        Tag throwable = Tag::ofCompound();
        throwable.putBool("do_swing_animation", item.mThrowSwings);
        throwable.putFloat("launch_power_scale", item.mLaunchPowerScale);
        throwable.putFloat("max_draw_duration", item.mMaxDrawDuration);
        throwable.putFloat("max_launch_power", item.mMaxLaunchPower);
        throwable.putFloat("min_draw_duration", item.mMinDrawDuration);
        throwable.putBool("scale_power_by_draw_duration", item.mScalePowerByDraw);
        components.put("minecraft:throwable", throwable);
    }

    // the game writes the entity with its spawn event in angle brackets, empty when there is none
    if (item.mHasProjectile) {
        Tag projectile = Tag::ofCompound();
        projectile.putFloat("minimum_critical_power", item.mMinimumCriticalPower);
        projectile.putString("projectile_entity", item.mProjectileEntity.find('<') == std::string::npos
                                                          ? item.mProjectileEntity + "<>"
                                                          : item.mProjectileEntity);
        components.put("minecraft:projectile", projectile);
    }

    // each ammunition item goes out as an item descriptor: a compound holding its name
    if (item.mHasShooter) {
        Tag ammunition = Tag::ofList(Tag::Type::Compound);
        for (const CustomAmmunition &ammo: item.mAmmunition) {
            Tag descriptor = Tag::ofCompound();
            descriptor.putString("name", ammo.mItem);

            Tag entry = Tag::ofCompound();
            entry.put("item", descriptor);
            entry.putBool("use_offhand", ammo.mUseOffhand);
            entry.putBool("search_inventory", ammo.mSearchInventory);
            entry.putBool("use_in_creative", ammo.mUseInCreative);
            ammunition.addToList(entry);
        }

        Tag shooter = Tag::ofCompound();
        shooter.put("ammunition", ammunition);
        shooter.putFloat("max_draw_duration", item.mShooterMaxDrawDuration);
        shooter.putBool("scale_power_by_draw_duration", item.mShooterScalePowerByDraw);
        shooter.putBool("charge_on_draw", item.mChargeOnDraw);
        components.put("minecraft:shooter", shooter);
    }

    if (!item.mCooldownCategory.empty() || item.mCooldownDuration > 0.0f) {
        Tag cooldown = Tag::ofCompound();
        cooldown.putString("category", item.mCooldownCategory);
        cooldown.putFloat("duration", item.mCooldownDuration);
        cooldown.putString("type", item.mCooldownType);
        components.put("minecraft:cooldown", cooldown);
    }

    if (item.mHasFuel) {
        Tag fuel = Tag::ofCompound();
        fuel.putFloat("duration", item.mFuelDuration);
        components.put("minecraft:fuel", fuel);
    }

    if (item.mHasCompostable) {
        Tag compostable = Tag::ofCompound();
        compostable.putByte("composting_chance", (int8_t) item.mCompostingChance);
        components.put("minecraft:compostable", compostable);
    }

    if (item.mHasUseModifiers) {
        Tag useModifiers = Tag::ofCompound();
        useModifiers.putBool("emit_vibrations", item.mEmitVibrations);
        useModifiers.putFloat("movement_modifier", item.mMovementModifier);
        if (!item.mUseStartSound.empty())
            useModifiers.putString("start_sound", item.mUseStartSound);
        useModifiers.putString("start_using", item.mStartUsing);
        useModifiers.putFloat("use_duration", item.mUseDuration);
        components.put("minecraft:use_modifiers", useModifiers);
    }

    if (!item.mUseAnimation.empty()) {
        Tag useAnimation = Tag::ofCompound();
        useAnimation.putString("value", item.mUseAnimation);
        components.put("minecraft:use_animation", useAnimation);
    }

    if (item.mHasWearable) {
        Tag wearable = Tag::ofCompound();
        wearable.putString("slot", item.mWearableSlotName);
        wearable.putInt("protection", item.mProtection);
        wearable.putBool("hides_player_location", item.mHidesPlayerLocation);
        components.put("minecraft:wearable", wearable);
    }

    // the client times the break itself: without this it digs at the speed of an empty hand
    if (item.mHasDigger) {
        Tag destroySpeeds = Tag::ofList(Tag::Type::Compound);
        for (const CustomDiggerSpeed &speed: item.mDiggerSpeeds) {
            Tag block = Tag::ofCompound();
            block.putString("name", speed.mBlock);
            block.put("states", speed.mStates);
            block.putString("tags", speed.mTags);

            Tag entry = Tag::ofCompound();
            entry.put("block", block);
            entry.putInt("speed", speed.mSpeed);
            destroySpeeds.addToList(entry);
        }

        Tag digger = Tag::ofCompound();
        digger.putBool("use_efficiency", item.mDiggerUseEfficiency);
        digger.put("destroy_speeds", destroySpeeds);
        components.put("minecraft:digger", digger);
    }

    if (item.mDamage != 0) {
        Tag damage = Tag::ofCompound();
        damage.putShort("value", (int16_t) item.mDamage);
        components.put("minecraft:damage", damage);
    }

    // default_color goes out as [r, g, b] ints, white included
    if (item.mHasDyeable) {
        Tag dyeable = Tag::ofCompound();
        dyeable.put("default_color",
                    Tag::ofList(Tag::Type::Int, {Tag::ofInt((int32_t) ((item.mDyeableDefaultColor >> 16) & 0xFF)),
                                                 Tag::ofInt((int32_t) ((item.mDyeableDefaultColor >> 8) & 0xFF)),
                                                 Tag::ofInt((int32_t) (item.mDyeableDefaultColor & 0xFF))}));
        components.put("minecraft:dyeable", dyeable);
    }

    // the game writes this component as its bare text
    if (item.mHasInteractButton)
        components.putString("minecraft:interact_button", item.mInteractButtonText);

    if (!item.mDisplayName.empty()) {
        Tag displayName = Tag::ofCompound();
        displayName.putString("value", item.mDisplayName);
        components.put("minecraft:display_name", displayName);
    }

    Tag maxStack = Tag::ofCompound();
    maxStack.putByte("value", (int8_t) (item.mMaxStackSize > 127 ? 127 : item.mMaxStackSize));
    components.put("minecraft:max_stack_size", maxStack);

    if (item.mIsFood) {
        Tag food = Tag::ofCompound();
        food.putInt("nutrition", item.mNutrition);
        food.putFloat("saturation_modifier", item.mSaturationModifier);
        food.putBool("can_always_eat", item.mCanAlwaysEat);
        if (!item.mUsingConvertsTo.empty())
            food.putString("using_converts_to", item.mUsingConvertsTo);
        components.put("minecraft:food", food);
    }

    if (item.mMaxDurability > 0) {
        Tag durability = Tag::ofCompound();
        durability.putInt("max_durability", item.mMaxDurability);

        Tag damageChance = Tag::ofCompound();
        damageChance.putInt("min", 100);
        damageChance.putInt("max", 100);
        durability.put("damage_chance", damageChance);

        components.put("minecraft:durability", durability);
    }

    // the game writes value as a byte here, an int in item_properties
    if (item.mHasEnchantable) {
        Tag enchantable = Tag::ofCompound();
        enchantable.putString("slot", item.mEnchantableSlot);
        enchantable.putByte("value", (int8_t) item.mEnchantableValue);
        components.put("minecraft:enchantable", enchantable);
    }

    // the client previews anvil repairs from this: sent as the game writes it, each repair_amount an ExpressionNode
    // in object form: expression plus short MolangVersion, Latest (12) for pack content
    if (!item.mRepairItems.empty()) {
        Tag repairItems = Tag::ofList(Tag::Type::Compound);
        for (const CustomRepairEntry &entry: item.mRepairItems) {
            Tag items = Tag::ofList(Tag::Type::Compound);
            for (const std::string &name: entry.mItems) {
                Tag descriptor = Tag::ofCompound();
                descriptor.putString("name", name);
                items.addToList(descriptor);
            }

            Tag amount = Tag::ofCompound();
            amount.putString("expression", entry.mAmount);
            amount.putShort("version", MOLANG_VERSION_LATEST);

            Tag repair = Tag::ofCompound();
            repair.put("items", items);
            repair.put("repair_amount", amount);
            repairItems.addToList(repair);
        }

        Tag repairable = Tag::ofCompound();
        repairable.put("repair_items", repairItems);
        components.put("minecraft:repairable", repairable);
    }

    Tag definition = Tag::ofCompound();
    definition.putString("name", item.mIdentifier);
    definition.putInt("id", item.mNetworkId);
    definition.put("components", components);
    return definition;
}

void CustomContentRegistry::_loadPackBlocks(const std::string &packPath, ItemDefinitionRegistry &items,
                                            BlockDefinitionRegistry &blocks) {
    std::error_code error;
    const std::filesystem::path directory = std::filesystem::path(packPath) / "blocks";
    if (!std::filesystem::exists(directory, error))
        return;

    for (const std::filesystem::directory_entry &entry:
         std::filesystem::recursive_directory_iterator(directory, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".json")
            continue;

        const std::string contents = readFile(entry.path());
        std::unique_ptr<json::Value> root = json::parsePackFile(contents);
        if (root == nullptr || !root->isObject())
            continue;

        const json::Value *block = root->get("minecraft:block");
        if (block == nullptr || !block->isObject())
            continue;

        const json::Value *description = block->get("description");
        if (description == nullptr)
            continue;

        const json::Value *identifierValue = description->get("identifier");
        if (identifierValue == nullptr || !identifierValue->isString())
            continue;

        CustomBlockDefinition definition;
        definition.mIdentifier = qualify(identifierValue->string());
        definition.mDisplayName = prettify(definition.mIdentifier);
        definition.mTexture = definition.mIdentifier.substr(definition.mIdentifier.find(':') + 1);

        const json::Value *description2 = block->get("description");
        if (description2 != nullptr) {
            const json::Value *menuCategory = description2->get("menu_category");
            if (menuCategory != nullptr) {
                if (menuCategory->get("category") != nullptr)
                    definition.mMenuCategory = menuCategory->get("category")->string(definition.mMenuCategory);
                if (menuCategory->get("group") != nullptr)
                    definition.mCreativeGroup = menuCategory->get("group")->string();
            }
            const json::Value *states = description2->get("states");
            if (states != nullptr && states->isObject()) {
                for (const std::string &name: states->mKeys)
                    readStateValues(definition.mIdentifier, name, *states->get(name), definition.mStates);
                fitStateBits(definition.mIdentifier, definition.mStates);
            }
        }

        const json::Value *permutations = block->get("permutations");
        if (permutations != nullptr && permutations->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: permutations->mArray) {
                const json::Value *condition = entry->isObject() ? entry->get("condition") : nullptr;
                if (condition == nullptr || !condition->isString())
                    continue;
                CustomBlockPermutation permutation;
                permutation.mCondition = condition->string();
                const json::Value *permutationComponents = entry->get("components");
                if (permutationComponents != nullptr && permutationComponents->isObject()) {
                    permutation.mCustomComponents = readCustomComponents(*permutationComponents);
                    permutation.mComponents = json::stringify(*permutationComponents);
                }
                definition.mPermutations.push_back(std::move(permutation));
            }
        }

        const json::Value *components = block->get("components");
        if (components != nullptr && components->isObject()) {
            definition.mCustomComponents = readCustomComponents(*components);

            const json::Value *playlistSource = components->get("minecraft:jukebox_playlist_source");
            definition.mJukeboxPlaylistSource = playlistSource != nullptr
                                                && (playlistSource->isObject() || playlistSource->boolean(false));

            const json::Value *consumer = components->get("minecraft:redstone_consumer");
            // both descriptions start zeroed, min_power 0, min_fall_distance 0
            if (consumer != nullptr && consumer->isObject()) {
                definition.mRedstoneConsumer = true;
                if (consumer->get("min_power") != nullptr) {
                    // outside 0-15 is error 64; the block loader's mask drops the block
                    const double power = consumer->get("min_power")->number(0.0);
                    if (power < 0.0 || power > 15.0) {
                        LOG_WARN(LogAreaID::Script, "Skipping custom block %s: min_power outside 0-15",
                                 definition.mIdentifier.c_str());
                        continue;
                    }
                    definition.mRedstoneMinPower = (int32_t) power;
                }
            }

            const json::Value *instrument = components->get("minecraft:instrument_sound");
            if (instrument != nullptr && instrument->isObject()) {
                definition.mInstrumentSound = true;
                for (const std::string &face: instrument->mKeys) {
                    const json::Value *sound = instrument->get(face);
                    NoteBlockInstrument parsed;
                    if ((face == "up" || face == "down") && sound != nullptr && sound->isString()
                        && NoteBlock::instrumentOfSound(sound->string(), parsed))
                        definition.mInstrumentSounds.emplace_back(face, sound->string());
                }
            }

            const json::Value *fallOn = components->get("minecraft:entity_fall_on");
            if (fallOn != nullptr && fallOn->isObject()) {
                definition.mEntityFallOn = true;
                if (fallOn->get("min_fall_distance") != nullptr)
                    definition.mMinFallDistance = (float) fallOn->get("min_fall_distance")->number(0.0);
            }

            const json::Value *tick = components->get("minecraft:tick");
            if (tick != nullptr && tick->isObject()) {
                definition.mHasTick = true;
                const json::Value *range = tick->get("interval_range");
                if (range != nullptr && range->isArray() && range->mArray.size() == 2) {
                    definition.mTickMin = std::max(1, (int32_t) range->mArray[0]->integer(10));
                    definition.mTickMax = std::max(definition.mTickMin, (int32_t) range->mArray[1]->integer(10));
                }
                if (tick->get("looping") != nullptr)
                    definition.mTickLooping = tick->get("looping")->boolean(true);
            }

            const json::Value *neighbor = components->get("minecraft:neighbor_change");
            if (neighbor != nullptr) {
                // released from the experiment for format 1.26.60; an older document still needs it
                if (!mUpcomingCreatorFeatures && !formatAtLeast(*root, 1, 26, 60)) {
                    LOG_ERROR(LogAreaID::Script,
                              "Format version 1.26.60 is at least required to use minecraft:neighbor_change");
                    continue;
                }
                if (!readNeighborDirections(*neighbor, definition.mNeighborDirections)) {
                    LOG_WARN(LogAreaID::Script, "Skipping custom block %s: invalid neighbor_directions",
                             definition.mIdentifier.c_str());
                    continue;
                }
            }

            const json::Value *blockEntity = components->get("minecraft:block_entity");
            if (blockEntity != nullptr && blockEntity->isObject()) {
                // entity_storage needs the experiment, and so does container before format 1.26.20; the document
                // fails without it
                const json::Value *storage = blockEntity->get("entity_storage");
                const bool storesEntities = storage != nullptr && storage->boolean(false);
                const json::Value *container = blockEntity->get("container");
                if (!mUpcomingCreatorFeatures && container != nullptr && !formatAtLeast(*root, 1, 26, 20)) {
                    LOG_ERROR(LogAreaID::Script, "To use 'container' in 'minecraft:block_entity', experimental "
                                                 "creator features are required");
                    continue;
                }
                if (!mUpcomingCreatorFeatures && storesEntities) {
                    LOG_ERROR(LogAreaID::Script, "To use 'entity_storage' in 'minecraft:block_entity', experimental "
                                                 "creator features are required");
                    continue;
                }
                if (container != nullptr) {
                    // the crafting table opens its own screen: the game refuses both on one block
                    if (components->get("minecraft:crafting_table") != nullptr) {
                        LOG_ERROR(LogAreaID::Script, "Block cannot have both a \"container\" in "
                                                     "\"minecraft:block_entity\" and a \"minecraft:crafting_table\" "
                                                     "component.");
                        continue;
                    }
                    const json::Value *slots = container->isObject() ? container->get("slot_count") : nullptr;
                    const int32_t count = slots != nullptr && slots->isNumber() ? slots->integer(0) : 0;
                    if (count < DataDrivenBlockActor::MIN_SLOTS || count > DataDrivenBlockActor::MAX_SLOTS) {
                        LOG_WARN(LogAreaID::Script, "Skipping custom block %s: container slot_count must be 1 to 54",
                                 definition.mIdentifier.c_str());
                        continue;
                    }
                    definition.mContainerSlots = count;
                    const json::Value *title = container->get("title");
                    if (title != nullptr && title->isString())
                        definition.mContainerTitle = title->string();
                }
                const json::Value *dynamic = blockEntity->get("dynamic_properties");
                definition.mBlockEntity = true;
                definition.mDynamicProperties = dynamic != nullptr && dynamic->boolean(false);
                definition.mEntityStorage = storesEntities;
            }

            const json::Value *vibration = components->get("minecraft:vibration_properties");
            if (vibration != nullptr) {
                // released from the experiment for format 1.26.60, its fields lost their can_ prefix
                if (!mUpcomingCreatorFeatures && !formatAtLeast(*root, 1, 26, 60)) {
                    LOG_ERROR(LogAreaID::Script,
                              "Format version 1.26.60 is at least required to use minecraft:vibration_properties");
                    continue;
                }
                const json::Value *dampen = vibration->get("dampen_vibrations");
                if (dampen != nullptr)
                    definition.mCanDampenVibrations = dampen->boolean(false);
                const json::Value *occlude = vibration->get("occlude_vibrations");
                if (occlude != nullptr)
                    definition.mCanOccludeVibrations = occlude->boolean(false);
            }

            const json::Value *climbable = components->get("minecraft:climbable");
            if (climbable != nullptr) {
                // the document fails without the experiment
                if (!mUpcomingCreatorFeatures) {
                    LOG_ERROR(LogAreaID::Script,
                              "To use 'minecraft:climbable', experimental creator features are required");
                    continue;
                }
                const json::Value *climb = climbable->isObject() ? climbable->get("can_climb") : nullptr;
                definition.mCanClimb = climb != nullptr && climb->boolean(false);
                const json::Value *hold =
                        climbable->isObject() ? climbable->get("can_hold_position_while_sneaking") : nullptr;
                definition.mCanHoldPositionWhileSneaking = hold != nullptr && hold->boolean(false);
            }

            definition.mVoxelShapeCollision = mVoxelShapes && formatAtLeast(*root, 1, 26, 70);
            applyBlockComponents(*components, definition);
            const json::Value *placement = components->get("minecraft:placement_filter");
            if (placement != nullptr && placement->isObject())
                definition.mPlacementFilter = BlockPlacementFilter::parse(*placement, definition.mIdentifier);
        }

        _registerBlock(definition, items, blocks);
    }
}

void CustomContentRegistry::_registerBlock(const CustomBlockDefinition &block, ItemDefinitionRegistry &items,
                                           BlockDefinitionRegistry &blocks) {
    for (const CustomBlockDefinition &existing: mBlocks) {
        if (existing.mIdentifier == block.mIdentifier) {
            LOG_WARN(LogAreaID::Script, "Skipping duplicate custom block %s", block.mIdentifier.c_str());
            return;
        }
    }

    CustomBlockDefinition stored = block;
    stored.mVanillaBlockId = mNextBlockRuntimeId++;
    const Tag states = defaultStatesOf(stored);
    stored.mNetworkHash = BlockStateHasher::hash(stored.mIdentifier, states);
    resolveStateTraits(stored);
    if (stored.mNeighborDirections != 0)
        mNeighborListeners[stored.mIdentifier] = stored.mNeighborDirections;

    // hashed runtime ids: one definition per permutation, the default first
    blocks.registerDefinition(std::make_shared<BlockDefinition>(stored.mIdentifier, stored.mNetworkHash, states));
    for (const Tag &permutation: permutationsOf(stored)) {
        if (!(permutation == states))
            blocks.registerDefinition(std::make_shared<BlockDefinition>(
                    stored.mIdentifier, BlockStateHasher::hash(stored.mIdentifier, permutation), permutation));
    }

    // the client makes the item of each block itself, under this id, and draws the block as its icon: the entry only
    // names it. A pack item of the same name takes its place
    const int32_t BLOCK_ITEM_ID_BASE = 255;
    if (items.getDefinition(stored.mIdentifier) == nullptr)
        items.registerDefinition(std::make_shared<ItemDefinition>(
                stored.mIdentifier, BLOCK_ITEM_ID_BASE - stored.mVanillaBlockId, false, Tag::ofCompound()));

    BlockPropertyData property;
    property.mName = stored.mIdentifier;
    property.mProperties = _buildBlockPropertyNbt(stored);
    // Keep a server-side label without overriding the client's language file.
    if (stored.mDisplayName.empty())
        stored.mDisplayName = stored.mIdentifier.substr(stored.mIdentifier.find(':') + 1);
    mBlockProperties.push_back(property);

    StringToItemParser::getInstance().registerBlock(stored.mIdentifier, [stored, states]() {
        return Block(stored.mNetworkHash, stored.mIdentifier, stored.mDisplayName, states);
    });

    mBlocks.push_back(stored);
    LOG_TRACE(LogAreaID::Script, "Custom block %s registered (network hash %d)", stored.mIdentifier.c_str(),
              stored.mNetworkHash);
}

namespace {
    Tag collisionBoxComponent(const CustomBlockBox &box) {
        Tag component = Tag::ofCompound();
        component.putByte("enabled", box.mEnabled ? 1 : 0);

        // a voxel shape goes out as its boxes, in pixels like a plain box
        const std::vector<AxisAlignedBB> *shape =
                box.mVoxelShape.empty() ? nullptr : VoxelShapeRegistry::findBoxes(box.mVoxelShape);
        if (shape != nullptr) {
            Tag boxes = Tag::ofList(Tag::Type::Compound);
            for (const AxisAlignedBB &part: *shape) {
                Tag entry = Tag::ofCompound();
                entry.putFloat("minX", part.mMinX * 16.0f);
                entry.putFloat("minY", part.mMinY * 16.0f);
                entry.putFloat("minZ", part.mMinZ * 16.0f);
                entry.putFloat("maxX", part.mMaxX * 16.0f);
                entry.putFloat("maxY", part.mMaxY * 16.0f);
                entry.putFloat("maxZ", part.mMaxZ * 16.0f);
                boxes.addToList(entry);
            }
            component.put("boxes", boxes);
            return component;
        }

        if (box.mEnabled) {
            const float minX = box.mOrigin[0] + 8.0f;
            const float minY = box.mOrigin[1];
            const float minZ = box.mOrigin[2] + 8.0f;

            Tag entry = Tag::ofCompound();
            entry.putFloat("minX", minX);
            entry.putFloat("minY", minY);
            entry.putFloat("minZ", minZ);
            entry.putFloat("maxX", minX + box.mSize[0]);
            entry.putFloat("maxY", minY + box.mSize[1]);
            entry.putFloat("maxZ", minZ + box.mSize[2]);

            component.put("boxes", Tag::ofList(Tag::Type::Compound, {entry}));
        } else {
            component.put("boxes", Tag::ofList(Tag::Type::Compound));
        }

        return component;
    }

    Tag selectionBoxComponent(const CustomBlockBox &box) {
        Tag component = Tag::ofCompound();
        component.putByte("enabled", box.mEnabled ? 1 : 0);
        component.put("origin",
                      Tag::ofList(Tag::Type::Float, {Tag::ofFloat(box.mOrigin[0]), Tag::ofFloat(box.mOrigin[1]),
                                                     Tag::ofFloat(box.mOrigin[2])}));
        component.put("size", Tag::ofList(Tag::Type::Float, {Tag::ofFloat(box.mSize[0]), Tag::ofFloat(box.mSize[1]),
                                                             Tag::ofFloat(box.mSize[2])}));
        return component;
    }

    Tag geometryComponent(const std::string &identifier) {
        Tag geometry = Tag::ofCompound();
        geometry.put("bone_visibility", Tag::ofCompound());
        geometry.putString("culling", "");
        geometry.putString("culling_layer", "minecraft:culling_layer.undefined");
        geometry.putString("culling_shape", "");
        geometry.putString("identifier", identifier);
        geometry.putByte("ignoreGeometryForIsSolid", 1);
        geometry.putByte("needsLegacyTopRotation", 0);
        geometry.putByte("useLegacyBlockLightAbsorption", 0);
        geometry.putByte("uv_lock", 0);
        return geometry;
    }

    Tag transformationComponent(const CustomBlockTransformation &transformation) {
        Tag component = Tag::ofCompound();
        component.putFloat("TX", transformation.mTranslation[0]);
        component.putFloat("TY", transformation.mTranslation[1]);
        component.putFloat("TZ", transformation.mTranslation[2]);
        component.putInt("RX", transformation.mRotation[0]);
        component.putInt("RY", transformation.mRotation[1]);
        component.putInt("RZ", transformation.mRotation[2]);
        component.putFloat("RXP", transformation.mRotationPivot[0]);
        component.putFloat("RYP", transformation.mRotationPivot[1]);
        component.putFloat("RZP", transformation.mRotationPivot[2]);
        component.putFloat("SX", transformation.mScale[0]);
        component.putFloat("SY", transformation.mScale[1]);
        component.putFloat("SZ", transformation.mScale[2]);
        component.putFloat("SXP", transformation.mScalePivot[0]);
        component.putFloat("SYP", transformation.mScalePivot[1]);
        component.putFloat("SZP", transformation.mScalePivot[2]);
        component.putByte("hasJsonVersionBeforeValidation", 0);
        return component;
    }

    Tag materialComponent(const CustomBlockMaterial &material) {
        const int8_t FACE_DIMMING = 1 << 0;
        const int8_t ISOTROPIC = 1 << 1;

        Tag instance = Tag::ofCompound();
        instance.putFloat("ambient_occlusion", material.mAmbientOcclusion);
        instance.putByte("packed_bools", (int8_t) ((material.mFaceDimming ? FACE_DIMMING : 0)
                                                   | (material.mIsotropic ? ISOTROPIC : 0)));
        instance.putString("render_method", material.mRenderMethod);
        instance.putString("texture", material.mTexture);
        instance.putString("tint_method", material.mTintMethod);
        return instance;
    }

    Tag materialInstancesComponent(const CustomBlockDefinition &block) {
        Tag materials = Tag::ofCompound();
        for (const CustomBlockMaterial &material: block.mMaterials)
            materials.put(material.mName, materialComponent(material));
        if (block.mMaterials.empty()) {
            CustomBlockMaterial material;
            material.mTexture = block.mTexture;
            materials.put(material.mName, materialComponent(material));
        }

        Tag mappings = Tag::ofCompound();
        for (const auto &[face, name]: block.mMaterialMappings)
            mappings.putString(face, name);

        Tag component = Tag::ofCompound();
        component.put("mappings", mappings);
        component.put("materials", materials);
        return component;
    }
}

namespace {
    // the client NBT of a definition's components
    Tag clientComponents(const CustomBlockDefinition &block) {
        Tag components = Tag::ofCompound();

        Tag frictionComponent = Tag::ofCompound();
        frictionComponent.putFloat("value", block.mHasFriction ? block.mFriction : 0.4f);
        components.put("minecraft:friction", frictionComponent);

        Tag destructibleByExplosion = Tag::ofCompound();
        destructibleByExplosion.putInt("explosion_resistance",
                                       block.mHasExplosionResistance ? (int32_t) block.mExplosionResistance : 0);
        components.put("minecraft:destructible_by_explosion", destructibleByExplosion);

        // the client reads value as the block's hardness; base_time_to_destroy is only the behavior pack name
        Tag destructibleByMining = Tag::ofCompound();
        destructibleByMining.putFloat("value", block.mHasDestroyTime ? block.mDestroyTime : 0.0f);
        // the hardness while holding a matching item, instead of value; each item as an item descriptor
        if (!block.mItemSpeeds.empty()) {
            Tag speeds = Tag::ofList(Tag::Type::Compound);
            for (const CustomBlockItemSpeed &speed: block.mItemSpeeds) {
                Tag item = Tag::ofCompound();
                if (!speed.mTagExpression.empty()) {
                    item.putString("Tags", speed.mTagExpression);
                    item.putShort("MolangVersion", MOLANG_VERSION_LATEST);
                } else if (!speed.mItemTag.empty()) {
                    item.putString("ItemTag", speed.mItemTag);
                } else {
                    item.putString("Name", qualify(speed.mItemName));
                }
                Tag entry = Tag::ofCompound();
                entry.put("item", item);
                entry.putFloat("destroy_speed", speed.mDestroySpeed);
                speeds.addToList(entry);
            }
            destructibleByMining.put("item_specific_speeds", speeds);
        }
        components.put("minecraft:destructible_by_mining", destructibleByMining);

        Tag lightDampening = Tag::ofCompound();
        lightDampening.putByte("lightLevel", (int8_t) block.mLightDampening);
        components.put("minecraft:light_dampening", lightDampening);

        Tag lightEmission = Tag::ofCompound();
        lightEmission.putByte("emission", (int8_t) block.mLightEmission);
        components.put("minecraft:light_emission", lightEmission);

        components.putString("minecraft:map_color", "#ffffff");

        components.put("minecraft:geometry", geometryComponent(block.mGeometry));
        components.put("minecraft:material_instances", materialInstancesComponent(block));
        if (block.mTransformation.mDeclared)
            components.put("minecraft:transformation", transformationComponent(block.mTransformation));
        components.put("minecraft:collision_box", collisionBoxComponent(block.mCollision));
        components.put("minecraft:selection_box", selectionBoxComponent(block.mSelection));

        if (!block.mDisplayName.empty()) {
            Tag displayName = Tag::ofCompound();
            displayName.putString("value", block.mDisplayName);
            components.put("minecraft:display_name", displayName);
        }
        return components;
    }

    // a permutation sends only what it declares, in the client form of the block's own components
    Tag permutationComponents(const CustomBlockDefinition &block, const std::string &declared) {
        Tag components = Tag::ofCompound();
        const std::unique_ptr<json::Value> json = json::parse(declared);
        if (json == nullptr || !json->isObject())
            return components;

        CustomBlockDefinition overlay = block;
        applyBlockComponents(*json, overlay);
        const Tag full = clientComponents(overlay);
        for (const std::string &key: json->mKeys) {
            const Tag *component = full.get(key);
            if (component != nullptr)
                components.put(key, *component);
        }
        return components;
    }
}

Tag CustomContentRegistry::_buildBlockPropertyNbt(const CustomBlockDefinition &block) {
    Tag properties = Tag::ofCompound();
    const Tag components = clientComponents(block);
    properties.put("components", components);

    // properties [{name, enum}], permutations [{condition, components}]
    if (!block.mStates.empty()) {
        Tag states = Tag::ofList(Tag::Type::Compound);
        for (const CustomBlockStateValues &state: block.mStates) {
            Tag property = Tag::ofCompound();
            property.putString("name", state.mName);
            property.put("enum", Tag::ofList(state.mValues.front().getType(), state.mValues));
            states.addToList(property);
        }
        properties.put("properties", states);
    }
    if (!block.mPermutations.empty()) {
        Tag permutations = Tag::ofList(Tag::Type::Compound);
        for (const CustomBlockPermutation &permutation: block.mPermutations) {
            Tag entry = Tag::ofCompound();
            entry.putString("condition", permutation.mCondition);
            entry.put("components", permutationComponents(block, permutation.mComponents));
            permutations.addToList(entry);
        }
        properties.put("permutations", permutations);
    }

    Tag menuCategory = Tag::ofCompound();
    menuCategory.putString("category", block.mMenuCategory);
    menuCategory.putString("group", "");
    menuCategory.putByte("is_hidden_in_commands", 0);
    properties.put("menu_category", menuCategory);

    properties.putInt("molangVersion", 9);

    Tag vanillaBlockData = Tag::ofCompound();
    vanillaBlockData.putInt("block_id", block.mVanillaBlockId);
    vanillaBlockData.putString("material", "dirt");
    properties.put("vanilla_block_data", vanillaBlockData);

    return properties;
}
