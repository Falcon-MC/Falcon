#pragma once

#include "World/Actor/Projectile/ProjectileComponent.h"
#include "World/Level/Block/BlockPlacementFilter.h"
#include "World/Actor/ActorPropertySchema.h"
#include "Core/NBT/Tag.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Item/ItemTypes.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class BehaviorPackManager;
class BlockState;
class ItemDefinitionRegistry;
class BlockDefinitionRegistry;
namespace json {
    struct Value;
}

// one minecraft:repairable repair_items entry: repairing items and repair_amount (Molang or number)
struct CustomRepairEntry {
    std::vector<std::string> mItems;
    std::string mAmount;
};

// one minecraft:shooter ammunition entry; the flags default to false as in the game
struct CustomAmmunition {
    std::string mItem;
    bool mUseOffhand = false;
    bool mSearchInventory = false;
    bool mUseInCreative = false;
};

// a custom component bound in the JSON; params is its JSON text, empty in the 1.x list form
struct CustomComponentUse {
    std::string mName;
    std::string mParams;
};

// a minecraft:digger destroy_speeds entry: a block name, a tag expression or both
struct CustomDiggerSpeed {
    std::string mBlock;
    std::string mTags;
    int32_t mSpeed = 0;
    Tag mStates = Tag::ofCompound();
};

struct CustomEntityPlacerFilter {
    bool mAnyBlock = true;
    std::vector<BlockPlacementFilter::Match> mBlocks;
    std::vector<std::string> mTagExpressions;

    bool matches(const BlockState &block) const;
};

struct CustomItemDefinition {
    std::string mIdentifier;
    std::string mDisplayName;
    std::string mIcon;
    std::string mCreativeCategory = "items";
    std::string mCreativeGroup;
    int32_t mMaxStackSize = 64;
    bool mIsFood = false;
    int32_t mCooldownTicks = 0;
    std::string mCooldownCategory;
    std::string mCooldownType = "use";
    float mCooldownDuration = 0.0f;
    int32_t mNutrition = 0;
    float mSaturationModifier = 0.6f;
    bool mCanAlwaysEat = false;
    std::string mUsingConvertsTo;
    bool mSilentFood = false;
    int32_t mMaxDurability = 0;
    bool mHandEquipped = false;
    // minecraft:enchantable: slot lowercased as the game looks it up
    bool mHasEnchantable = false;
    std::string mEnchantableSlot = "none";
    int32_t mEnchantableValue = 0;
    // minecraft:damage: attack damage on top of the empty hand's
    int32_t mDamage = 0;
    std::vector<std::string> mTags;
    // the defaults of an item that declares none of these
    bool mAllowOffHand = false;
    bool mCanDestroyInCreative = true;
    bool mGlint = false;
    bool mLiquidClipped = false;
    bool mShouldDespawn = true;
    bool mStackedByData = false;
    bool mFireResistant = false;
    // minecraft:hover_text_color: empty when the item keeps the default name color
    std::string mHoverTextColor;
    // minecraft:dyeable: default_color as 0xRRGGBB, white when the JSON leaves it out
    bool mHasDyeable = false;
    uint32_t mDyeableDefaultColor = 0xFFFFFF;
    // minecraft:interact_button: true or false keeps the game's default text
    bool mHasInteractButton = false;
    std::string mInteractButtonText = "action.interact.use";
    // minecraft:entity_placer
    bool mHasEntityPlacer = false;
    std::string mPlacerEntity;
    std::string mPlacerSpawnEvent;
    bool mPlacerCanSetSpawner = false;
    CustomEntityPlacerFilter mEntityPlacerUseOn;
    CustomEntityPlacerFilter mEntityPlacerDispenseOn;
    // minecraft:throwable and minecraft:projectile: using the item throws the entity
    bool mHasThrowable = false;
    bool mThrowSwings = false;
    float mLaunchPowerScale = 1.0f;
    float mMaxLaunchPower = 1.0f;
    float mMinDrawDuration = 0.0f;
    float mMaxDrawDuration = 0.0f;
    bool mScalePowerByDraw = false;
    bool mHasProjectile = false;
    std::string mProjectileEntity;
    float mMinimumCriticalPower = 0.0f;
    // minecraft:shooter: max_draw_duration in seconds
    bool mHasShooter = false;
    std::vector<CustomAmmunition> mAmmunition;
    float mShooterMaxDrawDuration = 0.0f;
    bool mShooterScalePowerByDraw = false;
    bool mChargeOnDraw = false;
    // minecraft:block_placer: the block the item places, and the blocks it may be used on (any when empty)
    bool mHasBlockPlacer = false;
    std::string mPlacerBlock;
    std::vector<std::string> mPlacerUseOn;
    bool mPlacerReplacesBlockItem = false;
    bool mPlacerAligned = false;
    // minecraft:fuel: seconds of burning
    bool mHasFuel = false;
    float mFuelDuration = 0.0f;
    // minecraft:compostable: chance out of 100
    bool mHasCompostable = false;
    int32_t mCompostingChance = 0;
    // minecraft:use_modifiers: use_duration in seconds
    bool mHasUseModifiers = false;
    float mUseDuration = 0.0f;
    float mMovementModifier = 1.0f;
    bool mEmitVibrations = true;
    std::string mUseStartSound;
    std::string mStartUsing = "always";
    // minecraft:use_animation: empty when the item declares none
    std::string mUseAnimation;
    // minecraft:wearable: the slot name as declared, and its armor slot when it is one of the four
    bool mHasWearable = false;
    std::string mWearableSlotName;
    ArmorSlot mWearableSlot = ArmorSlot::None;
    int32_t mProtection = 0;
    bool mHidesPlayerLocation = false;
    // minecraft:damage_absorption: the cause names a worn item takes the hits of, "all" for every cause
    std::vector<std::string> mAbsorbableCauses;
    std::vector<CustomComponentUse> mCustomComponents;
    bool mHasDigger = false;
    bool mDiggerUseEfficiency = false;
    std::vector<CustomDiggerSpeed> mDiggerSpeeds;
    std::vector<CustomRepairEntry> mRepairItems;
    int32_t mNetworkId = 0;
};

