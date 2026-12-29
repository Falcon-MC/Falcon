#pragma once

#include "Core/NBT/Tag.h"
#include "Protocol/Types/CraftingRecipeEntry.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct SmithingRecipeEntry;

struct CraftingIngredientData {
    const char *mItemId;
    int32_t mAuxValue;
    int32_t mCount;
};

struct CraftingOutputData {
    const char *mItemId;
    int32_t mCount;
    int32_t mDamage;
    Tag mTag;
};

struct CraftingRecipeData {
    const char *mRecipeId;
    int32_t mWidth;
    int32_t mHeight;
    uint32_t mIngredientOffset;
    uint32_t mIngredientCount;
    uint32_t mOutputOffset;
    uint32_t mOutputCount;
    const char *mUuid;
    int32_t mPriority;
    // a chemistry recipe: crafted only in worlds with the Education Edition toggle on
    bool mChemistry;
    // the result keeps the data of the first ingredient: a dyed shulker box still holds its items
    bool mKeepsData = false;
};

struct FurnaceRecipeData {
    const char *mRecipeId;
    const char *mBlockName;
    const char *mInputItemId;
    int32_t mInputAuxValue;
    int32_t mInputCount;
    const char *mOutputItemId;
    int32_t mOutputCount;
    int32_t mPriority;
};

struct StonecutterRecipeData {
    const char *mRecipeId;
    const char *mUuid;
    const char *mInputItemId;
    int32_t mInputAuxValue;
    const char *mOutputItemId;
    int32_t mOutputCount;
    int32_t mPriority;
};

struct BrewingMixData {
    const char *mInputId;
    int32_t mInputMeta;
    const char *mReagentId;
    int32_t mReagentMeta;
    const char *mOutputId;
    int32_t mOutputMeta;
    // brewed only in a world with Education Edition features: the medicine
    bool mEducation;
};

// what the material reducer breaks an item into, as the game's recipe data gives it with Education features on
struct MaterialReductionData {
    struct Output {
        const char *mItemId;
        int32_t mCount;
    };

    const char *mInputId;
    int32_t mInputMeta;
    std::vector<Output> mOutputs;
};

// what puts a recipe in a player's recipe book, as the game's recipe data gives it
struct RecipeUnlockRequirement {
    enum class Context : int32_t { None = 0, AlwaysUnlocked = 1, PlayerInWater = 2, PlayerHasManyItems = 3 };

    Context mContext = Context::None;
    // any one of these, held in the inventory, unlocks it
    std::vector<RecipeIngredientEntry> mItems;

    // the others have no place in the recipe book
    bool isUnlockable() const {
        return mContext != Context::None || !mItems.empty();
    }
};

class CraftingRecipeTable {
public:
    static const CraftingRecipeData *getRecipes();
    static size_t getRecipeCount();
    static const CraftingIngredientData *getIngredients();
    static const CraftingOutputData *getOutputs();

    static const FurnaceRecipeData *getFurnaceRecipes();
    static size_t getFurnaceRecipeCount();

    static const std::vector<SmithingRecipeEntry> &getSmithingRecipes(bool trim);

    static const StonecutterRecipeData *getStonecutterRecipes();
    static size_t getStonecutterRecipeCount();

    static const FurnaceRecipeData *findCampfireRecipe(const std::string &inputId, int32_t inputMeta, bool soul);

    // `education`: the world has Education Edition features, its medicine mixes brew too
    static const BrewingMixData *findBrewingMix(const std::string &inputId, int32_t inputMeta,
                                                const std::string &reagentId, int32_t reagentMeta, bool education);

    static bool isBrewingReagent(const std::string &reagentId, int32_t reagentMeta);

    static const std::vector<MaterialReductionData> &getMaterialReductions();

    // null when the material reducer takes nothing of the kind
    static const MaterialReductionData *findMaterialReduction(const std::string &inputId, int32_t inputMeta);

    static const std::vector<std::string> &getItemTags(const std::string &identifier);

    // ingredient variants of one recipe share its answer
    static bool isKnownBy(const std::string &recipeId, int32_t protocol);

    // the variants of one recipe share its requirement; null for a recipe without one
    static const RecipeUnlockRequirement *getUnlockRequirement(const std::string &recipeId);

    // the recipe a variant id belongs to
    static std::string baseRecipeId(const std::string &recipeId);
};
