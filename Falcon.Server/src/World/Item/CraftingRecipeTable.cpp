#include "World/Item/CraftingRecipeTable.h"
#include "CraftingRecipeJson.h"
#include "Core/Json/Json.h"
#include "Core/NBT/NbtIo.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/ProtocolData.h"
#include "Protocol/Types/CraftingRecipeEntry.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Item/ItemNetworkIdTable.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
    struct IngredientChoice {
        bool mEmpty = true;
        std::string mItemId;
        int32_t mAuxValue = 0;
        int32_t mCount = 0;
    };

    struct RecipeStorage {
        std::vector<CraftingIngredientData> mIngredients;
        std::vector<CraftingOutputData> mOutputs;
        std::vector<CraftingRecipeData> mRecipes;
        std::vector<FurnaceRecipeData> mFurnaceRecipes;
        std::vector<FurnaceRecipeData> mCampfireRecipes;
        std::vector<FurnaceRecipeData> mSoulCampfireRecipes;
        std::vector<SmithingRecipeEntry> mSmithing[2];
        std::vector<StonecutterRecipeData> mStonecutterRecipes;
        std::vector<BrewingMixData> mPotionMixes;
        std::vector<BrewingMixData> mContainerMixes;
        std::vector<MaterialReductionData> mMaterialReductions;
        std::deque<std::string> mStrings;
        std::unordered_map<std::string, RecipeUnlockRequirement> mUnlocking;
        bool mLoaded = false;

        const char *store(const std::string &value) {
            mStrings.push_back(value);
            return mStrings.back().c_str();
        }
    };

    using TagMap = std::unordered_map<std::string, std::vector<std::string>>;

    TagMap loadTags() {
        TagMap tags;
        std::unique_ptr<json::Value> root = json::parse(FalconCraftingData::kItemTagsJson);
        if (root == nullptr || root->mType != json::Value::Type::Object)
            return tags;

        for (const auto &entry: root->mObject) {
            if (entry.second->mType != json::Value::Type::Array)
                continue;
            std::vector<std::string> values;
            for (const std::unique_ptr<json::Value> &value: entry.second->mArray) {
                if (value->mType == json::Value::Type::String)
                    values.push_back(value->mString);
            }
            tags.emplace(entry.first, std::move(values));
        }
        return tags;
    }

    bool stripMetadataSuffix(std::string &itemId, int32_t &metadata) {
        const size_t namespaceSeparator = itemId.find(':');
        const size_t metadataSeparator = itemId.find_last_of(':');
        if (namespaceSeparator == std::string::npos || metadataSeparator == namespaceSeparator
            || metadataSeparator + 1 == itemId.size()) {
            return false;
        }

        int32_t parsed = 0;
        for (size_t index = metadataSeparator + 1; index < itemId.size(); ++index) {
            const char digit = itemId[index];
            if (digit < '0' || digit > '9')
                return false;
            const int value = digit - '0';
            if (parsed > (INT32_MAX - value) / 10)
                return false;
            parsed = parsed * 10 + value;
        }

        itemId.resize(metadataSeparator);
        metadata = parsed;
        return true;
    }

    std::vector<IngredientChoice> parseIngredient(const json::Value &value, const TagMap &tags) {
        const json::Value *typeValue = value.get("type");
        const std::string type = typeValue == nullptr ? std::string() : typeValue->string();
        const json::Value *countValue = value.get("count");
        const int32_t count = countValue == nullptr ? 1 : countValue->integer(1);
        if (count <= 0)
            return {};

        if (type == "item_tag") {
            const json::Value *tag = value.get("itemTag");
            if (tag == nullptr)
                return {};
            const auto it = tags.find(tag->string());
            if (it == tags.end())
                return {};
            std::vector<IngredientChoice> choices;
            for (const std::string &itemId: it->second)
                choices.push_back({false, itemId, -1, count});
            return choices;
        }

        if (type != "name" && type != "default")
            return {};
        const json::Value *itemId = value.get("itemId");
        if (itemId == nullptr || itemId->mType != json::Value::Type::String)
            return {};
        const json::Value *auxValue = value.get("auxValue");
        int32_t aux = auxValue == nullptr ? 0 : auxValue->integer(0);
        std::string canonicalItemId = itemId->mString;
        int32_t suffixAux = 0;
        if (stripMetadataSuffix(canonicalItemId, suffixAux) && auxValue == nullptr)
            aux = suffixAux;
        return {{false, std::move(canonicalItemId), aux, count}};
    }

    std::string decodeBase64(const std::string &value) {
        static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string decoded;
        unsigned int buffer = 0;
        int bits = 0;
        for (const char character: value) {
            if (character == '=')
                break;
            const size_t index = alphabet.find(character);
            if (index == std::string::npos)
                return {};
            buffer = (buffer << 6) | (unsigned int) index;
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                decoded.push_back((char) ((buffer >> bits) & 0xff));
                buffer &= (1u << bits) - 1;
            }
        }
        return decoded;
    }

    Tag outputTag(const json::Value &output) {
        const json::Value *encoded = output.get("nbt_b64");
        if (encoded == nullptr || encoded->mType != json::Value::Type::String)
            return Tag();
        const std::string bytes = decodeBase64(encoded->mString);
        if (bytes.empty())
            return Tag();
        ReadOnlyBinaryStream stream(bytes);
        return NbtIo::readTag(stream, NbtVariant::LittleEndian);
    }

    void addRecipe(RecipeStorage &storage, const json::Value &source, int32_t width, int32_t height,
                   const std::vector<IngredientChoice> &ingredients, size_t variant, bool chemistry) {
        const json::Value *outputData = source.get("output");
        if (outputData == nullptr || outputData->mType != json::Value::Type::Array || outputData->mArray.empty())
            return;

        const size_t outputOffset = storage.mOutputs.size();
        for (const std::unique_ptr<json::Value> &output: outputData->mArray) {
            const json::Value *itemId = output->get("id");
            if (itemId == nullptr || itemId->mType != json::Value::Type::String)
                continue;
            const json::Value *countValue = output->get("count");
            const int32_t count = countValue == nullptr ? 1 : countValue->integer(1);
            const json::Value *damageValue = output->get("damage");
            const int32_t damage = damageValue == nullptr ? 0 : damageValue->integer(0);
            storage.mOutputs.push_back({storage.store(itemId->mString), count, damage, outputTag(*output)});
        }
        if (storage.mOutputs.size() == outputOffset)
            return;

        const size_t ingredientOffset = storage.mIngredients.size();
        for (const IngredientChoice &ingredient: ingredients) {
            if (ingredient.mEmpty)
                storage.mIngredients.push_back({nullptr, 0, 0});
            else
                storage.mIngredients.push_back(
                        {storage.store(ingredient.mItemId), ingredient.mAuxValue, ingredient.mCount});
        }

        const json::Value *id = source.get("id");
        const json::Value *uuid = source.get("uuid");
        const std::string baseId = id == nullptr ? "falcon.recipe" : id->string("falcon.recipe");
        const std::string recipeId = variant == 0 ? baseId : baseId + "#" + std::to_string(variant);
        const std::string uuidValue = uuid == nullptr ? std::string() : uuid->string();
        const int32_t priority = source.get("priority") == nullptr ? 0 : source.get("priority")->integer(0);
        storage.mRecipes.push_back({storage.store(recipeId), width, height, (uint32_t) ingredientOffset,
                                    (uint32_t) ingredients.size(), (uint32_t) outputOffset,
                                    (uint32_t) (storage.mOutputs.size() - outputOffset), storage.store(uuidValue),
                                    priority, chemistry});
    }

    void addVariants(RecipeStorage &storage, const json::Value &source, int32_t width, int32_t height,
                     const std::vector<std::vector<IngredientChoice>> &choices, bool chemistry) {
        std::vector<IngredientChoice> selected(choices.size());
        size_t variant = 0;
        std::function<void(size_t)> visit = [&](size_t index) {
            if (index == choices.size()) {
                addRecipe(storage, source, width, height, selected, variant++, chemistry);
                return;
            }
            for (const IngredientChoice &choice: choices[index]) {
                selected[index] = choice;
                visit(index + 1);
            }
        };
        visit(0);
    }

    void loadShapedRecipe(RecipeStorage &storage, const json::Value &source, const TagMap &tags, bool chemistry) {
        const json::Value *shapeData = source.get("shape");
        const json::Value *inputData = source.get("input");
        if (shapeData == nullptr || inputData == nullptr || shapeData->mType != json::Value::Type::Array
            || inputData->mType != json::Value::Type::Object || shapeData->mArray.empty())
            return;

        std::vector<std::string> shape;
        for (const std::unique_ptr<json::Value> &row: shapeData->mArray) {
            if (row->mType != json::Value::Type::String)
                return;
            shape.push_back(row->mString);
        }
        const int32_t height = (int32_t) shape.size();
        const int32_t width = (int32_t) shape.front().size();
        if (width <= 0 || width > 3 || height <= 0 || height > 3)
            return;

        std::unordered_map<char, size_t> symbolIndexes;
        std::vector<std::vector<IngredientChoice>> symbolChoices;
        for (const std::string &row: shape) {
            if ((int32_t) row.size() != width)
                return;
            for (char symbol: row) {
                if (symbol == ' ' || symbolIndexes.count(symbol) != 0)
                    continue;
                const std::string key(1, symbol);
                const json::Value *ingredient = inputData->get(key);
                if (ingredient == nullptr)
                    return;
                std::vector<IngredientChoice> choices = parseIngredient(*ingredient, tags);
                if (choices.empty())
                    return;
                symbolIndexes[symbol] = symbolChoices.size();
                symbolChoices.push_back(std::move(choices));
            }
        }

        std::vector<IngredientChoice> selected(symbolChoices.size());
        std::vector<std::vector<IngredientChoice>> variants;
        std::function<void(size_t)> visit = [&](size_t index) {
            if (index == symbolChoices.size()) {
                std::vector<IngredientChoice> slots;
                slots.reserve((size_t) width * (size_t) height);
                for (const std::string &row: shape) {
                    for (char symbol: row) {
                        if (symbol == ' ')
                            slots.push_back({});
                        else
                            slots.push_back(selected[symbolIndexes[symbol]]);
                    }
                }
                variants.push_back(std::move(slots));
                return;
            }
            for (const IngredientChoice &choice: symbolChoices[index]) {
                selected[index] = choice;
                visit(index + 1);
            }
        };
        visit(0);

        size_t variant = 0;
        for (const std::vector<IngredientChoice> &ingredients: variants)
            addRecipe(storage, source, width, height, ingredients, variant++, chemistry);
    }

    void loadShapelessRecipe(RecipeStorage &storage, const json::Value &source, const TagMap &tags,
                             bool chemistry) {
        const json::Value *inputData = source.get("input");
        if (inputData == nullptr || inputData->mType != json::Value::Type::Array)
            return;

        std::vector<std::vector<IngredientChoice>> choices;
        for (const std::unique_ptr<json::Value> &input: inputData->mArray) {
            std::vector<IngredientChoice> parsed = parseIngredient(*input, tags);
            if (parsed.empty())
                return;
            choices.push_back(std::move(parsed));
        }
        addVariants(storage, source, 0, 0, choices, chemistry);
    }

    void loadFurnaceRecipe(RecipeStorage &storage, std::vector<FurnaceRecipeData> &target, const json::Value &source,
                           const TagMap &tags, const std::string &blockName) {
        const json::Value *inputData = source.get("input");
        const json::Value *outputData = source.get("output");
        if (inputData == nullptr || inputData->mType != json::Value::Type::Array || inputData->mArray.empty()
            || outputData == nullptr || outputData->mType != json::Value::Type::Array || outputData->mArray.empty()) {
            return;
        }

        const std::vector<IngredientChoice> choices = parseIngredient(*inputData->mArray.front(), tags);
        if (choices.empty()) {
            return;
        }

        const json::Value *output = outputData->mArray.front()->get("id");
        if (output == nullptr || output->mType != json::Value::Type::String) {
            return;
        }

        const json::Value *countValue = outputData->mArray.front()->get("count");
        const int32_t outputCount = countValue == nullptr ? 1 : countValue->integer(1);
        if (outputCount <= 0) {
            return;
        }

        const json::Value *id = source.get("id");
        const std::string baseId = id == nullptr ? "falcon.furnace" : id->string("falcon.furnace");
        const int32_t priority = source.get("priority") == nullptr ? 0 : source.get("priority")->integer(0);
        for (size_t index = 0; index < choices.size(); ++index) {
            const IngredientChoice &choice = choices[index];
            if (choice.mEmpty || choice.mItemId.empty() || choice.mCount <= 0) {
                continue;
            }
            const std::string recipeId = index == 0 ? baseId : baseId + "#" + std::to_string(index);
            target.push_back({storage.store(recipeId), storage.store(blockName), storage.store(choice.mItemId),
                              choice.mAuxValue, choice.mCount, storage.store(output->mString), outputCount, priority});
        }
    }

    void loadStonecutterRecipe(RecipeStorage &storage, const json::Value &source) {
        const json::Value *id = source.get("id");
        const json::Value *uuid = source.get("uuid");
        const json::Value *inputData = source.get("input");
        const json::Value *outputData = source.get("output");
        if (id == nullptr || inputData == nullptr || inputData->mType != json::Value::Type::Array
            || inputData->mArray.size() != 1 || outputData == nullptr || outputData->mType != json::Value::Type::Array
            || outputData->mArray.size() != 1) {
            return;
        }

        const json::Value &input = *inputData->mArray.front();
        const json::Value *inputType = input.get("type");
        const json::Value *inputItem = input.get("itemId");
        if (inputType == nullptr || inputType->string() != "name" || inputItem == nullptr
            || inputItem->mType != json::Value::Type::String) {
            return;
        }

        const json::Value *output = outputData->mArray.front()->get("id");
        if (output == nullptr || output->mType != json::Value::Type::String)
            return;

        const json::Value *auxValue = input.get("auxValue");
        int32_t inputAux = auxValue == nullptr ? 0 : auxValue->integer(0);
        std::string canonicalInputId = inputItem->mString;
        int32_t suffixAux = 0;
        if (stripMetadataSuffix(canonicalInputId, suffixAux) && auxValue == nullptr)
            inputAux = suffixAux;
        const json::Value *countValue = outputData->mArray.front()->get("count");
        const json::Value *priority = source.get("priority");
        const int32_t outputCount = countValue == nullptr ? 1 : countValue->integer(1);
        if (outputCount <= 0)
            return;

        storage.mStonecutterRecipes.push_back(
                {storage.store(id->string()), storage.store(uuid == nullptr ? std::string() : uuid->string()),
                 storage.store(canonicalInputId), inputAux, storage.store(output->mString), outputCount,
                 priority == nullptr ? 0 : priority->integer(0)});
    }

    void loadBrewingMixes(RecipeStorage &storage, std::vector<BrewingMixData> &target, const json::Value *mixes) {
        if (mixes == nullptr || mixes->mType != json::Value::Type::Array)
            return;

        for (const std::unique_ptr<json::Value> &mix: mixes->mArray) {
            const json::Value *input = mix->get("inputId");
            const json::Value *reagent = mix->get("reagentId");
            const json::Value *output = mix->get("outputId");
            if (input == nullptr || reagent == nullptr || output == nullptr)
                continue;

            const json::Value *inputMeta = mix->get("inputMeta");
            const json::Value *reagentMeta = mix->get("reagentMeta");
            const json::Value *outputMeta = mix->get("outputMeta");
            const json::Value *education = mix->get("education");
            target.push_back({storage.store(input->string()), inputMeta == nullptr ? -1 : inputMeta->integer(-1),
                              storage.store(reagent->string()), reagentMeta == nullptr ? -1 : reagentMeta->integer(-1),
                              storage.store(output->string()), outputMeta == nullptr ? -1 : outputMeta->integer(-1),
                              education != nullptr && education->boolean(false)});
        }
    }

    void loadMaterialReductions(RecipeStorage &storage, const json::Value *reducers) {
        if (reducers == nullptr || reducers->mType != json::Value::Type::Array)
            return;

        for (const std::unique_ptr<json::Value> &reducer: reducers->mArray) {
            const json::Value *input = reducer->get("inputId");
            const json::Value *outputs = reducer->get("outputs");
            if (input == nullptr || outputs == nullptr || outputs->mType != json::Value::Type::Array)
                continue;

            const json::Value *inputMeta = reducer->get("inputMeta");
            MaterialReductionData reduction{storage.store(input->string()),
                                            inputMeta == nullptr ? 0 : inputMeta->integer(0), {}};
            for (const std::unique_ptr<json::Value> &output: outputs->mArray) {
                const json::Value *item = output->get("itemId");
                const json::Value *count = output->get("count");
                if (item != nullptr && count != nullptr && count->integer(0) > 0)
                    reduction.mOutputs.push_back({storage.store(item->string()), count->integer(0)});
            }
            if (!reduction.mOutputs.empty())
                storage.mMaterialReductions.push_back(std::move(reduction));
        }
    }

    bool metaMatches(int32_t expected, int32_t actual) {
        return expected < 0 || expected == actual;
    }

    RecipeIngredientEntry smithingIngredient(const json::Value *ingredient) {
        RecipeIngredientEntry value;
        if (ingredient == nullptr)
            return value;
        if (const auto *name = ingredient->get("itemId")) {
            value.mItemId = name->string();
            value.mAuxValue = 0x7fff;
            value.mHasItem = !value.mItemId.empty();
        } else if (const auto *tag = ingredient->get("itemTag")) {
            value.mType = RecipeIngredientType::ItemTag;
            value.mItemTag = tag->string();
            value.mHasItem = !value.mItemTag.empty();
        }
        return value;
    }

    void loadUnlockRequirement(RecipeStorage &storage, const json::Value &source) {
        const json::Value *id = source.get("id");
        const json::Value *data = source.get("unlockingRequirements");
        if (id == nullptr || data == nullptr || data->mType != json::Value::Type::Object)
            return;

        RecipeUnlockRequirement requirement;
        const json::Value *context = data->get("context");
        requirement.mContext = (RecipeUnlockRequirement::Context) (context == nullptr ? 0 : context->integer(0));
        const json::Value *items = data->get("items");
        if (items != nullptr && items->mType == json::Value::Type::Array) {
            for (const std::unique_ptr<json::Value> &item: items->mArray) {
                const json::Value *type = item->get("type");
                const json::Value *count = item->get("count");
                RecipeIngredientEntry entry;
                entry.mHasItem = true;
                entry.mCount = count == nullptr ? 1 : count->integer(1);
                if (type != nullptr && type->string() == "item_tag") {
                    const json::Value *tag = item->get("itemTag");
                    if (tag == nullptr)
                        continue;
                    entry.mType = RecipeIngredientType::ItemTag;
                    entry.mItemTag = tag->string();
                } else {
                    const json::Value *itemId = item->get("itemId");
                    if (itemId == nullptr)
                        continue;
                    const json::Value *aux = item->get("auxValue");
                    entry.mItemId = itemId->string();
                    int32_t suffixAux = -1;
                    if (stripMetadataSuffix(entry.mItemId, suffixAux) && aux == nullptr)
                        entry.mAuxValue = suffixAux;
                    else
                        entry.mAuxValue = aux == nullptr ? -1 : aux->integer(-1);
                }
                requirement.mItems.push_back(std::move(entry));
            }
        }
        storage.mUnlocking[id->string()] = std::move(requirement);
    }

    RecipeStorage &getStorage() {
        static RecipeStorage storage;
        if (storage.mLoaded)
            return storage;
        storage.mLoaded = true;

        std::unique_ptr<json::Value> root = json::parse(FalconCraftingData::kRecipesJson);
        if (root == nullptr)
            return storage;
        const json::Value *recipes = root->get("recipes");
        if (recipes == nullptr || recipes->mType != json::Value::Type::Array)
            return storage;

        loadBrewingMixes(storage, storage.mPotionMixes, root->get("potionMixes"));
        // retail captures can omit the Education-only brewing recipes
        const BrewingMixData medicineMixes[] = {
                {"minecraft:potion", 4, "minecraft:element_20", 0, "minecraft:medicine", 0, true},
                {"minecraft:potion", 4, "minecraft:element_27", 0, "minecraft:medicine", 1, true},
                {"minecraft:potion", 4, "minecraft:element_47", 0, "minecraft:medicine", 2, true},
                {"minecraft:potion", 4, "minecraft:element_83", 0, "minecraft:medicine", 3, true},
        };
        for (const BrewingMixData &medicine: medicineMixes) {
            const auto existing = std::find_if(storage.mPotionMixes.begin(), storage.mPotionMixes.end(),
                                               [&](const BrewingMixData &mix) {
                                                   return std::string_view(mix.mInputId) == medicine.mInputId
                                                          && mix.mInputMeta == medicine.mInputMeta
                                                          && std::string_view(mix.mReagentId) == medicine.mReagentId
                                                          && mix.mReagentMeta == medicine.mReagentMeta;
                                               });
            if (existing == storage.mPotionMixes.end())
                storage.mPotionMixes.push_back(medicine);
        }
        loadBrewingMixes(storage, storage.mContainerMixes, root->get("containerMixes"));
        loadMaterialReductions(storage, root->get("materialReducers"));

        const TagMap tags = loadTags();
        for (const std::unique_ptr<json::Value> &recipe: recipes->mArray) {
            loadUnlockRequirement(storage, *recipe);
            const json::Value *type = recipe->get("type");
            const json::Value *block = recipe->get("block");
            if (type == nullptr || block == nullptr)
                continue;

            const std::string blockName = block->string();
            if (blockName == "furnace" || blockName == "blast_furnace" || blockName == "smoker"
                || blockName == "campfire" || blockName == "soul_campfire") {
                if (type->integer(-1) != 1)
                    continue;

                std::vector<FurnaceRecipeData> &target =
                        blockName == "campfire"          ? storage.mCampfireRecipes
                        : blockName == "soul_campfire"   ? storage.mSoulCampfireRecipes
                                                          : storage.mFurnaceRecipes;
                loadFurnaceRecipe(storage, target, *recipe, tags, blockName);
                continue;
            }

            if (blockName == "smithing_table") {
                const int kind = type->integer(-1);
                const auto *id = recipe->get("id");
                if ((kind != 6 && kind != 7) || id == nullptr)
                    continue;
                SmithingRecipeEntry entry;
                entry.mRecipeId = id->string();
                entry.mBlockName = blockName;
                entry.mTemplate = smithingIngredient(recipe->get("template"));
                entry.mInput = smithingIngredient(recipe->get("base"));
                entry.mAddition = smithingIngredient(recipe->get("addition"));
                if (!entry.mTemplate.mHasItem || !entry.mInput.mHasItem || !entry.mAddition.mHasItem)
                    continue;
                if (kind == 6) {
                    const auto *result = recipe->get("result");
                    const auto *name = result == nullptr ? nullptr : result->get("id");
                    const auto *network = name == nullptr ? nullptr : ItemNetworkIdTable::find(name->string());
                    if (network == nullptr)
                        continue;
                    entry.mOutput.mRuntimeId = network->mNetworkId;
                }
                storage.mSmithing[kind - 6].push_back(std::move(entry));
                continue;
            }

            if (blockName == "stonecutter") {
                if (type->integer(-1) == 1)
                    loadStonecutterRecipe(storage, *recipe);
                continue;
            }

            if (blockName != "crafting_table")
                continue;

            // 4 and 5: the chemistry lists, sent and crafted only in a world with Education Edition features
            switch (type->integer(-1)) {
                case 0:
                case 5:
                    loadShapedRecipe(storage, *recipe, tags, type->integer(-1) == 5);
                    break;
                case 1:
                case 4:
                    loadShapelessRecipe(storage, *recipe, tags, type->integer(-1) == 4);
                    break;
                // shulker boxes, bundles and harnesses that change colour
                case 3: {
                    const size_t first = storage.mRecipes.size();
                    loadShapelessRecipe(storage, *recipe, tags, false);
                    for (size_t index = first; index < storage.mRecipes.size(); ++index)
                        storage.mRecipes[index].mKeepsData = true;
                    break;
                }
                default:
                    break;
            }
        }
        return storage;
    }
}

