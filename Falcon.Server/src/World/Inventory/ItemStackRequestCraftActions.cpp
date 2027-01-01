#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/ItemStackRequestHandler.h"

#include "Core/Event/EventBus.h"

#include "Core/Debug/BedrockLog.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "World/Inventory/AnvilRepair.h"
#include "World/Item/BannerPatterns.h"
#include "World/Inventory/BundleInventory.h"
#include "World/Inventory/BannerRecipes.h"
#include "World/Inventory/CartographyRecipes.h"
#include "World/Inventory/ChemistryRecipes.h"
#include "World/Inventory/GridRecipes.h"
#include "World/Inventory/GrindstoneRepair.h"
#include "World/Inventory/StonecutterRecipes.h"
#include "World/Actor/Trade/MerchantOffers.h"
#include "World/Item/ArmorTrims.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/EnchantmentHelper.h"
#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemProperties.h"
#include "World/Level/Block/Actor/BeaconBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "Scripting/Content/CustomContentRegistry.h"

#include <functional>
#include <algorithm>
#include <map>
#include <random>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "World/Inventory/ItemStackRequestDetail.h"

namespace ItemStackRequests {

    bool craftEnchant(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                      std::vector<TouchedSlot> &touched) {
        if (context.mCreatedOutputActive)
            return false;

        std::vector<EnchantmentInstance> enchantments;
        int32_t consumeCost = 0;
        int32_t requiredLevel = 0;
        if (!EnchantmentHelper::readOption(action.mRecipeNetworkId, enchantments, consumeCost, requiredLevel))
            return false;

        // the table enchants an item once: an enchanted one gets no options, and takes none rolled for another
        ItemStack *input = inventory.resolveSlot(ContainerSlotType::EnchantingInput, 0);
        if (input == nullptr || input->isAir() || !ItemEnchantments::read(*input).empty())
            return false;

        ItemStack *lapis = inventory.resolveSlot(ContainerSlotType::EnchantingMaterial, 0);

        if (!context.mCreativeMode) {
            if (context.mPlayerXpLevel < std::max(requiredLevel, consumeCost))
                return false;

            if (lapis == nullptr || !isEnchantingMaterial(*lapis) || lapis->mCount < consumeCost)
                return false;
        }

        ItemStack enchanted = *input;
        enchanted.mCount = 1;
        if (context.mCodecContext != nullptr && enchanted.mDefinition != nullptr
            && enchanted.mDefinition->getIdentifier() == "minecraft:book") {
            std::shared_ptr<ItemDefinition> enchantedBook = context.mCodecContext->getItemDefinitions().getDefinition(
                    "minecraft:enchanted_book");
            if (enchantedBook != nullptr)
                enchanted.mDefinition = std::move(enchantedBook);
        }
        ItemEnchantments::write(enchanted, enchantments);

        if (context.mObserveEnchant) {
            context.mEnchantInput = *input;
            context.mEnchantInput.mCount = 1;
            context.mEnchantOutput = enchanted;
            context.mEnchantRequiredLevel = requiredLevel;
            context.mEnchantCost = consumeCost;
        }
        if (context.mEnchantReplacement != nullptr)
            enchanted = *context.mEnchantReplacement;
        context.mCreatedOutput = std::move(enchanted);
        context.mCreatedOutputActive = true;
        context.mEnchantActive = true;
        context.mEnchantOptionId = action.mRecipeNetworkId;
        context.mEnchantMaterialRequired = context.mCreativeMode ? 0 : consumeCost;

        if (!context.mCreativeMode)
            context.mEnchantLevelsConsumed = consumeCost;

        return true;
    }

    const ItemStack *predictedResult(const ItemStackRequest &request) {
        for (const ItemStackRequestAction &action: request.mActions) {
            if (action.mType == ItemStackRequestActionType::CraftResultsDeprecated && !action.mResultItems.empty())
                return &action.mResultItems.front();
        }
        return nullptr;
    }

    bool craftGrindstone(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (!context.mGrindstoneOpen || context.mCraftRecipeSeen || context.mCreatedOutputActive
            || !context.mCreatedOutput.isAir() || context.mCodecContext == nullptr || action.mNumberOfRequestedCrafts != 1)
            return false;

        const ItemStack &input = inventory.getGrindstoneItem(0);
        const ItemStack &additional = inventory.getGrindstoneItem(1);
        GrindstoneResult result = GrindstoneRepair::createResult(
                input, additional, context.mCodecContext->getItemDefinitions().getDefinition("minecraft:book"));
        if (result.mItem.isAir() || action.mRepairCost != AnvilRepair::getRepairCost(result.mItem))
            return false;

        context.mCraftRecipeSeen = true;
        context.mGrindstoneActive = true;
        context.mGrindstoneOwed = {!input.isAir(), !additional.isAir()};
        context.mGrindstoneXpCost = result.mExperienceCost;
        context.mCreatedOutput = std::move(result.mItem);
        context.mCreatedOutputActive = true;
        return true;
    }