// a description.states entry: its values in declaration order, the first is the default
struct CustomBlockStateValues {
    std::string mName;
    std::vector<Tag> mValues;
};

// a permutations[] entry: its Molang condition and the custom components it adds
struct CustomBlockPermutation {
    std::string mCondition;
    std::vector<CustomComponentUse> mCustomComponents;
    // its components as declared, overlaid on the block's when sent to the client
    std::string mComponents;
};

struct CustomBlockBox {
    bool mEnabled = true;
    float mOrigin[3] = {-8.0f, 0.0f, -8.0f};
    float mSize[3] = {16.0f, 16.0f, 16.0f};
    // a named voxel shape in place of the box; its boxes replace origin and size
    std::string mVoxelShape;
};

// minecraft:transformation: scaled, then turned, then moved, around the center of the block; in blocks
struct CustomBlockTransformation {
    bool mDeclared = false;
    float mTranslation[3] = {0.0f, 0.0f, 0.0f};
    float mScale[3] = {1.0f, 1.0f, 1.0f};
    // from the center
    float mScalePivot[3] = {0.0f, 0.0f, 0.0f};
    // quarter turns, 0 to 3
    int32_t mRotation[3] = {0, 0, 0};
    float mRotationPivot[3] = {0.0f, 0.0f, 0.0f};
};

// an item_specific_speeds entry of minecraft:destructible_by_mining: the hardness the client uses while the player
// holds a matching item, by name or tag expression
struct CustomBlockItemSpeed {
    std::string mItemName;
    std::string mItemTag;
    float mDestroySpeed = 0.0f;
    std::string mTagExpression = {};
};

// what the server itself reads of a block, which a permutation may change
struct CustomBlockTraits {
    CustomBlockBox mCollision;
    CustomBlockTransformation mTransformation;
    int32_t mLightEmission = 0;
    int32_t mLightDampening = 15;
    float mDestroyTime = 0.5f;
    bool mHasDestroyTime = false;
    std::vector<CustomBlockItemSpeed> mItemSpeeds;

    float hardnessFor(const std::string &heldItem) const;
};

// a minecraft:material_instances entry: "*", a face, or a name the geometry's faces ask for
struct CustomBlockMaterial {
    std::string mName = "*";
    std::string mTexture;
    std::string mRenderMethod = "opaque";
    std::string mTintMethod = "none";
    // an exponent: 0 without ambient occlusion
    float mAmbientOcclusion = 1.0f;
    bool mFaceDimming = true;
    bool mIsotropic = false;
};

struct CustomBlockDefinition : CustomBlockTraits {
    // the traits of one state of the block, by the state's hash
    const CustomBlockTraits &traitsOf(int32_t stateHash) const {
        const auto found = mStateTraits.find(stateHash);
        return found == mStateTraits.end() ? *this : found->second;
    }