const std::vector<SmithingRecipeEntry> &CraftingRecipeTable::getSmithingRecipes(bool trim) {
    return getStorage().mSmithing[trim ? 1 : 0];
}

const CraftingRecipeData *CraftingRecipeTable::getRecipes() {
    return getStorage().mRecipes.data();
}

size_t CraftingRecipeTable::getRecipeCount() {
    return getStorage().mRecipes.size();
}

const CraftingIngredientData *CraftingRecipeTable::getIngredients() {
    return getStorage().mIngredients.data();
}

const CraftingOutputData *CraftingRecipeTable::getOutputs() {
    return getStorage().mOutputs.data();
}

const FurnaceRecipeData *CraftingRecipeTable::getFurnaceRecipes() {
    return getStorage().mFurnaceRecipes.data();
}

size_t CraftingRecipeTable::getFurnaceRecipeCount() {
    return getStorage().mFurnaceRecipes.size();
}

const StonecutterRecipeData *CraftingRecipeTable::getStonecutterRecipes() {
    return getStorage().mStonecutterRecipes.data();
}

size_t CraftingRecipeTable::getStonecutterRecipeCount() {
    return getStorage().mStonecutterRecipes.size();
}

const FurnaceRecipeData *CraftingRecipeTable::findCampfireRecipe(const std::string &inputId, int32_t inputMeta,
                                                                 bool soul) {
    const RecipeStorage &storage = getStorage();
    const std::vector<FurnaceRecipeData> &recipes = soul ? storage.mSoulCampfireRecipes : storage.mCampfireRecipes;
    for (const FurnaceRecipeData &recipe: recipes) {
        if (inputId == recipe.mInputItemId && metaMatches(recipe.mInputAuxValue, inputMeta))
            return &recipe;
    }
    return nullptr;
}