    // the anvil sends its typed name as a filter string and leaves crafting to the server: the result is
    // recomputed from the input and material slots
    bool craftAnvil(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCreatedOutputActive || !context.mAnvilOpen || context.mRequest == nullptr)
            return false;
        context.mCraftRecipeSeen = true;

        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::AnvilInput, 0);
        const ItemStack *material = inventory.resolveSlot(ContainerSlotType::AnvilMaterial, 0);
        if (input == nullptr || material == nullptr || input->isAir())
            return false;

        const std::vector<std::string> &names = context.mRequest->mFilterStrings;
        const std::string *name = nullptr;
        if (action.mFilteredStringIndex >= 0 && (size_t) action.mFilteredStringIndex < names.size())
            name = &names[(size_t) action.mFilteredStringIndex];

        // an unnamed item shows its localized name in the text box, never the server's name for it: the client's
        // predicted result tells whether a new name was typed
        const ItemStack *predicted = predictedResult(*context.mRequest);
        if (name != nullptr && !name->empty() && !AnvilRepair::hasCustomName(*input) && predicted != nullptr
            && !AnvilRepair::hasCustomName(*predicted))
            name = nullptr;

        if (name != nullptr && !AnvilRepair::isTypedName(*name))
            return false;

        std::shared_ptr<ItemDefinition> enchantedBook;
        if (context.mCodecContext != nullptr)
            enchantedBook = context.mCodecContext->getItemDefinitions().getDefinition("minecraft:enchanted_book");

        AnvilResult result = AnvilRepair::createResult(*input, *material, name, context.mCreativeMode, enchantedBook);
        if (result.mResult.isAir())
            return false;

        if (!context.mCreativeMode && !context.mObserveAnvil && context.mPlayerXpLevel < result.mCost)
            return false;

        context.mCreatedOutput = std::move(result.mResult);
        context.mCreatedOutputActive = true;
        context.mAnvilActive = true;
        context.mAnvilInputRequired = input->mCount;
        context.mAnvilMaterialRequired = std::min(result.mMaterialCost, material->isAir() ? 0 : material->mCount);
        if (!context.mCreativeMode)
            context.mAnvilLevelsConsumed = result.mCost;
        return true;
    }

    // the table sends the typed name like the anvil and leaves the result to the server
    bool craftCartography(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCartographyMaps == nullptr || context.mRequest == nullptr)
            return false;
        context.mCraftRecipeSeen = true;

        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::CartographyInput, 0);
        const ItemStack *additional = inventory.resolveSlot(ContainerSlotType::CartographyAdditional, 0);
        if (input == nullptr || additional == nullptr || input->isAir())
            return false;

        const std::vector<std::string> &names = context.mRequest->mFilterStrings;
        const std::string *name = nullptr;
        if (action.mType == ItemStackRequestActionType::CraftRecipeOptional && action.mFilteredStringIndex >= 0
            && (size_t) action.mFilteredStringIndex < names.size())
            name = &names[(size_t) action.mFilteredStringIndex];

        const ItemStack *predicted = predictedResult(*context.mRequest);
        if (name != nullptr && !name->empty() && !AnvilRepair::hasCustomName(*input) && predicted != nullptr
            && !AnvilRepair::hasCustomName(*predicted))
            name = nullptr;

        if (name != nullptr && !AnvilRepair::isTypedName(*name))
            return false;

        CartographyResult result = CartographyRecipes::createResult(*input, *additional, name,
                                                                    *context.mCartographyMaps);
        if (result.mResult.isAir())
            return false;

        context.mCreatedOutput = std::move(result.mResult);
        context.mCreatedOutputActive = true;
        context.mCartographyActive = true;
        context.mCartographyInputRequired = result.mInputCost;
        context.mCartographyAdditionalRequired = result.mAdditionalCost;
        context.mCartographyLock = result.mLock;
        context.mCartographyExpansion = result.mExpansion;
        return true;
    }

    // the offer must be wanted in what is consumed; either wanted slot may hold either item
    bool consumeTradeItem(RequestContext &context, ContainerSlotType container, const ItemStack &item, int count) {
        if (!isTradeSlot(container) && !(context.mTradeAuto && isInventorySlot(container)))
            return false;

        for (size_t index = 0; index < context.mTradeWanted.size(); ++index) {
            const ItemStack &wanted = context.mTradeWanted[index];
            if (wanted.isAir() || wanted.mDefinition->getIdentifier() != item.mDefinition->getIdentifier()
                || wanted.mDamage != item.mDamage || (wanted.mTag.isCompound() && !wanted.mTag.isEmpty() && !(wanted.mTag == item.mTag))
                || context.mTradeConsumed[index] + count > context.mTradeRequired[index])
                continue;
            context.mTradeConsumed[index] += count;
            return true;
        }
        return false;
    }

    // the client names the offer by its net id and the number of trades; the game checks only that it is in stock;
    // an automatic trade is always one
    bool craftTrade(RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen)
            return false;
        context.mCraftRecipeSeen = true;

        const int32_t index = context.mTradeOffers->indexOfNetId(action.mRecipeNetworkId);
        if (index < 0)
            return false;
        const MerchantOffer &offer = context.mTradeOffers->mOffers[(size_t) index];
        const bool automatic = action.mType == ItemStackRequestActionType::CraftRecipeAuto;
        const int crafts = automatic ? 1 : action.mNumberOfRequestedCrafts;
        if (offer.isOutOfStock() || crafts <= 0 || offer.mSell.isAir() || offer.mBuyA.isAir())
            return false;
        // the client knows the net id of every offer and names its own number of trades: neither a tier the
        // trader has not reached nor more trades than the stock holds
        if (offer.mTier > context.mTradeOffers->mUnlockedTier
            || (offer.mMaxUses >= 0 && crafts > offer.mMaxUses - offer.mUses))
            return false;

        ItemStack output = offer.mSell;
        output.mCount *= crafts;
        output.mUsingNetId = false;
        output.mNetId = 0;
        context.mCreatedOutput = std::move(output);
        context.mCreatedOutputActive = true;

        context.mTradeActive = true;
        context.mTradeAuto = automatic;
        context.mTrade.mOfferIndex = index;
        context.mTrade.mCrafts = crafts;
        context.mTradeWanted[0] = offer.mBuyA;
        context.mTradeRequired[0] = offer.mBuyA.mCount * crafts;
        context.mTradeWanted[1] = offer.mBuyB;
        context.mTradeRequired[1] = offer.mBuyB.isAir() ? 0 : offer.mBuyB.mCount * crafts;
        return true;
    }

    bool matchesSmithingIngredient(const ItemStack &item, const RecipeIngredientEntry &ingredient) {
        if (item.isAir() || !ingredient.mHasItem)
            return false;
        const std::string &identifier = item.mDefinition->getIdentifier();
        if (ingredient.mType == RecipeIngredientType::Name)
            return identifier == ingredient.mItemId;
        const auto &tags = CraftingRecipeTable::getItemTags(identifier);
        return ingredient.mType == RecipeIngredientType::ItemTag
               && std::find(tags.begin(), tags.end(), ingredient.mItemTag) != tags.end();
    }

    bool applyArmorTrim(ItemStack &output, const ItemStack &addition, const ItemStack &patternItem) {
        static const TrimDataPacket trims = ArmorTrims::getPacket();
        const auto pattern = std::find_if(trims.mPatterns.begin(), trims.mPatterns.end(), [&](const auto &entry) {
            return entry.mItemName == patternItem.mDefinition->getIdentifier();
        });
        const auto material = std::find_if(trims.mMaterials.begin(), trims.mMaterials.end(), [&](const auto &entry) {
            return entry.mItemName == addition.mDefinition->getIdentifier();
        });
        if (pattern == trims.mPatterns.end() || material == trims.mMaterials.end())
            return false;
        const Tag *previous = output.mTag.isCompound() ? output.mTag.get("Trim") : nullptr;
        if (previous != nullptr && previous->isCompound() && previous->getString("Pattern") == pattern->mPatternId
            && previous->getString("Material") == material->mMaterialId)
            return false;

        Tag trim = Tag::ofCompound();
        trim.putString("Pattern", pattern->mPatternId);
        trim.putString("Material", material->mMaterialId);
        if (!output.mTag.isCompound())
            output.mTag = Tag::ofCompound();
        output.mTag.put("Trim", std::move(trim));
        return true;
    }

    bool craftSmithing(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCodecContext == nullptr || action.mNumberOfRequestedCrafts > 1)
            return false;
        context.mCraftRecipeSeen = true;

        const ItemStack &base = inventory.getSmithingItem(0);
        const ItemStack &addition = inventory.getSmithingItem(1);
        const ItemStack &pattern = inventory.getSmithingItem(2);
        for (const bool trim: {false, true}) {
            const auto &recipes = trim ? context.mSmithingRecipes->mSmithingTrimRecipes
                                       : context.mSmithingRecipes->mSmithingTransformRecipes;
            for (const SmithingRecipeEntry &recipe: recipes) {
                if (recipe.mRecipeNetId != action.mRecipeNetworkId)
                    continue;
                if (!CraftingRecipeTable::isKnownBy(recipe.mRecipeId, context.mClientProtocol)
                    || !matchesSmithingIngredient(base, recipe.mInput)
                    || !matchesSmithingIngredient(addition, recipe.mAddition)
                    || !matchesSmithingIngredient(pattern, recipe.mTemplate))
                    return false;

                ItemStack output = base;
                output.mCount = 1;
                output.mUsingNetId = false;
                output.mNetId = 0;
                if (trim) {
                    if (!applyArmorTrim(output, addition, pattern))
                        return false;
                } else {
                    output.mDefinition = context.mCodecContext->getItemDefinitions().getDefinition(
                            recipe.mOutput.mRuntimeId);
                    if (output.mDefinition == nullptr)
                        return false;
                }

                context.mCraftedRecipeOutput = output;
                context.mCraftedRecipe = true;
                context.mCreatedOutput = std::move(output);
                context.mCreatedOutputActive = true;
                context.mSmithingActive = true;
                return true;
            }
        }
        return false;
    }

    // the client only names the recipe: it must exist and take the item in the input slot
    bool craftStonecutter(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || context.mCodecContext == nullptr)
            return false;
        context.mCraftRecipeSeen = true;

        const auto found = context.mStonecutterRecipes->find(action.mRecipeNetworkId);
        if (found == context.mStonecutterRecipes->end()
            || found->second >= CraftingRecipeTable::getStonecutterRecipeCount())
            return false;

        const StonecutterRecipeData &recipe = CraftingRecipeTable::getStonecutterRecipes()[found->second];
        const ItemStack *input = inventory.resolveSlot(ContainerSlotType::StonecutterInput,
                                                       PlayerInventory::STONECUTTER_INPUT_NETWORK_SLOT);
        if (input == nullptr || !StonecutterRecipes::matchesInput(recipe, *input))
            return false;

        const int repetitions = action.mNumberOfRequestedCrafts <= 0 ? 1 : action.mNumberOfRequestedCrafts;
        if (repetitions > input->mCount)
            return false;

        ItemStack output = StonecutterRecipes::createOutput(recipe, *context.mCodecContext);
        if (output.isAir())
            return false;

        output.mCount *= repetitions;
        context.mCreatedOutput = std::move(output);
        context.mCreatedOutputActive = true;
        context.mStonecutterActive = true;
        context.mStonecutterInputRequired = repetitions;
        return true;
    }

    // the client names the pattern and how many banners; the game makes as many as both the banners and the
    // dyes allow, each the same as the screen's result
    bool craftLoom(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        if (context.mCraftRecipeSeen || !context.mLoomOpen || context.mCreatedOutputActive)
            return false;
        context.mCraftRecipeSeen = true;

        const BannerPatterns::Pattern *pattern = BannerPatterns::find(action.mPatternId);
        if (pattern == nullptr)
            return false;

        const ItemStack &banner = inventory.getLoomItem(0);
        const ItemStack &dye = inventory.getLoomItem(1);
        ItemStack output = BannerPatterns::loomResult(banner, dye, inventory.getLoomItem(2), *pattern);
        if (output.isAir())
            return false;

        const int crafts = action.mTimesCrafted <= 0 ? 1 : action.mTimesCrafted;
        if (crafts > banner.mCount || crafts > dye.mCount || crafts > PlayerInventory::getMaxStackSize(output))
            return false;

        output.mCount = crafts;
        context.mCreatedOutput = std::move(output);
        context.mCreatedOutputActive = true;
        context.mLoomActive = true;
        context.mLoomRequired = crafts;
        return true;
    }

    // summed by kind: one result item per kind and count, however the client split them
    ItemCounts countByKind(const std::vector<ItemStack> &items) {
        ItemCounts counts;
        for (const ItemStack &item: items) {
            if (!item.isAir() && item.mDefinition != nullptr && item.mCount > 0)
                counts[{item.mDefinition->getIdentifier(), item.mDamage}] += item.mCount;
        }
        return counts;
    }

    bool validateAutoCraft(RequestContext &context) {
        if (context.mAutoCraftIngredients.empty())
            return false;
        const size_t sourceIndex = (*context.mRecipeSourceIndices)[(size_t) context.mCraftRecipeId - 1];
        const int gridWidth = context.mCraftingGridWidth;
        std::vector<CraftingIngredientData> required;
        if (sourceIndex < CraftingRecipeTable::getRecipeCount()) {
            const CraftingRecipeData &recipe = CraftingRecipeTable::getRecipes()[sourceIndex];
            if (recipe.mWidth > gridWidth || recipe.mHeight > gridWidth
                || recipe.mIngredientCount > (uint32_t) CraftingGrid::getSize(gridWidth))
                return false;
            const CraftingIngredientData *ingredients = CraftingRecipeTable::getIngredients() + recipe.mIngredientOffset;
            required.assign(ingredients, ingredients + recipe.mIngredientCount);
            context.mCraftingMatch.mRecipe = &recipe;
        } else {
            const size_t customIndex = sourceIndex - CraftingRecipeTable::getRecipeCount();
            const auto &recipes = CustomContentRegistry::getInstance().getRecipes();
            if (customIndex >= recipes.size())
                return false;
            const CustomRecipe &recipe = recipes[customIndex];
            if (recipe.mWidth > gridWidth || recipe.mHeight > gridWidth
                || recipe.mInputs.size() > (size_t) CraftingGrid::getSize(gridWidth))
                return false;
            for (const CustomRecipeIngredient &ingredient: recipe.mInputs) {
                if (!ingredient.mEmpty)
                    required.push_back({ingredient.mItemId.c_str(), -1, ingredient.mCount});
            }
        }

        ItemCounts &consumed = context.mAutoCraftIngredients;
        // fixed variants get first pick when the same item is also required with any aux value
        for (const CraftingIngredientData &ingredient: required) {
            if (ingredient.mItemId == nullptr || ingredient.mAuxValue < 0)
                continue;
            const auto found = consumed.find({ingredient.mItemId, ingredient.mAuxValue});
            const int64_t count = (int64_t) ingredient.mCount * context.mCraftRepetitions;
            if (count <= 0 || found == consumed.end() || found->second < count)
                return false;
            found->second -= (int) count;
        }
        for (const CraftingIngredientData &ingredient: required) {
            if (ingredient.mItemId == nullptr || ingredient.mAuxValue >= 0)
                continue;
            int64_t remaining = (int64_t) ingredient.mCount * context.mCraftRepetitions;
            if (remaining <= 0)
                return false;
            for (auto &[key, count]: consumed) {
                if (key.first != ingredient.mItemId)
                    continue;
                const int used = (int) std::min<int64_t>(count, remaining);
                count -= used;
                remaining -= used;
            }
            if (remaining != 0)
                return false;
        }
        return std::all_of(consumed.begin(), consumed.end(), [](const auto &entry) { return entry.second == 0; });
    }

    bool handleAutoCraftAction(RequestContext &context, const ItemStackRequestAction &action) {
        switch (action.mType) {
            case ItemStackRequestActionType::CraftResultsDeprecated:
                if (context.mAutoCraftResultSeen || context.mCraftingActive || !context.mAutoCraftIngredients.empty()
                    || action.mTimesCrafted != context.mCraftRepetitions)
                    return false;
                context.mAutoCraftResultSeen = true;
                return true;
            case ItemStackRequestActionType::Create: {
                if (action.mSlot == 0) {
                    if (context.mAutoCraftPrimarySelected)
                        return false;
                    context.mAutoCraftPrimarySelected = true;
                    return true;
                }
                if (action.mSlot < 1 || (size_t) action.mSlot > context.mAutoCraftAdditionalOutputs.size()
                    || !context.mCreatedOutput.isAir())
                    return false;
                ItemStack &result = context.mAutoCraftAdditionalOutputs[(size_t) action.mSlot - 1];
                if (result.isAir())
                    return false;
                context.mCreatedOutput = std::move(result);
                result = ItemStack::air();
                return true;
            }
            case ItemStackRequestActionType::Consume:
                return !context.mCraftingActive;
            case ItemStackRequestActionType::Take:
            case ItemStackRequestActionType::Place:
                if (action.mSource.mContainerName.mContainer != ContainerSlotType::CreatedOutput
                    || (!isInventorySlot(action.mDestination.mContainerName.mContainer)
                        && action.mDestination.mContainerName.mContainer != ContainerSlotType::Cursor))
                    return false;
                context.mAutoCraftPrimarySelected = true;
                if (!context.mCraftingActive)
                    context.mCraftingActive = validateAutoCraft(context);
                return context.mCraftingActive;
            default:
                return false;
        }
    }

    // the chemistry screens never became server authoritative: the client names its results, and each table's
    // rule is checked here instead of a recipe id; other screens keep passing the action through
    bool craftChemistry(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        const ContainerType table = context.mChemistryTable;
        if (table != ContainerType::CompoundCreator && table != ContainerType::ElementConstructor
            && table != ContainerType::MaterialReducer)
            return true;
        if (context.mCraftRecipeSeen || context.mCreatedOutputActive || action.mResultItems.empty())
            return false;
        context.mCraftRecipeSeen = true;
        for (const ItemStack &result: action.mResultItems) {
            if (result.isAir() || result.mDefinition == nullptr || result.mCount <= 0
                || result.mCount > PlayerInventory::getMaxStackSize(result))
                return false;
        }

        std::vector<ItemStack> results;
        // the client's descriptor: only the kind and count are its to name, the item is made here; kept whole it
        // would carry the client's own block, tag and adventure lists into the inventory
        for (const ItemStack &described: action.mResultItems) {
            ItemStack result;
            result.mDefinition = described.mDefinition;
            if (context.mCodecContext != nullptr)
                result.mBlockDefinition = context.mCodecContext->getBlockDefinitions().getDefinition(
                        described.mDefinition->getIdentifier());
            result.mCount = described.mCount;
            result.mDamage = described.mDamage;
            results.push_back(std::move(result));
        }

        if (table == ContainerType::ElementConstructor) {
            // the unknown element only comes out of the material reducer; an element has no data value
            const std::string &identifier = results.front().mDefinition->getIdentifier();
            if (results.size() != 1 || results.front().mDamage != 0
                || ChemistryRecipes::elementNumber(identifier) <= 0)
                return false;
        } else if (table == ContainerType::CompoundCreator) {
            const ItemStack &result = results.front();
            if (results.size() != 1 || result.mCount != 1
                || result.mDefinition->getIdentifier() != ChemistryRecipes::COMPOUND)
                return false;
            // the grid holds the formula exactly, stack sizes included, and nothing else
            std::map<int32_t, int32_t> held;
            for (int index = 0; index < PlayerInventory::COMPOUND_CREATOR_SIZE; ++index) {
                const ItemStack &item = inventory.getCompoundCreatorItem(index);
                if (item.isAir())
                    continue;
                const int32_t element = item.mDefinition == nullptr
                                                ? -1
                                                : ChemistryRecipes::elementNumber(item.mDefinition->getIdentifier());
                if (element <= 0)
                    return false;
                held[element] += item.mCount;
            }
            const std::vector<ChemistryRecipes::Count> heldCounts(held.begin(), held.end());
            if (ChemistryRecipes::compoundFor(heldCounts) != result.mDamage)
                return false;
            context.mCompoundRequired = held;
        } else {
            const ItemStack &input = inventory.getMaterialReducerInput();
            const int crafts = action.mTimesCrafted <= 0 ? 1 : action.mTimesCrafted;
            const MaterialReductionData *reduction =
                    input.isAir() || input.mDefinition == nullptr
                            ? nullptr
                            : CraftingRecipeTable::findMaterialReduction(input.mDefinition->getIdentifier(),
                                                                         input.mDamage);
            if (reduction == nullptr || crafts > input.mCount)
                return false;
            std::map<std::pair<std::string, int32_t>, int32_t> expected;
            for (const MaterialReductionData::Output &output: reduction->mOutputs)
                expected[{output.mItemId, 0}] += output.mCount * crafts;
            if (countByKind(results) != expected)
                return false;
            context.mReducerRequired = crafts;
        }

        context.mCreatedOutput = std::move(results.front());
        context.mChemistryOutputs.assign(std::make_move_iterator(results.begin() + 1),
                                         std::make_move_iterator(results.end()));
        context.mCreatedOutputActive = true;
        context.mChemistryActive = true;
        return true;
    }

    // the lab table reacts with everything it holds and keeps nothing; the product comes out of the table once
    // the reaction plays
    bool combineLabTable(RequestContext &context, std::vector<TouchedSlot> &touched) {
        if (context.mChemistryTable != ContainerType::LabTable || context.mOpenContainer == nullptr
            || context.mLabTableCombine.mCombined)
            return false;

        static std::mt19937 random{std::random_device{}()};
        const ChemistryRecipes::Reaction reaction = ChemistryRecipes::react(context.mContainerSlots, random);
        if (reaction.mType == LabTableReactionType::None)
            return false;

        FullContainerName name;
        name.mContainer = ContainerSlotType::LabTableInput;
        for (size_t slot = 0; slot < context.mContainerSlots.size(); ++slot) {
            if (context.mContainerSlots[slot].isAir())
                continue;
            context.mContainerSlots[slot] = ItemStack::air();
            markTouched(touched, name, (int) slot);
        }
        context.mLabTableCombine = {true, reaction};
        return true;
    }

    struct MultiCraft {
        ItemStack mResult = ItemStack::air();
        std::vector<int32_t> mRequiredBySlot;
    };

    // the grid decides the result, as the client only names the recipe
    using GridSolver = std::function<bool(const std::vector<ItemStack> &, MultiCraft &)>;

    void captureCraftInputs(RequestContext &context, const std::vector<ItemStack> &grid,
                            const std::vector<int32_t> &required, int repetitions) {
        if (!context.mObserveCraft)
            return;
        context.mCraftRepetitions = repetitions;
        for (size_t slot = 0; slot < required.size(); ++slot) {
            if (required[slot] <= 0)
                continue;
            ItemStack ingredient = grid[slot];
            context.mCraftSlots.emplace_back((int32_t) slot, required[slot] / repetitions);
            ingredient.mCount = required[slot];
            context.mCraftInputs.push_back(std::move(ingredient));
        }
    }

    bool craftFromGrid(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                       bool repeatable, const GridSolver &solve) {
        const int repetitions = action.mNumberOfRequestedCrafts <= 0 ? 1 : action.mNumberOfRequestedCrafts;
        if (repetitions > 1 && !repeatable)
            return false;
        bool tableHasItems = false;
        for (const ItemStack &item: inventory.getCraftingTableContents()) {
            if (!item.isAir()) {
                tableHasItems = true;
                break;
            }
        }
        if (tableHasItems && !context.mCraftingTableOpen)
            return false;

        const int gridWidth = tableHasItems ? 3 : 2;
        const std::vector<ItemStack> &grid = tableHasItems ? inventory.getCraftingTableContents()
                                                           : inventory.getCraftingContents();
        MultiCraft craft;
        if (!solve(grid, craft))
            return false;

        std::vector<int32_t> required = craft.mRequiredBySlot;
        for (size_t slot = 0; slot < required.size(); ++slot) {
            required[slot] *= repetitions;
            if (required[slot] > 0 && grid[slot].mCount < required[slot])
                return false;
        }
        if (craft.mResult.mCount * repetitions > PlayerInventory::getMaxStackSize(craft.mResult))
            return false;

        context.mCreatedOutput = craft.mResult;
        context.mCreatedOutput.mCount = craft.mResult.mCount * repetitions;
        context.mCreatedOutputActive = true;
        captureCraftInputs(context, grid, required, repetitions);
        context.mCraftRecipeId = action.mRecipeNetworkId;
        context.mCraftingMatch = CraftingRecipeMatch{nullptr, craft.mRequiredBySlot};
        context.mCraftingRequired = std::move(required);
        context.mCraftingConsumed.assign(context.mCraftingRequired.size(), 0);
        context.mCraftingGridWidth = gridWidth;
        context.mCraftingActive = true;
        context.mCraftedRecipeOutput = craft.mResult;
        context.mCraftedRecipe = true;
        return true;
    }

    bool craftBannerRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        const BannerRecipes::Kind kind = BannerRecipes::kindOf(action.mRecipeNetworkId);
        const GridSolver solve = [&](const std::vector<ItemStack> &grid, MultiCraft &out) {
            BannerRecipes::Craft craft;
            if (!BannerRecipes::craft(kind, grid, craft))
                return false;
            out.mResult = std::move(craft.mResult);
            out.mRequiredBySlot = std::move(craft.mRequiredBySlot);
            return true;
        };
        return craftFromGrid(inventory, context, action, true, solve);
    }

    // results with their own map or a single source item are made one at a time
    bool craftGridRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action) {
        const GridRecipes::Kind kind = GridRecipes::kindOf(action.mRecipeNetworkId);
        if (context.mCodecContext == nullptr)
            return false;
        const PacketCodecContext &codec = *context.mCodecContext;
        const GridRecipes::Make make = [&codec](const std::string &identifier, int32_t count) {
            ItemStack stack;
            stack.mDefinition = codec.getItemDefinitions().getDefinition(identifier);
            if (stack.mDefinition == nullptr)
                return ItemStack::air();
            stack.mBlockDefinition = codec.getBlockDefinitions().getDefinition(identifier);
            stack.mCount = count;
            return stack;
        };
        const bool repeatable = kind == GridRecipes::Kind::Firework || kind == GridRecipes::Kind::DecoratedPot;
        return craftFromGrid(inventory, context, action, repeatable,
                             [&](const std::vector<ItemStack> &grid, MultiCraft &out) {
                                 GridRecipes::Craft craft;
                                 if (!GridRecipes::craft(kind, grid, make, context.mCraftingMaps, craft))
                                     return false;
                                 out.mResult = std::move(craft.mResult);
                                 out.mRequiredBySlot = std::move(craft.mRequiredBySlot);
                                 context.mCartographyExpansion = craft.mExpansion;
                                 return true;
                             });
    }

    bool craftRecipe(PlayerInventory &inventory, RequestContext &context, const ItemStackRequestAction &action,
                     std::vector<TouchedSlot> &touched) {
        if (context.mCraftRecipeSeen) {
            return false;
        }
        context.mCraftRecipeSeen = true;

        if (action.mRecipeNetworkId >= EnchantmentHelper::RECIPE_ID_BASE) {
            return craftEnchant(inventory, context, action, touched);
        }

        if (BannerRecipes::kindOf(action.mRecipeNetworkId) != BannerRecipes::Kind::None)
            return craftBannerRecipe(inventory, context, action);
        if (GridRecipes::kindOf(action.mRecipeNetworkId) != GridRecipes::Kind::None)
            return craftGridRecipe(inventory, context, action);

        if (context.mRecipeOutputs == nullptr) {
            return false;
        }

        const int32_t netId = action.mRecipeNetworkId;
        if (context.mRecipeSourceIndices == nullptr || netId <= 0 || (size_t) netId > context.mRecipeOutputs->size()
            || (size_t) netId > context.mRecipeSourceIndices->size()) {
            return false;
        }

        const ItemStack &output = (*context.mRecipeOutputs)[(size_t) netId - 1];
        if (output.isAir()) {
            return false;
        }

        const int repetitions = action.mNumberOfRequestedCrafts <= 0 ? 1 : action.mNumberOfRequestedCrafts;
        if (repetitions > 256) {
            return false;
        }

        if (action.mType == ItemStackRequestActionType::CraftRecipeAuto
            && std::any_of(context.mRequest->mActions.begin(), context.mRequest->mActions.end(),
                           [](const ItemStackRequestAction &entry) {
                               return entry.mType == ItemStackRequestActionType::Consume
                                      && isInventorySlot(entry.mSource.mContainerName.mContainer);
                           })) {
            if (output.mCount <= 0 || output.mCount > std::numeric_limits<int>::max() / 256)
                return false;
            context.mAutoCraft = true;
            context.mCraftingGridWidth = context.mCraftingTableOpen ? CraftingGrid::TABLE_WIDTH
                                                                   : CraftingGrid::SMALL_WIDTH;
            context.mCraftRepetitions = repetitions;
            context.mCraftRecipeId = netId;
            context.mCraftedRecipeOutput = output;
            context.mCraftedRecipe = true;
            context.mCreatedOutput = output;
            context.mCreatedOutput.mCount *= repetitions;
            context.mCreatedOutputActive = true;
            const size_t sourceIndex = (*context.mRecipeSourceIndices)[(size_t) netId - 1];
            if (sourceIndex < CraftingRecipeTable::getRecipeCount()) {
                const CraftingRecipeData &recipe = CraftingRecipeTable::getRecipes()[sourceIndex];
                if (recipe.mKeepsData)
                    context.mKeptIngredient = CraftingRecipeTable::getIngredients()[recipe.mIngredientOffset].mItemId;
                const CraftingOutputData *results = CraftingRecipeTable::getOutputs() + recipe.mOutputOffset;
                for (uint32_t index = 1; index < recipe.mOutputCount; ++index) {
                    if (context.mCodecContext == nullptr || results[index].mCount <= 0
                        || results[index].mCount > std::numeric_limits<int>::max() / repetitions)
                        return false;
                    const CraftingOutputData &result = results[index];
                    ItemStack stack;
                    stack.mDefinition = context.mCodecContext->getItemDefinitions().getDefinition(result.mItemId);
                    if (stack.mDefinition == nullptr)
                        return false;
                    stack.mBlockDefinition = context.mCodecContext->getBlockDefinitions().getDefinition(result.mItemId);
                    stack.mCount = result.mCount * repetitions;
                    stack.mDamage = result.mDamage;
                    stack.mTag = result.mTag;
                    context.mAutoCraftAdditionalOutputs.push_back(std::move(stack));
                }
            }
            return true;
        }

        bool tableHasItems = false;
        for (const ItemStack &item: inventory.getCraftingTableContents()) {
            if (!item.isAir()) {
                tableHasItems = true;
                break;
            }
        }

        if (tableHasItems && !context.mCraftingTableOpen) {
            return false;
        }

        // the request doesn't say which grid: any item left in the 3x3 table grid means the table
        const int gridWidth = tableHasItems ? 3 : 2;
        const std::vector<ItemStack> &grid = tableHasItems ? inventory.getCraftingTableContents()
                                                           : inventory.getCraftingContents();
        CraftingRecipeMatch match;
        if (!CraftingManager::matchNetworkRecipe(grid, gridWidth, netId, *context.mRecipeOutputs,
                                                 *context.mRecipeSourceIndices, match)) {
            return false;
        }

        std::vector<int32_t> required = match.mRequiredBySlot;
        for (int32_t &count: required) {
            count *= repetitions;
        }
        for (size_t slot = 0; slot < required.size(); ++slot) {
            if (required[slot] > 0 && grid[slot].mCount < required[slot]) {
                return false;
            }
        }

        context.mCreatedOutput = output;
        context.mCreatedOutput.mCount = output.mCount * repetitions;
        context.mCreatedOutputActive = true;
        captureCraftInputs(context, grid, required, repetitions);
        context.mCraftRecipeId = netId;
        const ItemStack *kept = CraftingManager::findKeptItem(grid, match.mRecipe);
        context.mCraftingMatch = std::move(match);
        context.mCraftingRequired = std::move(required);
        context.mCraftingConsumed.assign(context.mCraftingRequired.size(), 0);
        context.mCraftingGridWidth = gridWidth;
        context.mCraftingActive = true;
        // the recipe output as declared, not multiplied by the requested craft count
        context.mCraftedRecipeOutput = output;
        context.mCraftedRecipe = true;
        if (kept != nullptr)
            keepItemData(context, *kept, repetitions);
        return true;
    }

    void keepItemData(RequestContext &context, const ItemStack &ingredient, int count) {
        if (context.mKeptData.empty()) {
            context.mCreatedOutput.mTag = ingredient.mTag;
            context.mCraftedRecipeOutput.mTag = ingredient.mTag;
        }
        context.mKeptData.insert(context.mKeptData.end(), (size_t) count, ingredient.mTag);
        context.mResultKeepsData = context.mResultKeepsData || ingredient.mTag.isCompound();
    }
}