    std::string mIdentifier;
    std::string mDisplayName;
    // the texture of every face while there is no material
    std::string mTexture;
    std::vector<CustomBlockMaterial> mMaterials;
    // a face to the name of the material it borrows
    std::vector<std::pair<std::string, std::string>> mMaterialMappings;
    std::string mGeometry = "minecraft:geometry.full_block";
    std::string mMenuCategory = "construction";
    std::string mCreativeGroup;
    int32_t mNetworkHash = 0;
    int32_t mVanillaBlockId = 0;
    float mExplosionResistance = 1.0f;
    float mFriction = 0.4f;
    bool mHasExplosionResistance = false;
    bool mHasFriction = false;
    CustomBlockBox mSelection;
    // format 1.26.70 or later under the Voxel Shapes experiment: minecraft:collision_box may name a voxel shape
    bool mVoxelShapeCollision = false;
    BlockPlacementFilter mPlacementFilter;
    std::vector<CustomComponentUse> mCustomComponents;
    std::vector<CustomBlockStateValues> mStates;
    std::vector<CustomBlockPermutation> mPermutations;
    // empty while no permutation changes a trait
    std::unordered_map<int32_t, CustomBlockTraits> mStateTraits;
    bool mHasTick = false;
    bool mTickLooping = true;
    int32_t mTickMin = 10;
    int32_t mTickMax = 10;
    bool mRedstoneConsumer = false;
    int32_t mRedstoneMinPower = 0;
    bool mJukeboxPlaylistSource = false;
    bool mEntityFallOn = false;
    float mMinFallDistance = 0.0f;
    // minecraft:instrument_sound: up and down faces to a note sound
    bool mInstrumentSound = false;
    std::vector<std::pair<std::string, std::string>> mInstrumentSounds;
    // minecraft:neighbor_change: one bit a face (down 0 ... east 5)
    uint8_t mNeighborDirections = 0;
    // minecraft:vibration_properties, both optional and false by default
    bool mCanDampenVibrations = false;
    bool mCanOccludeVibrations = false;
    // minecraft:climbable: climbing where the feet are, and a sneaking player holding still there
    bool mCanClimb = false;
    bool mCanHoldPositionWhileSneaking = false;
    // minecraft:block_entity: the block keeps a data-driven block actor
    bool mBlockEntity = false;
    // its dynamic_properties: scripts may add dynamic properties to the block
    bool mDynamicProperties = false;
    // its entity_storage: the block actor keeps entities for scripts
    bool mEntityStorage = false;
    // its container: slot_count slots, 0 without one, and an optional title
    int32_t mContainerSlots = 0;
    std::optional<std::string> mContainerTitle;
};

struct CustomActorDefinition {
    std::string mIdentifier;
    std::string mRuntimeIdentifier;
    bool mIsSummonable = true;
    bool mIsSpawnable = false;
    bool mIsExperimental = false;
    bool mIsProjectile = false;
    bool mHasProjectileComponent = false;
    ProjectileComponent mProjectileComponent;
    float mCollisionWidth = 0.6f;
    float mCollisionHeight = 1.8f;
    std::vector<std::string> mTypeFamilies;
    std::vector<ActorPropertyDescription> mProperties;

    const ActorPropertyDescription *findProperty(const std::string &name) const;
};

struct CustomRecipeIngredient {
    std::string mItemId;
    int32_t mCount = 1;
    bool mEmpty = false;
};

struct CustomRecipe {
    std::string mIdentifier;
    bool mShaped = false;
    int32_t mWidth = 0;
    int32_t mHeight = 0;
    std::vector<CustomRecipeIngredient> mInputs;
    std::string mResultItem;
    int32_t mResultCount = 1;
};

class CustomContentRegistry {
public:
    void load(const BehaviorPackManager &packs, ItemDefinitionRegistry &items, BlockDefinitionRegistry &blocks);

    const std::vector<BlockPropertyData> &getBlockProperties() const {
        return mBlockProperties;
    }

    const std::vector<CustomItemDefinition> &getItems() const {
        return mItems;
    }

    const std::vector<CustomBlockDefinition> &getBlocks() const {
        return mBlocks;
    }

    const std::vector<std::string> &getSpawnEggs() const {
        return mSpawnEggs;
    }

    bool isSpawnEgg(const std::string &identifier) const;

    const std::vector<CustomActorDefinition> &getActors() const {
        return mActors;
    }

    const std::vector<CustomRecipe> &getRecipes() const {
        return mRecipes;
    }