const BrewingMixData *CraftingRecipeTable::findBrewingMix(const std::string &inputId, int32_t inputMeta,
                                                          const std::string &reagentId, int32_t reagentMeta,
                                                          bool education) {
    const RecipeStorage &storage = getStorage();
    for (const BrewingMixData &mix: storage.mPotionMixes) {
        if ((!mix.mEducation || education) && inputId == mix.mInputId && metaMatches(mix.mInputMeta, inputMeta)
            && reagentId == mix.mReagentId && metaMatches(mix.mReagentMeta, reagentMeta))
            return &mix;
    }

    for (const BrewingMixData &mix: storage.mContainerMixes) {
        if (inputId == mix.mInputId && reagentId == mix.mReagentId)
            return &mix;
    }
    return nullptr;
}

const std::vector<MaterialReductionData> &CraftingRecipeTable::getMaterialReductions() {
    return getStorage().mMaterialReductions;
}

const MaterialReductionData *CraftingRecipeTable::findMaterialReduction(const std::string &inputId,
                                                                        int32_t inputMeta) {
    for (const MaterialReductionData &reduction: getStorage().mMaterialReductions) {
        if (inputId == reduction.mInputId && reduction.mInputMeta == inputMeta)
            return &reduction;
    }
    return nullptr;
}

bool CraftingRecipeTable::isBrewingReagent(const std::string &reagentId, int32_t reagentMeta) {
    const RecipeStorage &storage = getStorage();
    for (const BrewingMixData &mix: storage.mPotionMixes) {
        if (reagentId == mix.mReagentId && metaMatches(mix.mReagentMeta, reagentMeta))
            return true;
    }

    for (const BrewingMixData &mix: storage.mContainerMixes) {
        if (reagentId == mix.mReagentId)
            return true;
    }
    return false;
}

bool CraftingRecipeTable::isKnownBy(const std::string &recipeId, int32_t protocol) {
    const ProtocolData *data = ProtocolData::find(protocol);
    if (data == nullptr)
        return true;

    static std::mutex mutex;
    static std::unordered_map<int32_t, std::unordered_set<std::string>> idsByProtocol;

    const std::lock_guard<std::mutex> lock(mutex);
    auto found = idsByProtocol.find(data->mProtocol);
    if (found == idsByProtocol.end()) {
        std::unordered_set<std::string> &ids = idsByProtocol[data->mProtocol];
        const std::unique_ptr<json::Value> root = json::parse(data->mRecipes);
        const json::Value *recipes = root == nullptr ? nullptr : root->get("recipes");
        if (recipes != nullptr && recipes->mType == json::Value::Type::Array) {
            for (const std::unique_ptr<json::Value> &recipe: recipes->mArray) {
                const json::Value *id = recipe->get("id");
                if (id != nullptr)
                    ids.insert(id->string());
            }
        }
        found = idsByProtocol.find(data->mProtocol);
    }

    return found->second.count(recipeId.substr(0, recipeId.find('#'))) != 0;
}

std::string CraftingRecipeTable::baseRecipeId(const std::string &recipeId) {
    return recipeId.substr(0, recipeId.find('#'));
}

const RecipeUnlockRequirement *CraftingRecipeTable::getUnlockRequirement(const std::string &recipeId) {
    const RecipeStorage &storage = getStorage();
    const auto found = storage.mUnlocking.find(baseRecipeId(recipeId));
    return found == storage.mUnlocking.end() ? nullptr : &found->second;
}

const std::vector<std::string> &CraftingRecipeTable::getItemTags(const std::string &identifier) {
    if (const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(identifier))
        return custom->mTags;

    static const std::unordered_map<std::string, std::vector<std::string>> TAGS_BY_ITEM = [] {
        std::unordered_map<std::string, std::vector<std::string>> byItem;
        for (const auto &entry: loadTags()) {
            for (const std::string &item: entry.second)
                byItem[item].push_back(entry.first);
        }

        for (auto &entry: byItem)
            std::sort(entry.second.begin(), entry.second.end());

        return byItem;
    }();

    static const std::vector<std::string> NO_TAGS;
    const auto found = TAGS_BY_ITEM.find(identifier);
    if (found == TAGS_BY_ITEM.end())
        return NO_TAGS;

    return found->second;
}