    // plugins add and remove recipes while the server runs
    std::vector<CustomRecipe> &getRecipesMutable() {
        return mRecipes;
    }

    // vanilla crafting recipes left out of the recipe book, by recipe id
    std::unordered_set<std::string> &getDisabledRecipes() {
        return mDisabledRecipes;
    }

    const CustomActorDefinition *getActorDefinition(const std::string &identifier) const;

    int32_t getItemMaxStackSize(const std::string &identifier) const;

    const CustomItemDefinition *findItem(const std::string &identifier) const;

    int32_t getDiggerSpeed(const std::string &itemId, const BlockState &block, bool &useEfficiency) const;

    bool isCustomBlock(const std::string &identifier) const;

    const CustomBlockDefinition *findBlock(const std::string &identifier) const;

    // every combination of the block's states; one empty compound for a block without states
    static std::vector<Tag> permutationsOf(const CustomBlockDefinition &block);

    static Tag defaultStatesOf(const CustomBlockDefinition &block);

    // the block's components, then those of each permutation whose condition holds; a later one replaces
    static std::vector<CustomComponentUse> componentsFor(const CustomBlockDefinition &block, const Tag &states);

    bool hasIdentifier(const std::string &identifier) const;

    // the faces a block's minecraft:neighbor_change watches, 0 for any other block
    uint8_t neighborDirectionsOf(const std::string &identifier) const {
        const auto found = mNeighborListeners.find(identifier);
        return found == mNeighborListeners.end() ? 0 : found->second;
    }

    bool hasNeighborListeners() const {
        return !mNeighborListeners.empty();
    }

    // the world's upcoming_creator_features experiment, read before the packs load
    void setUpcomingCreatorFeatures(bool enabled) {
        mUpcomingCreatorFeatures = enabled;
    }

    // the world's Voxel Shapes experiment, read before the packs load
    void setVoxelShapes(bool enabled) {
        mVoxelShapes = enabled;
    }

    const CustomItemDefinition *registerItem(const CustomItemDefinition &item, ItemDefinitionRegistry &items);

    static void readItemComponents(CustomItemDefinition &definition, const json::Value *components);

    // a plugin block's behavior-pack components over the fields of its descriptor
    static void readBlockComponents(CustomBlockDefinition &definition, const json::Value *components);

    const CustomBlockDefinition *registerBlock(const CustomBlockDefinition &block, ItemDefinitionRegistry &items,
                                               BlockDefinitionRegistry &blocks);

    const CustomActorDefinition *registerActor(const CustomActorDefinition &actor);

    void freeze() {
        mFrozen = true;
    }

    bool isFrozen() const {
        return mFrozen;
    }

    void freezeItems() {
        mItemsFrozen = true;
    }

    bool areItemsFrozen() const {
        return mItemsFrozen;
    }

    // a host running world after world loads the next world's packs from scratch
    void reset();

    static CustomContentRegistry &getInstance();

private:
    void _loadPackItems(const std::string &packPath, ItemDefinitionRegistry &items);

    void _loadPackBlocks(const std::string &packPath, ItemDefinitionRegistry &items, BlockDefinitionRegistry &blocks);

    void _loadPackActors(const std::string &packPath);

    void _loadPackRecipes(const std::string &packPath);

    void _registerItem(const CustomItemDefinition &item, ItemDefinitionRegistry &items);
    void _registerSpawnEgg(const CustomActorDefinition &actor, ItemDefinitionRegistry &items);

    void _registerBlock(const CustomBlockDefinition &block, ItemDefinitionRegistry &items,
                        BlockDefinitionRegistry &blocks);

    Tag _buildItemComponentData(const CustomItemDefinition &item, ItemDefinitionRegistry &items);

    Tag _buildBlockPropertyNbt(const CustomBlockDefinition &block);

    int32_t mNextItemNetworkId = 20000;
    int32_t mNextBlockRuntimeId = 10000;
    std::vector<CustomItemDefinition> mItems;
    std::vector<CustomBlockDefinition> mBlocks;
    std::vector<CustomActorDefinition> mActors;
    std::vector<std::string> mSpawnEggs;
    std::vector<CustomRecipe> mRecipes;
    std::unordered_set<std::string> mDisabledRecipes;
    std::vector<BlockPropertyData> mBlockProperties;
    std::unordered_map<std::string, uint8_t> mNeighborListeners;
    bool mUpcomingCreatorFeatures = false;
    bool mVoxelShapes = false;
    bool mFrozen = false;
    bool mItemsFrozen = false;
};
