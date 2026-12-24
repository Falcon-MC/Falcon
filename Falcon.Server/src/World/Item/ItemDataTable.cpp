#include "World/Item/ItemData.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Core/NBT/Tag.h"
#include "ItemPropertiesJson.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "World/Item/ItemTypeIds.h"

#include <cmath>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr float TICKS_PER_SECOND = 20.0f;

// what the game's item data does not say; the rest of an item comes from there
struct ItemRow {
    int32_t mTypeId;
    const char *mIdentifier;
    const char *mName;
    ToolType mToolType = ToolType::None;
    int32_t mToolTier = 0;
    // the item's own, without the 1 of the hand
    int32_t mDamage = 0;
    ArmorSlot mArmorSlot = ArmorSlot::None;
    int32_t mArmorTier = 0;
    int32_t mArmorPoints = 0;
    int32_t mArmorToughness = 0;
};

const ItemRow gItemRows[] = {
        {ItemTypeIds::ICE_BALL, "minecraft:ice_ball", "Ice Ball"},
        {ItemTypeIds::FROSTBITE_SPAWN_EGG, "minecraft:frostbite_spawn_egg", "Frostbite Spawn Egg"},
        {ItemTypeIds::ACACIA_BOAT, "minecraft:acacia_boat", "Acacia Boat"},
        {ItemTypeIds::ACACIA_CHEST_BOAT, "minecraft:acacia_chest_boat", "Acacia Chest Boat"},
        {ItemTypeIds::ACACIA_HANGING_SIGN, "minecraft:acacia_hanging_sign", "Acacia Hanging Sign"},
        {ItemTypeIds::ACACIA_SIGN, "minecraft:acacia_sign", "Acacia Sign"},
        {ItemTypeIds::AGENT_SPAWN_EGG, "minecraft:agent_spawn_egg", "Agent Spawn Egg"},
        {ItemTypeIds::ALLAY_SPAWN_EGG, "minecraft:allay_spawn_egg", "Allay Spawn Egg"},
        {ItemTypeIds::AMETHYST_SHARD, "minecraft:amethyst_shard", "Amethyst Shard"},
        {ItemTypeIds::ANGLER_POTTERY_SHERD, "minecraft:angler_pottery_sherd", "Angler Pottery Sherd"},
        {ItemTypeIds::APPLE, "minecraft:apple", "Apple"},
        {ItemTypeIds::ARCHER_POTTERY_SHERD, "minecraft:archer_pottery_sherd", "Archer Pottery Sherd"},
        {ItemTypeIds::ARMADILLO_SCUTE, "minecraft:armadillo_scute", "Armadillo Scute"},
        {ItemTypeIds::ARMADILLO_SPAWN_EGG, "minecraft:armadillo_spawn_egg", "Armadillo Spawn Egg"},
        {ItemTypeIds::ARMOR_STAND, "minecraft:armor_stand", "Armor Stand"},
        {ItemTypeIds::ARMS_UP_POTTERY_SHERD, "minecraft:arms_up_pottery_sherd", "Arms Up Pottery Sherd"},
        {ItemTypeIds::ARROW, "minecraft:arrow", "Arrow"},
        {ItemTypeIds::AXOLOTL_BUCKET, "minecraft:axolotl_bucket", "Axolotl Bucket"},
        {ItemTypeIds::AXOLOTL_SPAWN_EGG, "minecraft:axolotl_spawn_egg", "Axolotl Spawn Egg"},
        {ItemTypeIds::BAKED_POTATO, "minecraft:baked_potato", "Baked Potato"},
        {ItemTypeIds::BALLOON, "minecraft:balloon", "Balloon"},
        {ItemTypeIds::BAMBOO_CHEST_RAFT, "minecraft:bamboo_chest_raft", "Bamboo Chest Raft"},
        {ItemTypeIds::BAMBOO_DOOR, "minecraft:bamboo_door", "Bamboo Door"},
        {ItemTypeIds::BAMBOO_HANGING_SIGN, "minecraft:bamboo_hanging_sign", "Bamboo Hanging Sign"},
        {ItemTypeIds::BAMBOO_RAFT, "minecraft:bamboo_raft", "Bamboo Raft"},
        {ItemTypeIds::BAMBOO_SIGN, "minecraft:bamboo_sign", "Bamboo Sign"},
        {ItemTypeIds::BANNER, "minecraft:banner", "Banner"},
        {ItemTypeIds::BANNER_PATTERN, "minecraft:banner_pattern", "Banner Pattern"},
        {ItemTypeIds::BAT_SPAWN_EGG, "minecraft:bat_spawn_egg", "Bat Spawn Egg"},
        {ItemTypeIds::BEE_SPAWN_EGG, "minecraft:bee_spawn_egg", "Bee Spawn Egg"},
        {ItemTypeIds::BEEF, "minecraft:beef", "Beef"},
        {ItemTypeIds::BEETROOT_SEEDS, "minecraft:beetroot_seeds", "Beetroot Seeds"},
        {ItemTypeIds::BEETROOT_SOUP, "minecraft:beetroot_soup", "Beetroot Soup"},
        {ItemTypeIds::BIRCH_BOAT, "minecraft:birch_boat", "Birch Boat"},
        {ItemTypeIds::BIRCH_CHEST_BOAT, "minecraft:birch_chest_boat", "Birch Chest Boat"},
        {ItemTypeIds::BIRCH_HANGING_SIGN, "minecraft:birch_hanging_sign", "Birch Hanging Sign"},
        {ItemTypeIds::BIRCH_SIGN, "minecraft:birch_sign", "Birch Sign"},
        {ItemTypeIds::BLACK_BUNDLE, "minecraft:black_bundle", "Black Bundle"},
        {ItemTypeIds::BLACK_CUSHION, "minecraft:black_cushion", "Black Cushion"},
        {ItemTypeIds::BLACK_DYE, "minecraft:black_dye", "Black Dye"},
        {ItemTypeIds::BLACK_HARNESS, "minecraft:black_harness", "Black Harness"},
        {ItemTypeIds::BLADE_POTTERY_SHERD, "minecraft:blade_pottery_sherd", "Blade Pottery Sherd"},
        {ItemTypeIds::BLAZE_POWDER, "minecraft:blaze_powder", "Blaze Powder"},
        {ItemTypeIds::BLAZE_ROD, "minecraft:blaze_rod", "Blaze Rod"},
        {ItemTypeIds::BLAZE_SPAWN_EGG, "minecraft:blaze_spawn_egg", "Blaze Spawn Egg"},
        {ItemTypeIds::BLEACH, "minecraft:bleach", "Bleach"},
        {ItemTypeIds::BLUE_BUNDLE, "minecraft:blue_bundle", "Blue Bundle"},
        {ItemTypeIds::BLUE_CUSHION, "minecraft:blue_cushion", "Blue Cushion"},
        {ItemTypeIds::BLUE_DYE, "minecraft:blue_dye", "Blue Dye"},
        {ItemTypeIds::BLUE_EGG, "minecraft:blue_egg", "Blue Egg"},
        {ItemTypeIds::BLUE_HARNESS, "minecraft:blue_harness", "Blue Harness"},
        {ItemTypeIds::BOARD, "minecraft:board", "Board"},
        {ItemTypeIds::BOAT, "minecraft:boat", "Boat"},
        {ItemTypeIds::BOGGED_SPAWN_EGG, "minecraft:bogged_spawn_egg", "Bogged Spawn Egg"},
        {ItemTypeIds::BOLT_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:bolt_armor_trim_smithing_template", "Bolt Armor Trim Smithing Template"},
        {ItemTypeIds::BONE, "minecraft:bone", "Bone"},
        {ItemTypeIds::BONE_MEAL, "minecraft:bone_meal", "Bone Meal"},
        {ItemTypeIds::BOOK, "minecraft:book", "Book"},
        {ItemTypeIds::BORDURE_INDENTED_BANNER_PATTERN, "minecraft:bordure_indented_banner_pattern", "Bordure Indented Banner Pattern"},
        {ItemTypeIds::BOW, "minecraft:bow", "Bow"},
        {ItemTypeIds::BOWL, "minecraft:bowl", "Bowl"},
        {ItemTypeIds::BREAD, "minecraft:bread", "Bread"},
        {ItemTypeIds::BREEZE_ROD, "minecraft:breeze_rod", "Breeze Rod"},
        {ItemTypeIds::BREEZE_SPAWN_EGG, "minecraft:breeze_spawn_egg", "Breeze Spawn Egg"},
        {ItemTypeIds::BREWER_POTTERY_SHERD, "minecraft:brewer_pottery_sherd", "Brewer Pottery Sherd"},
        {ItemTypeIds::BRICK, "minecraft:brick", "Brick"},
        {ItemTypeIds::BROWN_BUNDLE, "minecraft:brown_bundle", "Brown Bundle"},
        {ItemTypeIds::BROWN_CUSHION, "minecraft:brown_cushion", "Brown Cushion"},
        {ItemTypeIds::BROWN_DYE, "minecraft:brown_dye", "Brown Dye"},
        {ItemTypeIds::BROWN_EGG, "minecraft:brown_egg", "Brown Egg"},
        {ItemTypeIds::BROWN_HARNESS, "minecraft:brown_harness", "Brown Harness"},
        {ItemTypeIds::BRUSH, "minecraft:brush", "Brush"},
        {ItemTypeIds::BUCKET, "minecraft:bucket", "Bucket"},
        {ItemTypeIds::BUNDLE, "minecraft:bundle", "Bundle"},
        {ItemTypeIds::BURN_POTTERY_SHERD, "minecraft:burn_pottery_sherd", "Burn Pottery Sherd"},
        {ItemTypeIds::CAMEL_HUSK_SPAWN_EGG, "minecraft:camel_husk_spawn_egg", "Camel Husk Spawn Egg"},
        {ItemTypeIds::CAMEL_SPAWN_EGG, "minecraft:camel_spawn_egg", "Camel Spawn Egg"},
        {ItemTypeIds::CARPET, "minecraft:carpet", "Carpet"},
        {ItemTypeIds::CARROT, "minecraft:carrot", "Carrot"},
        {ItemTypeIds::CARROT_ON_A_STICK, "minecraft:carrot_on_a_stick", "Carrot On A Stick"},
        {ItemTypeIds::CAT_SPAWN_EGG, "minecraft:cat_spawn_egg", "Cat Spawn Egg"},
        {ItemTypeIds::CAVE_SPIDER_SPAWN_EGG, "minecraft:cave_spider_spawn_egg", "Cave Spider Spawn Egg"},
        {ItemTypeIds::CHAINMAIL_BOOTS, "minecraft:chainmail_boots", "Chainmail Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 3, 1, 0},
        {ItemTypeIds::CHAINMAIL_CHESTPLATE, "minecraft:chainmail_chestplate", "Chainmail Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 3, 5, 0},
        {ItemTypeIds::CHAINMAIL_HELMET, "minecraft:chainmail_helmet", "Chainmail Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 3, 2, 0},
        {ItemTypeIds::CHAINMAIL_LEGGINGS, "minecraft:chainmail_leggings", "Chainmail Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 3, 4, 0},
        {ItemTypeIds::CHARCOAL, "minecraft:charcoal", "Charcoal"},
        {ItemTypeIds::CHEMISTRY_TABLE, "minecraft:chemistry_table", "Chemistry Table"},
        {ItemTypeIds::CHERRY_BOAT, "minecraft:cherry_boat", "Cherry Boat"},
        {ItemTypeIds::CHERRY_CHEST_BOAT, "minecraft:cherry_chest_boat", "Cherry Chest Boat"},
        {ItemTypeIds::CHERRY_DOOR, "minecraft:cherry_door", "Cherry Door"},
        {ItemTypeIds::CHERRY_HANGING_SIGN, "minecraft:cherry_hanging_sign", "Cherry Hanging Sign"},
        {ItemTypeIds::CHERRY_SIGN, "minecraft:cherry_sign", "Cherry Sign"},
        {ItemTypeIds::CHEST_BOAT, "minecraft:chest_boat", "Chest Boat"},
        {ItemTypeIds::CHEST_MINECART, "minecraft:chest_minecart", "Chest Minecart"},
        {ItemTypeIds::CHICKEN, "minecraft:chicken", "Chicken"},
        {ItemTypeIds::CHICKEN_SPAWN_EGG, "minecraft:chicken_spawn_egg", "Chicken Spawn Egg"},
        {ItemTypeIds::CHORUS_FRUIT, "minecraft:chorus_fruit", "Chorus Fruit"},
        {ItemTypeIds::CLAY_BALL, "minecraft:clay_ball", "Clay Ball"},
        {ItemTypeIds::CLOCK, "minecraft:clock", "Clock"},
        {ItemTypeIds::COAL, "minecraft:coal", "Coal"},
        {ItemTypeIds::COAST_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:coast_armor_trim_smithing_template", "Coast Armor Trim Smithing Template"},
        {ItemTypeIds::COCOA_BEANS, "minecraft:cocoa_beans", "Cocoa Beans"},
        {ItemTypeIds::COD, "minecraft:cod", "Cod"},
        {ItemTypeIds::COD_BUCKET, "minecraft:cod_bucket", "Cod Bucket"},
        {ItemTypeIds::COD_SPAWN_EGG, "minecraft:cod_spawn_egg", "Cod Spawn Egg"},
        {ItemTypeIds::COLORED_TORCH_BP, "minecraft:colored_torch_bp", "Colored Torch Bp"},
        {ItemTypeIds::COLORED_TORCH_RG, "minecraft:colored_torch_rg", "Colored Torch Rg"},
        {ItemTypeIds::COMMAND_BLOCK_MINECART, "minecraft:command_block_minecart", "Command Block Minecart"},
        {ItemTypeIds::COMPARATOR, "minecraft:comparator", "Comparator"},
        {ItemTypeIds::COMPASS, "minecraft:compass", "Compass"},
        {ItemTypeIds::COMPOUND, "minecraft:compound", "Compound"},
        {ItemTypeIds::CONCRETE, "minecraft:concrete", "Concrete"},
        {ItemTypeIds::CONCRETE_POWDER, "minecraft:concrete_powder", "Concrete Powder"},
        {ItemTypeIds::COOKED_BEEF, "minecraft:cooked_beef", "Cooked Beef"},
        {ItemTypeIds::COOKED_CHICKEN, "minecraft:cooked_chicken", "Cooked Chicken"},
        {ItemTypeIds::COOKED_COD, "minecraft:cooked_cod", "Cooked Cod"},
        {ItemTypeIds::COOKED_MUTTON, "minecraft:cooked_mutton", "Cooked Mutton"},
        {ItemTypeIds::COOKED_PORKCHOP, "minecraft:cooked_porkchop", "Cooked Porkchop"},
        {ItemTypeIds::COOKED_RABBIT, "minecraft:cooked_rabbit", "Cooked Rabbit"},
        {ItemTypeIds::COOKED_SALMON, "minecraft:cooked_salmon", "Cooked Salmon"},
        {ItemTypeIds::COOKIE, "minecraft:cookie", "Cookie"},
        {ItemTypeIds::COPPER_AXE, "minecraft:copper_axe", "Copper Axe", ToolType::Axe, 4, 4},
        {ItemTypeIds::COPPER_BOOTS, "minecraft:copper_boots", "Copper Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 4, 1, 0},
        {ItemTypeIds::COPPER_CHESTPLATE, "minecraft:copper_chestplate", "Copper Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 4, 4, 0},
        {ItemTypeIds::COPPER_DOOR, "minecraft:copper_door", "Copper Door"},
        {ItemTypeIds::COPPER_GOLEM_SPAWN_EGG, "minecraft:copper_golem_spawn_egg", "Copper Golem Spawn Egg"},
        {ItemTypeIds::COPPER_HELMET, "minecraft:copper_helmet", "Copper Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 4, 2, 0},
        {ItemTypeIds::COPPER_HOE, "minecraft:copper_hoe", "Copper Hoe", ToolType::Hoe, 4, 3},
        {ItemTypeIds::COPPER_HORSE_ARMOR, "minecraft:copper_horse_armor", "Copper Horse Armor"},
        {ItemTypeIds::COPPER_INGOT, "minecraft:copper_ingot", "Copper Ingot"},
        {ItemTypeIds::COPPER_LEGGINGS, "minecraft:copper_leggings", "Copper Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 4, 3, 0},
        {ItemTypeIds::COPPER_NAUTILUS_ARMOR, "minecraft:copper_nautilus_armor", "Copper Nautilus Armor", ToolType::None, 4},
        {ItemTypeIds::COPPER_NUGGET, "minecraft:copper_nugget", "Copper Nugget"},
        {ItemTypeIds::COPPER_PICKAXE, "minecraft:copper_pickaxe", "Copper Pickaxe", ToolType::Pickaxe, 4, 3},
        {ItemTypeIds::COPPER_SHOVEL, "minecraft:copper_shovel", "Copper Shovel", ToolType::Shovel, 4, 2},
        {ItemTypeIds::COPPER_SPEAR, "minecraft:copper_spear", "Copper Spear", ToolType::None, 4},
        {ItemTypeIds::COPPER_SWORD, "minecraft:copper_sword", "Copper Sword", ToolType::Sword, 4, 5},
        {ItemTypeIds::CORAL, "minecraft:coral", "Coral"},
        {ItemTypeIds::CORAL_BLOCK, "minecraft:coral_block", "Coral Block"},
        {ItemTypeIds::CORAL_FAN, "minecraft:coral_fan", "Coral Fan"},
        {ItemTypeIds::CORAL_FAN_DEAD, "minecraft:coral_fan_dead", "Coral Fan Dead"},
        {ItemTypeIds::COW_SPAWN_EGG, "minecraft:cow_spawn_egg", "Cow Spawn Egg"},
        {ItemTypeIds::CREAKING_SPAWN_EGG, "minecraft:creaking_spawn_egg", "Creaking Spawn Egg"},
        {ItemTypeIds::CREEPER_BANNER_PATTERN, "minecraft:creeper_banner_pattern", "Creeper Banner Pattern"},
        {ItemTypeIds::CREEPER_SPAWN_EGG, "minecraft:creeper_spawn_egg", "Creeper Spawn Egg"},
        {ItemTypeIds::CRIMSON_HANGING_SIGN, "minecraft:crimson_hanging_sign", "Crimson Hanging Sign"},
        {ItemTypeIds::CRIMSON_SIGN, "minecraft:crimson_sign", "Crimson Sign"},
        {ItemTypeIds::CROSSBOW, "minecraft:crossbow", "Crossbow"},
        {ItemTypeIds::CYAN_BUNDLE, "minecraft:cyan_bundle", "Cyan Bundle"},
        {ItemTypeIds::CYAN_CUSHION, "minecraft:cyan_cushion", "Cyan Cushion"},
        {ItemTypeIds::CYAN_DYE, "minecraft:cyan_dye", "Cyan Dye"},
        {ItemTypeIds::CYAN_HARNESS, "minecraft:cyan_harness", "Cyan Harness"},
        {ItemTypeIds::DANGER_POTTERY_SHERD, "minecraft:danger_pottery_sherd", "Danger Pottery Sherd"},
        {ItemTypeIds::DARK_OAK_BOAT, "minecraft:dark_oak_boat", "Dark Oak Boat"},
        {ItemTypeIds::DARK_OAK_CHEST_BOAT, "minecraft:dark_oak_chest_boat", "Dark Oak Chest Boat"},
        {ItemTypeIds::DARK_OAK_HANGING_SIGN, "minecraft:dark_oak_hanging_sign", "Dark Oak Hanging Sign"},
        {ItemTypeIds::DARK_OAK_SIGN, "minecraft:dark_oak_sign", "Dark Oak Sign"},
        {ItemTypeIds::DIAMOND, "minecraft:diamond", "Diamond"},
        {ItemTypeIds::DIAMOND_AXE, "minecraft:diamond_axe", "Diamond Axe", ToolType::Axe, 6, 6},
        {ItemTypeIds::DIAMOND_BOOTS, "minecraft:diamond_boots", "Diamond Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 6, 3, 2},
        {ItemTypeIds::DIAMOND_CHESTPLATE, "minecraft:diamond_chestplate", "Diamond Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 6, 8, 2},
        {ItemTypeIds::DIAMOND_HELMET, "minecraft:diamond_helmet", "Diamond Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 6, 3, 2},
        {ItemTypeIds::DIAMOND_HOE, "minecraft:diamond_hoe", "Diamond Hoe", ToolType::Hoe, 6, 5},
        {ItemTypeIds::DIAMOND_HORSE_ARMOR, "minecraft:diamond_horse_armor", "Diamond Horse Armor"},
        {ItemTypeIds::DIAMOND_LEGGINGS, "minecraft:diamond_leggings", "Diamond Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 6, 6, 2},
        {ItemTypeIds::DIAMOND_NAUTILUS_ARMOR, "minecraft:diamond_nautilus_armor", "Diamond Nautilus Armor", ToolType::None, 6},
        {ItemTypeIds::DIAMOND_PICKAXE, "minecraft:diamond_pickaxe", "Diamond Pickaxe", ToolType::Pickaxe, 6, 5},
        {ItemTypeIds::DIAMOND_SHOVEL, "minecraft:diamond_shovel", "Diamond Shovel", ToolType::Shovel, 6, 4},
        {ItemTypeIds::DIAMOND_SPEAR, "minecraft:diamond_spear", "Diamond Spear", ToolType::None, 6},
        {ItemTypeIds::DIAMOND_SWORD, "minecraft:diamond_sword", "Diamond Sword", ToolType::Sword, 6, 7},
        {ItemTypeIds::DISC_FRAGMENT_5, "minecraft:disc_fragment_5", "Disc Fragment (5)"},
        {ItemTypeIds::DOLPHIN_SPAWN_EGG, "minecraft:dolphin_spawn_egg", "Dolphin Spawn Egg"},
        {ItemTypeIds::DONKEY_SPAWN_EGG, "minecraft:donkey_spawn_egg", "Donkey Spawn Egg"},
        {ItemTypeIds::DOUBLE_PLANT, "minecraft:double_plant", "Double Plant"},
        {ItemTypeIds::DOUBLE_STONE_BLOCK_SLAB, "minecraft:double_stone_block_slab", "Double Stone Block Slab"},
        {ItemTypeIds::DOUBLE_STONE_BLOCK_SLAB2, "minecraft:double_stone_block_slab2", "Double Stone Block Slab2"},
        {ItemTypeIds::DOUBLE_STONE_BLOCK_SLAB3, "minecraft:double_stone_block_slab3", "Double Stone Block Slab3"},
        {ItemTypeIds::DOUBLE_STONE_BLOCK_SLAB4, "minecraft:double_stone_block_slab4", "Double Stone Block Slab4"},
        {ItemTypeIds::DRAGON_BREATH, "minecraft:dragon_breath", "Dragon's Breath"},
        {ItemTypeIds::DRIED_KELP, "minecraft:dried_kelp", "Dried Kelp"},
        {ItemTypeIds::DROWNED_SPAWN_EGG, "minecraft:drowned_spawn_egg", "Drowned Spawn Egg"},
        {ItemTypeIds::DUNE_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:dune_armor_trim_smithing_template", "Dune Armor Trim Smithing Template"},
        {ItemTypeIds::DYE, "minecraft:dye", "Dye"},
        {ItemTypeIds::ECHO_SHARD, "minecraft:echo_shard", "Echo Shard"},
        {ItemTypeIds::EGG, "minecraft:egg", "Egg"},
        {ItemTypeIds::ELDER_GUARDIAN_SPAWN_EGG, "minecraft:elder_guardian_spawn_egg", "Elder Guardian Spawn Egg"},
        {ItemTypeIds::ELYTRA, "minecraft:elytra", "Elytra", ToolType::None, 0, 0, ArmorSlot::Chest},
        {ItemTypeIds::EMERALD, "minecraft:emerald", "Emerald"},
        {ItemTypeIds::EMPTY_MAP, "minecraft:empty_map", "Empty Map"},
        {ItemTypeIds::ENCHANTED_BOOK, "minecraft:enchanted_book", "Enchanted Book"},
        {ItemTypeIds::ENCHANTED_GOLDEN_APPLE, "minecraft:enchanted_golden_apple", "Enchanted Golden Apple"},
        {ItemTypeIds::END_CRYSTAL, "minecraft:end_crystal", "End Crystal"},
        {ItemTypeIds::ENDER_DRAGON_SPAWN_EGG, "minecraft:ender_dragon_spawn_egg", "Ender Dragon Spawn Egg"},
        {ItemTypeIds::ENDER_EYE, "minecraft:ender_eye", "Ender Eye"},
        {ItemTypeIds::ENDER_PEARL, "minecraft:ender_pearl", "Ender Pearl"},
        {ItemTypeIds::ENDERMAN_SPAWN_EGG, "minecraft:enderman_spawn_egg", "Enderman Spawn Egg"},
        {ItemTypeIds::ENDERMITE_SPAWN_EGG, "minecraft:endermite_spawn_egg", "Endermite Spawn Egg"},
        {ItemTypeIds::EVOKER_SPAWN_EGG, "minecraft:evoker_spawn_egg", "Evoker Spawn Egg"},
        {ItemTypeIds::EXPERIENCE_BOTTLE, "minecraft:experience_bottle", "Bottle o' Enchanting"},
        {ItemTypeIds::EXPLORER_POTTERY_SHERD, "minecraft:explorer_pottery_sherd", "Explorer Pottery Sherd"},
        {ItemTypeIds::EXPOSED_COPPER_DOOR, "minecraft:exposed_copper_door", "Exposed Copper Door"},
        {ItemTypeIds::EYE_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:eye_armor_trim_smithing_template", "Eye Armor Trim Smithing Template"},
        {ItemTypeIds::FEATHER, "minecraft:feather", "Feather"},
        {ItemTypeIds::FENCE, "minecraft:fence", "Fence"},
        {ItemTypeIds::FERMENTED_SPIDER_EYE, "minecraft:fermented_spider_eye", "Fermented Spider Eye"},
        {ItemTypeIds::FIELD_MASONED_BANNER_PATTERN, "minecraft:field_masoned_banner_pattern", "Field Masoned Banner Pattern"},
        {ItemTypeIds::FILLED_MAP, "minecraft:filled_map", "Filled Map"},
        {ItemTypeIds::FIRE_CHARGE, "minecraft:fire_charge", "Fire Charge"},
        {ItemTypeIds::FIREWORK_ROCKET, "minecraft:firework_rocket", "Firework Rocket"},
        {ItemTypeIds::FIREWORK_STAR, "minecraft:firework_star", "Firework Star"},
        {ItemTypeIds::FISHING_ROD, "minecraft:fishing_rod", "Fishing Rod"},
        {ItemTypeIds::FLINT, "minecraft:flint", "Flint"},
        {ItemTypeIds::FLINT_AND_STEEL, "minecraft:flint_and_steel", "Flint and Steel"},
        {ItemTypeIds::FLOW_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:flow_armor_trim_smithing_template", "Flow Armor Trim Smithing Template"},
        {ItemTypeIds::FLOW_BANNER_PATTERN, "minecraft:flow_banner_pattern", "Flow Banner Pattern"},
        {ItemTypeIds::FLOW_POTTERY_SHERD, "minecraft:flow_pottery_sherd", "Flow Pottery Sherd"},
        {ItemTypeIds::FLOWER_BANNER_PATTERN, "minecraft:flower_banner_pattern", "Flower Banner Pattern"},
        {ItemTypeIds::FOX_SPAWN_EGG, "minecraft:fox_spawn_egg", "Fox Spawn Egg"},
        {ItemTypeIds::FRIEND_POTTERY_SHERD, "minecraft:friend_pottery_sherd", "Friend Pottery Sherd"},
        {ItemTypeIds::FROG_SPAWN_EGG, "minecraft:frog_spawn_egg", "Frog Spawn Egg"},
        {ItemTypeIds::GHAST_SPAWN_EGG, "minecraft:ghast_spawn_egg", "Ghast Spawn Egg"},
        {ItemTypeIds::GHAST_TEAR, "minecraft:ghast_tear", "Ghast Tear"},
        {ItemTypeIds::GLASS_BOTTLE, "minecraft:glass_bottle", "Glass Bottle"},
        {ItemTypeIds::GLISTERING_MELON_SLICE, "minecraft:glistering_melon_slice", "Glistering Melon Slice"},
        {ItemTypeIds::GLOBE_BANNER_PATTERN, "minecraft:globe_banner_pattern", "Globe Banner Pattern"},
        {ItemTypeIds::GLOW_BERRIES, "minecraft:glow_berries", "Glow Berries"},
        {ItemTypeIds::GLOW_INK_SAC, "minecraft:glow_ink_sac", "Glow Ink Sac"},
        {ItemTypeIds::GLOW_SQUID_SPAWN_EGG, "minecraft:glow_squid_spawn_egg", "Glow Squid Spawn Egg"},
        {ItemTypeIds::GLOW_STICK, "minecraft:glow_stick", "Glow Stick"},
        {ItemTypeIds::GLOWSTONE_DUST, "minecraft:glowstone_dust", "Glowstone Dust"},
        {ItemTypeIds::GOAT_HORN, "minecraft:goat_horn", "Goat Horn"},
        {ItemTypeIds::GOAT_SPAWN_EGG, "minecraft:goat_spawn_egg", "Goat Spawn Egg"},
        {ItemTypeIds::GOLD_INGOT, "minecraft:gold_ingot", "Gold Ingot"},
        {ItemTypeIds::GOLD_NUGGET, "minecraft:gold_nugget", "Gold Nugget"},
        {ItemTypeIds::GOLDEN_APPLE, "minecraft:golden_apple", "Golden Apple"},
        {ItemTypeIds::GOLDEN_AXE, "minecraft:golden_axe", "Golden Axe", ToolType::Axe, 2, 3},
        {ItemTypeIds::GOLDEN_BOOTS, "minecraft:golden_boots", "Golden Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 5, 1, 0},
        {ItemTypeIds::GOLDEN_CARROT, "minecraft:golden_carrot", "Golden Carrot"},
        {ItemTypeIds::GOLDEN_CHESTPLATE, "minecraft:golden_chestplate", "Golden Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 5, 5, 0},
        {ItemTypeIds::GOLDEN_HELMET, "minecraft:golden_helmet", "Golden Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 5, 2, 0},
        {ItemTypeIds::GOLDEN_HOE, "minecraft:golden_hoe", "Golden Hoe", ToolType::Hoe, 2, 2},
        {ItemTypeIds::GOLDEN_HORSE_ARMOR, "minecraft:golden_horse_armor", "Golden Horse Armor"},
        {ItemTypeIds::GOLDEN_LEGGINGS, "minecraft:golden_leggings", "Golden Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 5, 3, 0},
        {ItemTypeIds::GOLDEN_NAUTILUS_ARMOR, "minecraft:golden_nautilus_armor", "Golden Nautilus Armor", ToolType::None, 2},
        {ItemTypeIds::GOLDEN_PICKAXE, "minecraft:golden_pickaxe", "Golden Pickaxe", ToolType::Pickaxe, 2, 2},
        {ItemTypeIds::GOLDEN_SHOVEL, "minecraft:golden_shovel", "Golden Shovel", ToolType::Shovel, 2, 1},
        {ItemTypeIds::GOLDEN_SPEAR, "minecraft:golden_spear", "Golden Spear", ToolType::None, 2},
        {ItemTypeIds::GOLDEN_SWORD, "minecraft:golden_sword", "Golden Sword", ToolType::Sword, 2, 4},
        {ItemTypeIds::GRAY_BUNDLE, "minecraft:gray_bundle", "Gray Bundle"},
        {ItemTypeIds::GRAY_CUSHION, "minecraft:gray_cushion", "Gray Cushion"},
        {ItemTypeIds::GRAY_DYE, "minecraft:gray_dye", "Gray Dye"},
        {ItemTypeIds::GRAY_HARNESS, "minecraft:gray_harness", "Gray Harness"},
        {ItemTypeIds::GREEN_BUNDLE, "minecraft:green_bundle", "Green Bundle"},
        {ItemTypeIds::GREEN_CUSHION, "minecraft:green_cushion", "Green Cushion"},
        {ItemTypeIds::GREEN_DYE, "minecraft:green_dye", "Green Dye"},
        {ItemTypeIds::GREEN_HARNESS, "minecraft:green_harness", "Green Harness"},
        {ItemTypeIds::GUARDIAN_SPAWN_EGG, "minecraft:guardian_spawn_egg", "Guardian Spawn Egg"},
        {ItemTypeIds::GUNPOWDER, "minecraft:gunpowder", "Gunpowder"},
        {ItemTypeIds::GUSTER_BANNER_PATTERN, "minecraft:guster_banner_pattern", "Guster Banner Pattern"},
        {ItemTypeIds::GUSTER_POTTERY_SHERD, "minecraft:guster_pottery_sherd", "Guster Pottery Sherd"},
        {ItemTypeIds::HAPPY_GHAST_SPAWN_EGG, "minecraft:happy_ghast_spawn_egg", "Happy Ghast Spawn Egg"},
        {ItemTypeIds::HARD_STAINED_GLASS, "minecraft:hard_stained_glass", "Hard Stained Glass"},
        {ItemTypeIds::HARD_STAINED_GLASS_PANE, "minecraft:hard_stained_glass_pane", "Hard Stained Glass Pane"},
        {ItemTypeIds::HEART_OF_THE_SEA, "minecraft:heart_of_the_sea", "Heart of the Sea"},
        {ItemTypeIds::HEART_POTTERY_SHERD, "minecraft:heart_pottery_sherd", "Heart Pottery Sherd"},
        {ItemTypeIds::HEARTBREAK_POTTERY_SHERD, "minecraft:heartbreak_pottery_sherd", "Heartbreak Pottery Sherd"},
        {ItemTypeIds::HOGLIN_SPAWN_EGG, "minecraft:hoglin_spawn_egg", "Hoglin Spawn Egg"},
        {ItemTypeIds::HONEY_BOTTLE, "minecraft:honey_bottle", "Honey Bottle"},
        {ItemTypeIds::HONEYCOMB, "minecraft:honeycomb", "Honeycomb"},
        {ItemTypeIds::HOPPER_MINECART, "minecraft:hopper_minecart", "Hopper Minecart"},
        {ItemTypeIds::HORSE_SPAWN_EGG, "minecraft:horse_spawn_egg", "Horse Spawn Egg"},
        {ItemTypeIds::HOST_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:host_armor_trim_smithing_template", "Host Armor Trim Smithing Template"},
        {ItemTypeIds::HOWL_POTTERY_SHERD, "minecraft:howl_pottery_sherd", "Howl Pottery Sherd"},
        {ItemTypeIds::HUSK_SPAWN_EGG, "minecraft:husk_spawn_egg", "Husk Spawn Egg"},
        {ItemTypeIds::ICE_BOMB, "minecraft:ice_bomb", "Ice Bomb"},
        {ItemTypeIds::INK_SAC, "minecraft:ink_sac", "Ink Sac"},
        {ItemTypeIds::IRON_AXE, "minecraft:iron_axe", "Iron Axe", ToolType::Axe, 5, 5},
        {ItemTypeIds::IRON_BOOTS, "minecraft:iron_boots", "Iron Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 2, 2, 0},
        {ItemTypeIds::IRON_CHESTPLATE, "minecraft:iron_chestplate", "Iron Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 2, 6, 0},
        {ItemTypeIds::IRON_GOLEM_SPAWN_EGG, "minecraft:iron_golem_spawn_egg", "Iron Golem Spawn Egg"},
        {ItemTypeIds::IRON_HELMET, "minecraft:iron_helmet", "Iron Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 2, 2, 0},
        {ItemTypeIds::IRON_HOE, "minecraft:iron_hoe", "Iron Hoe", ToolType::Hoe, 5, 4},
        {ItemTypeIds::IRON_HORSE_ARMOR, "minecraft:iron_horse_armor", "Iron Horse Armor"},
        {ItemTypeIds::IRON_INGOT, "minecraft:iron_ingot", "Iron Ingot"},
        {ItemTypeIds::IRON_LEGGINGS, "minecraft:iron_leggings", "Iron Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 2, 5, 0},
        {ItemTypeIds::IRON_NAUTILUS_ARMOR, "minecraft:iron_nautilus_armor", "Iron Nautilus Armor", ToolType::None, 5},
        {ItemTypeIds::IRON_NUGGET, "minecraft:iron_nugget", "Iron Nugget"},
        {ItemTypeIds::IRON_PICKAXE, "minecraft:iron_pickaxe", "Iron Pickaxe", ToolType::Pickaxe, 5, 4},
        {ItemTypeIds::IRON_SHOVEL, "minecraft:iron_shovel", "Iron Shovel", ToolType::Shovel, 5, 3},
        {ItemTypeIds::IRON_SPEAR, "minecraft:iron_spear", "Iron Spear", ToolType::None, 5},
        {ItemTypeIds::IRON_SWORD, "minecraft:iron_sword", "Iron Sword", ToolType::Sword, 5, 6},
        {ItemTypeIds::JUNGLE_BOAT, "minecraft:jungle_boat", "Jungle Boat"},
        {ItemTypeIds::JUNGLE_CHEST_BOAT, "minecraft:jungle_chest_boat", "Jungle Chest Boat"},
        {ItemTypeIds::JUNGLE_HANGING_SIGN, "minecraft:jungle_hanging_sign", "Jungle Hanging Sign"},
        {ItemTypeIds::JUNGLE_SIGN, "minecraft:jungle_sign", "Jungle Sign"},
        {ItemTypeIds::LAPIS_LAZULI, "minecraft:lapis_lazuli", "Lapis Lazuli"},
        {ItemTypeIds::LAVA_BUCKET, "minecraft:lava_bucket", "Lava Bucket"},
        {ItemTypeIds::LEAD, "minecraft:lead", "Lead"},
        {ItemTypeIds::LEATHER, "minecraft:leather", "Leather"},
        {ItemTypeIds::LEATHER_BOOTS, "minecraft:leather_boots", "Leather Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 1, 1, 0},
        {ItemTypeIds::LEATHER_CHESTPLATE, "minecraft:leather_chestplate", "Leather Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 1, 3, 0},
        {ItemTypeIds::LEATHER_HELMET, "minecraft:leather_helmet", "Leather Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 1, 1, 0},
        {ItemTypeIds::LEATHER_HORSE_ARMOR, "minecraft:leather_horse_armor", "Leather Horse Armor"},
        {ItemTypeIds::LEATHER_LEGGINGS, "minecraft:leather_leggings", "Leather Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 1, 2, 0},
        {ItemTypeIds::LEAVES, "minecraft:leaves", "Leaves"},
        {ItemTypeIds::LEAVES2, "minecraft:leaves2", "Leaves2"},
        {ItemTypeIds::LIGHT_BLOCK, "minecraft:light_block", "Light Block"},
        {ItemTypeIds::LIGHT_BLUE_BUNDLE, "minecraft:light_blue_bundle", "Light Blue Bundle"},
        {ItemTypeIds::LIGHT_BLUE_CUSHION, "minecraft:light_blue_cushion", "Light Blue Cushion"},
        {ItemTypeIds::LIGHT_BLUE_DYE, "minecraft:light_blue_dye", "Light Blue Dye"},
        {ItemTypeIds::LIGHT_BLUE_HARNESS, "minecraft:light_blue_harness", "Light Blue Harness"},
        {ItemTypeIds::LIGHT_GRAY_BUNDLE, "minecraft:light_gray_bundle", "Light Gray Bundle"},
        {ItemTypeIds::LIGHT_GRAY_CUSHION, "minecraft:light_gray_cushion", "Light Gray Cushion"},
        {ItemTypeIds::LIGHT_GRAY_DYE, "minecraft:light_gray_dye", "Light Gray Dye"},
        {ItemTypeIds::LIGHT_GRAY_HARNESS, "minecraft:light_gray_harness", "Light Gray Harness"},
        {ItemTypeIds::LIME_BUNDLE, "minecraft:lime_bundle", "Lime Bundle"},
        {ItemTypeIds::LIME_CUSHION, "minecraft:lime_cushion", "Lime Cushion"},
        {ItemTypeIds::LIME_DYE, "minecraft:lime_dye", "Lime Dye"},
        {ItemTypeIds::LIME_HARNESS, "minecraft:lime_harness", "Lime Harness"},
        {ItemTypeIds::LINGERING_POTION, "minecraft:lingering_potion", "Lingering Potion"},
        {ItemTypeIds::LLAMA_SPAWN_EGG, "minecraft:llama_spawn_egg", "Llama Spawn Egg"},
        {ItemTypeIds::LODESTONE_COMPASS, "minecraft:lodestone_compass", "Lodestone Compass"},
        {ItemTypeIds::LOG, "minecraft:log", "Log"},
        {ItemTypeIds::LOG2, "minecraft:log2", "Log2"},
        {ItemTypeIds::MACE, "minecraft:mace", "Mace", ToolType::None, 0, 5},
        {ItemTypeIds::MAGENTA_BUNDLE, "minecraft:magenta_bundle", "Magenta Bundle"},
        {ItemTypeIds::MAGENTA_CUSHION, "minecraft:magenta_cushion", "Magenta Cushion"},
        {ItemTypeIds::MAGENTA_DYE, "minecraft:magenta_dye", "Magenta Dye"},
        {ItemTypeIds::MAGENTA_HARNESS, "minecraft:magenta_harness", "Magenta Harness"},
        {ItemTypeIds::MAGMA_CREAM, "minecraft:magma_cream", "Magma Cream"},
        {ItemTypeIds::MAGMA_CUBE_SPAWN_EGG, "minecraft:magma_cube_spawn_egg", "Magma Cube Spawn Egg"},
        {ItemTypeIds::MANGROVE_BOAT, "minecraft:mangrove_boat", "Mangrove Boat"},
        {ItemTypeIds::MANGROVE_CHEST_BOAT, "minecraft:mangrove_chest_boat", "Mangrove Chest Boat"},
        {ItemTypeIds::MANGROVE_HANGING_SIGN, "minecraft:mangrove_hanging_sign", "Mangrove Hanging Sign"},
        {ItemTypeIds::MANGROVE_SIGN, "minecraft:mangrove_sign", "Mangrove Sign"},
        {ItemTypeIds::MEDICINE, "minecraft:medicine", "Medicine"},
        {ItemTypeIds::MELON_SEEDS, "minecraft:melon_seeds", "Melon Seeds"},
        {ItemTypeIds::MELON_SLICE, "minecraft:melon_slice", "Melon Slice"},
        {ItemTypeIds::MILK_BUCKET, "minecraft:milk_bucket", "Milk Bucket"},
        {ItemTypeIds::MINECART, "minecraft:minecart", "Minecart"},
        {ItemTypeIds::MINER_POTTERY_SHERD, "minecraft:miner_pottery_sherd", "Miner Pottery Sherd"},
        {ItemTypeIds::MOJANG_BANNER_PATTERN, "minecraft:mojang_banner_pattern", "Mojang Banner Pattern"},
        {ItemTypeIds::MONSTER_EGG, "minecraft:monster_egg", "Monster Egg"},
        {ItemTypeIds::MOOSHROOM_SPAWN_EGG, "minecraft:mooshroom_spawn_egg", "Mooshroom Spawn Egg"},
        {ItemTypeIds::MOURNER_POTTERY_SHERD, "minecraft:mourner_pottery_sherd", "Mourner Pottery Sherd"},
        {ItemTypeIds::MULE_SPAWN_EGG, "minecraft:mule_spawn_egg", "Mule Spawn Egg"},
        {ItemTypeIds::MUSHROOM_STEW, "minecraft:mushroom_stew", "Mushroom Stew"},
        {ItemTypeIds::MUSIC_DISC_11, "minecraft:music_disc_11", "Music Disc 11"},
        {ItemTypeIds::MUSIC_DISC_13, "minecraft:music_disc_13", "Music Disc 13"},
        {ItemTypeIds::MUSIC_DISC_5, "minecraft:music_disc_5", "Music Disc 5"},
        {ItemTypeIds::MUSIC_DISC_BLOCKS, "minecraft:music_disc_blocks", "Music Disc Blocks"},
        {ItemTypeIds::MUSIC_DISC_BOUNCE, "minecraft:music_disc_bounce", "Music Disc Bounce"},
        {ItemTypeIds::MUSIC_DISC_CAT, "minecraft:music_disc_cat", "Music Disc Cat"},
        {ItemTypeIds::MUSIC_DISC_CHIRP, "minecraft:music_disc_chirp", "Music Disc Chirp"},
        {ItemTypeIds::MUSIC_DISC_CREATOR, "minecraft:music_disc_creator", "Music Disc Creator"},
        {ItemTypeIds::MUSIC_DISC_CREATOR_MUSIC_BOX, "minecraft:music_disc_creator_music_box", "Music Disc Creator Music Box"},
        {ItemTypeIds::MUSIC_DISC_FAR, "minecraft:music_disc_far", "Music Disc Far"},
        {ItemTypeIds::MUSIC_DISC_LAVA_CHICKEN, "minecraft:music_disc_lava_chicken", "Music Disc Lava Chicken"},
        {ItemTypeIds::MUSIC_DISC_MALL, "minecraft:music_disc_mall", "Music Disc Mall"},
        {ItemTypeIds::MUSIC_DISC_MELLOHI, "minecraft:music_disc_mellohi", "Music Disc Mellohi"},
        {ItemTypeIds::MUSIC_DISC_OTHERSIDE, "minecraft:music_disc_otherside", "Music Disc Otherside"},
        {ItemTypeIds::MUSIC_DISC_PIGSTEP, "minecraft:music_disc_pigstep", "Music Disc Pigstep"},
        {ItemTypeIds::MUSIC_DISC_PRECIPICE, "minecraft:music_disc_precipice", "Music Disc Precipice"},
        {ItemTypeIds::MUSIC_DISC_RELIC, "minecraft:music_disc_relic", "Music Disc Relic"},
        {ItemTypeIds::MUSIC_DISC_STAL, "minecraft:music_disc_stal", "Music Disc Stal"},
        {ItemTypeIds::MUSIC_DISC_STRAD, "minecraft:music_disc_strad", "Music Disc Strad"},
        {ItemTypeIds::MUSIC_DISC_TEARS, "minecraft:music_disc_tears", "Music Disc Tears"},
        {ItemTypeIds::MUSIC_DISC_WAIT, "minecraft:music_disc_wait", "Music Disc Wait"},
        {ItemTypeIds::MUSIC_DISC_WARD, "minecraft:music_disc_ward", "Music Disc Ward"},
        {ItemTypeIds::MUTTON, "minecraft:mutton", "Mutton"},
        {ItemTypeIds::NAME_TAG, "minecraft:name_tag", "Name Tag"},
        {ItemTypeIds::NAUTILUS_SHELL, "minecraft:nautilus_shell", "Nautilus Shell"},
        {ItemTypeIds::NAUTILUS_SPAWN_EGG, "minecraft:nautilus_spawn_egg", "Nautilus Spawn Egg"},
        {ItemTypeIds::NETHER_STAR, "minecraft:nether_star", "Nether Star"},
        {ItemTypeIds::NETHERBRICK, "minecraft:netherbrick", "Netherbrick"},
        {ItemTypeIds::NETHERITE_AXE, "minecraft:netherite_axe", "Netherite Axe", ToolType::Axe, 7, 7},
        {ItemTypeIds::NETHERITE_BOOTS, "minecraft:netherite_boots", "Netherite Boots", ToolType::None, 0, 0, ArmorSlot::Feet, 7, 3, 3},
        {ItemTypeIds::NETHERITE_CHESTPLATE, "minecraft:netherite_chestplate", "Netherite Chestplate", ToolType::None, 0, 0, ArmorSlot::Chest, 7, 8, 3},
        {ItemTypeIds::NETHERITE_HELMET, "minecraft:netherite_helmet", "Netherite Helmet", ToolType::None, 0, 0, ArmorSlot::Head, 7, 3, 3},
        {ItemTypeIds::NETHERITE_HOE, "minecraft:netherite_hoe", "Netherite Hoe", ToolType::Hoe, 7, 6},
        {ItemTypeIds::NETHERITE_HORSE_ARMOR, "minecraft:netherite_horse_armor", "Netherite Horse Armor"},
        {ItemTypeIds::NETHERITE_INGOT, "minecraft:netherite_ingot", "Netherite Ingot"},
        {ItemTypeIds::NETHERITE_LEGGINGS, "minecraft:netherite_leggings", "Netherite Leggings", ToolType::None, 0, 0, ArmorSlot::Legs, 7, 6, 3},
        {ItemTypeIds::NETHERITE_NAUTILUS_ARMOR, "minecraft:netherite_nautilus_armor", "Netherite Nautilus Armor", ToolType::None, 7},
        {ItemTypeIds::NETHERITE_PICKAXE, "minecraft:netherite_pickaxe", "Netherite Pickaxe", ToolType::Pickaxe, 7, 6},
        {ItemTypeIds::NETHERITE_SCRAP, "minecraft:netherite_scrap", "Netherite Scrap"},
        {ItemTypeIds::NETHERITE_SHOVEL, "minecraft:netherite_shovel", "Netherite Shovel", ToolType::Shovel, 7, 5},
        {ItemTypeIds::NETHERITE_SPEAR, "minecraft:netherite_spear", "Netherite Spear", ToolType::None, 7},
        {ItemTypeIds::NETHERITE_SWORD, "minecraft:netherite_sword", "Netherite Sword", ToolType::Sword, 7, 8},
        {ItemTypeIds::NETHERITE_UPGRADE_SMITHING_TEMPLATE, "minecraft:netherite_upgrade_smithing_template", "Netherite Upgrade Smithing Template"},
        {ItemTypeIds::NPC_SPAWN_EGG, "minecraft:npc_spawn_egg", "Npc Spawn Egg"},
        {ItemTypeIds::OAK_BOAT, "minecraft:oak_boat", "Oak Boat"},
        {ItemTypeIds::OAK_CHEST_BOAT, "minecraft:oak_chest_boat", "Oak Chest Boat"},
        {ItemTypeIds::OAK_HANGING_SIGN, "minecraft:oak_hanging_sign", "Oak Hanging Sign"},
        {ItemTypeIds::OAK_SIGN, "minecraft:oak_sign", "Oak Sign"},
        {ItemTypeIds::OCELOT_SPAWN_EGG, "minecraft:ocelot_spawn_egg", "Ocelot Spawn Egg"},
        {ItemTypeIds::OMINOUS_BOTTLE, "minecraft:ominous_bottle", "Ominous Bottle"},
        {ItemTypeIds::OMINOUS_TRIAL_KEY, "minecraft:ominous_trial_key", "Ominous Trial Key"},
        {ItemTypeIds::ORANGE_BUNDLE, "minecraft:orange_bundle", "Orange Bundle"},
        {ItemTypeIds::ORANGE_CUSHION, "minecraft:orange_cushion", "Orange Cushion"},
        {ItemTypeIds::ORANGE_DYE, "minecraft:orange_dye", "Orange Dye"},
        {ItemTypeIds::ORANGE_HARNESS, "minecraft:orange_harness", "Orange Harness"},
        {ItemTypeIds::OXIDIZED_COPPER_DOOR, "minecraft:oxidized_copper_door", "Oxidized Copper Door"},
        {ItemTypeIds::PAINTING, "minecraft:painting", "Painting"},
        {ItemTypeIds::PALE_OAK_BOAT, "minecraft:pale_oak_boat", "Pale Oak Boat"},
        {ItemTypeIds::PALE_OAK_CHEST_BOAT, "minecraft:pale_oak_chest_boat", "Pale Oak Chest Boat"},
        {ItemTypeIds::PALE_OAK_DOOR, "minecraft:pale_oak_door", "Pale Oak Door"},
        {ItemTypeIds::PALE_OAK_HANGING_SIGN, "minecraft:pale_oak_hanging_sign", "Pale Oak Hanging Sign"},
        {ItemTypeIds::PALE_OAK_SIGN, "minecraft:pale_oak_sign", "Pale Oak Sign"},
        {ItemTypeIds::PANDA_SPAWN_EGG, "minecraft:panda_spawn_egg", "Panda Spawn Egg"},
        {ItemTypeIds::PAPER, "minecraft:paper", "Paper"},
        {ItemTypeIds::PARCHED_SPAWN_EGG, "minecraft:parched_spawn_egg", "Parched Spawn Egg"},
        {ItemTypeIds::PARROT_SPAWN_EGG, "minecraft:parrot_spawn_egg", "Parrot Spawn Egg"},
        {ItemTypeIds::PHANTOM_MEMBRANE, "minecraft:phantom_membrane", "Phantom Membrane"},
        {ItemTypeIds::PHANTOM_SPAWN_EGG, "minecraft:phantom_spawn_egg", "Phantom Spawn Egg"},
        {ItemTypeIds::PIG_SPAWN_EGG, "minecraft:pig_spawn_egg", "Pig Spawn Egg"},
        {ItemTypeIds::PIGLIN_BANNER_PATTERN, "minecraft:piglin_banner_pattern", "Piglin Banner Pattern"},
        {ItemTypeIds::PIGLIN_BRUTE_SPAWN_EGG, "minecraft:piglin_brute_spawn_egg", "Piglin Brute Spawn Egg"},
        {ItemTypeIds::PIGLIN_SPAWN_EGG, "minecraft:piglin_spawn_egg", "Piglin Spawn Egg"},
        {ItemTypeIds::PILLAGER_SPAWN_EGG, "minecraft:pillager_spawn_egg", "Pillager Spawn Egg"},
        {ItemTypeIds::PINK_BUNDLE, "minecraft:pink_bundle", "Pink Bundle"},
        {ItemTypeIds::PINK_CUSHION, "minecraft:pink_cushion", "Pink Cushion"},
        {ItemTypeIds::PINK_DYE, "minecraft:pink_dye", "Pink Dye"},
        {ItemTypeIds::PINK_HARNESS, "minecraft:pink_harness", "Pink Harness"},
        {ItemTypeIds::PITCHER_POD, "minecraft:pitcher_pod", "Pitcher Pod"},
        {ItemTypeIds::PLANKS, "minecraft:planks", "Planks"},
        {ItemTypeIds::PLENTY_POTTERY_SHERD, "minecraft:plenty_pottery_sherd", "Plenty Pottery Sherd"},
        {ItemTypeIds::POISONOUS_POTATO, "minecraft:poisonous_potato", "Poisonous Potato"},
        {ItemTypeIds::POLAR_BEAR_SPAWN_EGG, "minecraft:polar_bear_spawn_egg", "Polar Bear Spawn Egg"},
        {ItemTypeIds::POPLAR_BOAT, "minecraft:poplar_boat", "Poplar Boat"},
        {ItemTypeIds::POPLAR_CHEST_BOAT, "minecraft:poplar_chest_boat", "Poplar Chest Boat"},
        {ItemTypeIds::POPLAR_DOOR, "minecraft:poplar_door", "Poplar Door"},
        {ItemTypeIds::POPLAR_HANGING_SIGN, "minecraft:poplar_hanging_sign", "Poplar Hanging Sign"},
        {ItemTypeIds::POPLAR_SIGN, "minecraft:poplar_sign", "Poplar Sign"},
        {ItemTypeIds::POPPED_CHORUS_FRUIT, "minecraft:popped_chorus_fruit", "Popped Chorus Fruit"},
        {ItemTypeIds::PORKCHOP, "minecraft:porkchop", "Porkchop"},
        {ItemTypeIds::POTATO, "minecraft:potato", "Potato"},
        {ItemTypeIds::POTION, "minecraft:potion", "Potion"},
        {ItemTypeIds::POWDER_SNOW_BUCKET, "minecraft:powder_snow_bucket", "Powder Snow Bucket"},
        {ItemTypeIds::PRISMARINE_CRYSTALS, "minecraft:prismarine_crystals", "Prismarine Crystals"},
        {ItemTypeIds::PRISMARINE_SHARD, "minecraft:prismarine_shard", "Prismarine Shard"},
        {ItemTypeIds::PRIZE_POTTERY_SHERD, "minecraft:prize_pottery_sherd", "Prize Pottery Sherd"},
        {ItemTypeIds::PUFFERFISH, "minecraft:pufferfish", "Pufferfish"},
        {ItemTypeIds::PUFFERFISH_BUCKET, "minecraft:pufferfish_bucket", "Pufferfish Bucket"},
        {ItemTypeIds::PUFFERFISH_SPAWN_EGG, "minecraft:pufferfish_spawn_egg", "Pufferfish Spawn Egg"},
        {ItemTypeIds::PUMPKIN_PIE, "minecraft:pumpkin_pie", "Pumpkin Pie"},
        {ItemTypeIds::PUMPKIN_SEEDS, "minecraft:pumpkin_seeds", "Pumpkin Seeds"},
        {ItemTypeIds::PURPLE_BUNDLE, "minecraft:purple_bundle", "Purple Bundle"},
        {ItemTypeIds::PURPLE_CUSHION, "minecraft:purple_cushion", "Purple Cushion"},
        {ItemTypeIds::PURPLE_DYE, "minecraft:purple_dye", "Purple Dye"},
        {ItemTypeIds::PURPLE_HARNESS, "minecraft:purple_harness", "Purple Harness"},
        {ItemTypeIds::QUARTZ, "minecraft:quartz", "Quartz"},
        {ItemTypeIds::RABBIT, "minecraft:rabbit", "Rabbit"},
        {ItemTypeIds::RABBIT_FOOT, "minecraft:rabbit_foot", "Rabbit's Foot"},
        {ItemTypeIds::RABBIT_HIDE, "minecraft:rabbit_hide", "Rabbit Hide"},
        {ItemTypeIds::RABBIT_SPAWN_EGG, "minecraft:rabbit_spawn_egg", "Rabbit Spawn Egg"},
        {ItemTypeIds::RABBIT_STEW, "minecraft:rabbit_stew", "Rabbit Stew"},
        {ItemTypeIds::RAISER_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:raiser_armor_trim_smithing_template", "Raiser Armor Trim Smithing Template"},
        {ItemTypeIds::RAPID_FERTILIZER, "minecraft:rapid_fertilizer", "Rapid Fertilizer"},
        {ItemTypeIds::RAVAGER_SPAWN_EGG, "minecraft:ravager_spawn_egg", "Ravager Spawn Egg"},
        {ItemTypeIds::RAW_COPPER, "minecraft:raw_copper", "Raw Copper"},
        {ItemTypeIds::RAW_GOLD, "minecraft:raw_gold", "Raw Gold"},
        {ItemTypeIds::RAW_IRON, "minecraft:raw_iron", "Raw Iron"},
        {ItemTypeIds::RECOVERY_COMPASS, "minecraft:recovery_compass", "Recovery Compass"},
        {ItemTypeIds::RED_BUNDLE, "minecraft:red_bundle", "Red Bundle"},
        {ItemTypeIds::RED_CUSHION, "minecraft:red_cushion", "Red Cushion"},
        {ItemTypeIds::RED_DYE, "minecraft:red_dye", "Red Dye"},
        {ItemTypeIds::RED_FLOWER, "minecraft:red_flower", "Red Flower"},
        {ItemTypeIds::RED_HARNESS, "minecraft:red_harness", "Red Harness"},
        {ItemTypeIds::REDSTONE, "minecraft:redstone", "Redstone"},
        {ItemTypeIds::REPEATER, "minecraft:repeater", "Repeater"},
        {ItemTypeIds::RESIN_BRICK, "minecraft:resin_brick", "Resin Brick"},
        {ItemTypeIds::RIB_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:rib_armor_trim_smithing_template", "Rib Armor Trim Smithing Template"},
        {ItemTypeIds::ROTTEN_FLESH, "minecraft:rotten_flesh", "Rotten Flesh"},
        {ItemTypeIds::SADDLE, "minecraft:saddle", "Saddle"},
        {ItemTypeIds::SALMON, "minecraft:salmon", "Salmon"},
        {ItemTypeIds::SALMON_BUCKET, "minecraft:salmon_bucket", "Salmon Bucket"},
        {ItemTypeIds::SALMON_SPAWN_EGG, "minecraft:salmon_spawn_egg", "Salmon Spawn Egg"},
        {ItemTypeIds::SAPLING, "minecraft:sapling", "Sapling"},
        {ItemTypeIds::SCRAPE_POTTERY_SHERD, "minecraft:scrape_pottery_sherd", "Scrape Pottery Sherd"},
        {ItemTypeIds::SENTRY_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:sentry_armor_trim_smithing_template", "Sentry Armor Trim Smithing Template"},
        {ItemTypeIds::SHAPER_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:shaper_armor_trim_smithing_template", "Shaper Armor Trim Smithing Template"},
        {ItemTypeIds::SHEAF_POTTERY_SHERD, "minecraft:sheaf_pottery_sherd", "Sheaf Pottery Sherd"},
        {ItemTypeIds::SHEARS, "minecraft:shears", "Shears", ToolType::Shears},
        {ItemTypeIds::SHEEP_SPAWN_EGG, "minecraft:sheep_spawn_egg", "Sheep Spawn Egg"},
        {ItemTypeIds::SHELTER_POTTERY_SHERD, "minecraft:shelter_pottery_sherd", "Shelter Pottery Sherd"},
        {ItemTypeIds::SHIELD, "minecraft:shield", "Shield"},
        {ItemTypeIds::SHULKER_BOX, "minecraft:shulker_box", "Shulker Box"},
        {ItemTypeIds::SHULKER_SHELL, "minecraft:shulker_shell", "Shulker Shell"},
        {ItemTypeIds::SHULKER_SPAWN_EGG, "minecraft:shulker_spawn_egg", "Shulker Spawn Egg"},
        {ItemTypeIds::SILENCE_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:silence_armor_trim_smithing_template", "Silence Armor Trim Smithing Template"},
        {ItemTypeIds::SILVERFISH_SPAWN_EGG, "minecraft:silverfish_spawn_egg", "Silverfish Spawn Egg"},
        {ItemTypeIds::SKELETON_HORSE_SPAWN_EGG, "minecraft:skeleton_horse_spawn_egg", "Skeleton Horse Spawn Egg"},
        {ItemTypeIds::SKELETON_SPAWN_EGG, "minecraft:skeleton_spawn_egg", "Skeleton Spawn Egg"},
        {ItemTypeIds::SKULL, "minecraft:skull", "Skull"},
        {ItemTypeIds::SKULL_BANNER_PATTERN, "minecraft:skull_banner_pattern", "Skull Banner Pattern"},
        {ItemTypeIds::SKULL_POTTERY_SHERD, "minecraft:skull_pottery_sherd", "Skull Pottery Sherd"},
        {ItemTypeIds::SLIME_BALL, "minecraft:slime_ball", "Slime Ball"},
        {ItemTypeIds::SLIME_SPAWN_EGG, "minecraft:slime_spawn_egg", "Slime Spawn Egg"},
        {ItemTypeIds::SNIFFER_SPAWN_EGG, "minecraft:sniffer_spawn_egg", "Sniffer Spawn Egg"},
        {ItemTypeIds::SNORT_POTTERY_SHERD, "minecraft:snort_pottery_sherd", "Snort Pottery Sherd"},
        {ItemTypeIds::SNOUT_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:snout_armor_trim_smithing_template", "Snout Armor Trim Smithing Template"},
        {ItemTypeIds::SNOW_GOLEM_SPAWN_EGG, "minecraft:snow_golem_spawn_egg", "Snow Golem Spawn Egg"},
        {ItemTypeIds::SNOWBALL, "minecraft:snowball", "Snowball"},
        {ItemTypeIds::SPARKLER, "minecraft:sparkler", "Sparkler"},
        {ItemTypeIds::SPAWN_EGG, "minecraft:spawn_egg", "Spawn Egg"},
        {ItemTypeIds::SPIDER_EYE, "minecraft:spider_eye", "Spider Eye"},
        {ItemTypeIds::SPIDER_SPAWN_EGG, "minecraft:spider_spawn_egg", "Spider Spawn Egg"},
        {ItemTypeIds::SPIRE_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:spire_armor_trim_smithing_template", "Spire Armor Trim Smithing Template"},
        {ItemTypeIds::SPLASH_POTION, "minecraft:splash_potion", "Splash Potion"},
        {ItemTypeIds::SPRUCE_BOAT, "minecraft:spruce_boat", "Spruce Boat"},
        {ItemTypeIds::SPRUCE_CHEST_BOAT, "minecraft:spruce_chest_boat", "Spruce Chest Boat"},
        {ItemTypeIds::SPRUCE_HANGING_SIGN, "minecraft:spruce_hanging_sign", "Spruce Hanging Sign"},
        {ItemTypeIds::SPRUCE_SIGN, "minecraft:spruce_sign", "Spruce Sign"},
        {ItemTypeIds::SPYGLASS, "minecraft:spyglass", "Spyglass"},
        {ItemTypeIds::SQUID_SPAWN_EGG, "minecraft:squid_spawn_egg", "Squid Spawn Egg"},
        {ItemTypeIds::STAINED_GLASS, "minecraft:stained_glass", "Stained Glass"},
        {ItemTypeIds::STAINED_GLASS_PANE, "minecraft:stained_glass_pane", "Stained Glass Pane"},
        {ItemTypeIds::STAINED_HARDENED_CLAY, "minecraft:stained_hardened_clay", "Stained Hardened Clay"},
        {ItemTypeIds::STICK, "minecraft:stick", "Stick"},
        {ItemTypeIds::STONE_AXE, "minecraft:stone_axe", "Stone Axe", ToolType::Axe, 3, 4},
        {ItemTypeIds::STONE_BLOCK_SLAB, "minecraft:stone_block_slab", "Stone Block Slab"},
        {ItemTypeIds::STONE_BLOCK_SLAB2, "minecraft:stone_block_slab2", "Stone Block Slab2"},
        {ItemTypeIds::STONE_BLOCK_SLAB3, "minecraft:stone_block_slab3", "Stone Block Slab3"},
        {ItemTypeIds::STONE_BLOCK_SLAB4, "minecraft:stone_block_slab4", "Stone Block Slab4"},
        {ItemTypeIds::STONE_HOE, "minecraft:stone_hoe", "Stone Hoe", ToolType::Hoe, 3, 3},
        {ItemTypeIds::STONE_PICKAXE, "minecraft:stone_pickaxe", "Stone Pickaxe", ToolType::Pickaxe, 3, 3},
        {ItemTypeIds::STONE_SHOVEL, "minecraft:stone_shovel", "Stone Shovel", ToolType::Shovel, 3, 2},
        {ItemTypeIds::STONE_SPEAR, "minecraft:stone_spear", "Stone Spear", ToolType::None, 3},
        {ItemTypeIds::STONE_SWORD, "minecraft:stone_sword", "Stone Sword", ToolType::Sword, 3, 5},
        {ItemTypeIds::STONEBRICK, "minecraft:stonebrick", "Stonebrick"},
        {ItemTypeIds::STRAY_SPAWN_EGG, "minecraft:stray_spawn_egg", "Stray Spawn Egg"},
        {ItemTypeIds::STRIDER_SPAWN_EGG, "minecraft:strider_spawn_egg", "Strider Spawn Egg"},
        {ItemTypeIds::STRING, "minecraft:string", "String"},
        {ItemTypeIds::SUGAR, "minecraft:sugar", "Sugar"},
        {ItemTypeIds::SUGAR_CANE, "minecraft:sugar_cane", "Sugar Cane"},
        {ItemTypeIds::SULFUR_CUBE_BUCKET, "minecraft:sulfur_cube_bucket", "Sulfur Cube Bucket"},
        {ItemTypeIds::SULFUR_CUBE_SPAWN_EGG, "minecraft:sulfur_cube_spawn_egg", "Sulfur Cube Spawn Egg"},
        {ItemTypeIds::SUSPICIOUS_STEW, "minecraft:suspicious_stew", "Suspicious Stew"},
        {ItemTypeIds::SWEET_BERRIES, "minecraft:sweet_berries", "Sweet Berries"},
        {ItemTypeIds::TADPOLE_BUCKET, "minecraft:tadpole_bucket", "Tadpole Bucket"},
        {ItemTypeIds::TADPOLE_SPAWN_EGG, "minecraft:tadpole_spawn_egg", "Tadpole Spawn Egg"},
        {ItemTypeIds::TALLGRASS, "minecraft:tallgrass", "Tallgrass"},
        {ItemTypeIds::TIDE_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:tide_armor_trim_smithing_template", "Tide Armor Trim Smithing Template"},
        {ItemTypeIds::TNT_MINECART, "minecraft:tnt_minecart", "Tnt Minecart"},
        {ItemTypeIds::TORCHFLOWER_SEEDS, "minecraft:torchflower_seeds", "Torchflower Seeds"},
        {ItemTypeIds::TOTEM_OF_UNDYING, "minecraft:totem_of_undying", "Totem Of Undying"},
        {ItemTypeIds::TRADER_LLAMA_SPAWN_EGG, "minecraft:trader_llama_spawn_egg", "Trader Llama Spawn Egg"},
        {ItemTypeIds::TRIAL_KEY, "minecraft:trial_key", "Trial Key"},
        {ItemTypeIds::TRIDENT, "minecraft:trident", "Trident", ToolType::None, 0, 8},
        {ItemTypeIds::TROPICAL_FISH, "minecraft:tropical_fish", "Tropical Fish"},
        {ItemTypeIds::TROPICAL_FISH_BUCKET, "minecraft:tropical_fish_bucket", "Tropical Fish Bucket"},
        {ItemTypeIds::TROPICAL_FISH_SPAWN_EGG, "minecraft:tropical_fish_spawn_egg", "Tropical Fish Spawn Egg"},
        {ItemTypeIds::TURTLE_HELMET, "minecraft:turtle_helmet", "Turtle Shell", ToolType::None, 0, 0, ArmorSlot::Head, 1000, 2, 0},
        {ItemTypeIds::TURTLE_SCUTE, "minecraft:turtle_scute", "Turtle Scute"},
        {ItemTypeIds::TURTLE_SPAWN_EGG, "minecraft:turtle_spawn_egg", "Turtle Spawn Egg"},
        {ItemTypeIds::VEX_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:vex_armor_trim_smithing_template", "Vex Armor Trim Smithing Template"},
        {ItemTypeIds::VEX_SPAWN_EGG, "minecraft:vex_spawn_egg", "Vex Spawn Egg"},
        {ItemTypeIds::VILLAGER_SPAWN_EGG, "minecraft:villager_spawn_egg", "Villager Spawn Egg"},
        {ItemTypeIds::VINDICATOR_SPAWN_EGG, "minecraft:vindicator_spawn_egg", "Vindicator Spawn Egg"},
        {ItemTypeIds::WANDERING_TRADER_SPAWN_EGG, "minecraft:wandering_trader_spawn_egg", "Wandering Trader Spawn Egg"},
        {ItemTypeIds::WARD_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:ward_armor_trim_smithing_template", "Ward Armor Trim Smithing Template"},
        {ItemTypeIds::WARDEN_SPAWN_EGG, "minecraft:warden_spawn_egg", "Warden Spawn Egg"},
        {ItemTypeIds::WARPED_FUNGUS_ON_A_STICK, "minecraft:warped_fungus_on_a_stick", "Warped Fungus On A Stick"},
        {ItemTypeIds::WARPED_HANGING_SIGN, "minecraft:warped_hanging_sign", "Warped Hanging Sign"},
        {ItemTypeIds::WARPED_SIGN, "minecraft:warped_sign", "Warped Sign"},
        {ItemTypeIds::WATER_BUCKET, "minecraft:water_bucket", "Water Bucket"},
        {ItemTypeIds::WAXED_COPPER_DOOR, "minecraft:waxed_copper_door", "Waxed Copper Door"},
        {ItemTypeIds::WAXED_EXPOSED_COPPER_DOOR, "minecraft:waxed_exposed_copper_door", "Waxed Exposed Copper Door"},
        {ItemTypeIds::WAXED_OXIDIZED_COPPER_DOOR, "minecraft:waxed_oxidized_copper_door", "Waxed Oxidized Copper Door"},
        {ItemTypeIds::WAXED_WEATHERED_COPPER_DOOR, "minecraft:waxed_weathered_copper_door", "Waxed Weathered Copper Door"},
        {ItemTypeIds::WAYFINDER_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:wayfinder_armor_trim_smithing_template", "Wayfinder Armor Trim Smithing Template"},
        {ItemTypeIds::WEATHERED_COPPER_DOOR, "minecraft:weathered_copper_door", "Weathered Copper Door"},
        {ItemTypeIds::WHEAT_SEEDS, "minecraft:wheat_seeds", "Wheat Seeds"},
        {ItemTypeIds::WHITE_BUNDLE, "minecraft:white_bundle", "White Bundle"},
        {ItemTypeIds::WHITE_CUSHION, "minecraft:white_cushion", "White Cushion"},
        {ItemTypeIds::WHITE_DYE, "minecraft:white_dye", "White Dye"},
        {ItemTypeIds::WHITE_HARNESS, "minecraft:white_harness", "White Harness"},
        {ItemTypeIds::WILD_ARMOR_TRIM_SMITHING_TEMPLATE, "minecraft:wild_armor_trim_smithing_template", "Wild Armor Trim Smithing Template"},
        {ItemTypeIds::WIND_CHARGE, "minecraft:wind_charge", "Wind Charge"},
        {ItemTypeIds::WITCH_SPAWN_EGG, "minecraft:witch_spawn_egg", "Witch Spawn Egg"},
        {ItemTypeIds::WITHER_SKELETON_SPAWN_EGG, "minecraft:wither_skeleton_spawn_egg", "Wither Skeleton Spawn Egg"},
        {ItemTypeIds::WITHER_SPAWN_EGG, "minecraft:wither_spawn_egg", "Wither Spawn Egg"},
        {ItemTypeIds::WOLF_ARMOR, "minecraft:wolf_armor", "Wolf Armor"},
        {ItemTypeIds::WOLF_SPAWN_EGG, "minecraft:wolf_spawn_egg", "Wolf Spawn Egg"},
        {ItemTypeIds::WOOD, "minecraft:wood", "Wood"},
        {ItemTypeIds::WOODEN_AXE, "minecraft:wooden_axe", "Wooden Axe", ToolType::Axe, 1, 3},
        {ItemTypeIds::WOODEN_HOE, "minecraft:wooden_hoe", "Wooden Hoe", ToolType::Hoe, 1, 2},
        {ItemTypeIds::WOODEN_PICKAXE, "minecraft:wooden_pickaxe", "Wooden Pickaxe", ToolType::Pickaxe, 1, 2},
        {ItemTypeIds::WOODEN_SHOVEL, "minecraft:wooden_shovel", "Wooden Shovel", ToolType::Shovel, 1, 1},
        {ItemTypeIds::WOODEN_SLAB, "minecraft:wooden_slab", "Wooden Slab"},
        {ItemTypeIds::WOODEN_SPEAR, "minecraft:wooden_spear", "Wooden Spear", ToolType::None, 1},
        {ItemTypeIds::WOODEN_SWORD, "minecraft:wooden_sword", "Wooden Sword", ToolType::Sword, 1, 4},
        {ItemTypeIds::WOOL, "minecraft:wool", "Wool"},
        {ItemTypeIds::WRITABLE_BOOK, "minecraft:writable_book", "Book & Quill"},
        {ItemTypeIds::WRITTEN_BOOK, "minecraft:written_book", "Written Book"},
        {ItemTypeIds::YELLOW_BUNDLE, "minecraft:yellow_bundle", "Yellow Bundle"},
        {ItemTypeIds::YELLOW_CUSHION, "minecraft:yellow_cushion", "Yellow Cushion"},
        {ItemTypeIds::YELLOW_DYE, "minecraft:yellow_dye", "Yellow Dye"},
        {ItemTypeIds::YELLOW_HARNESS, "minecraft:yellow_harness", "Yellow Harness"},
        {ItemTypeIds::ZOGLIN_SPAWN_EGG, "minecraft:zoglin_spawn_egg", "Zoglin Spawn Egg"},
        {ItemTypeIds::ZOMBIE_HORSE_SPAWN_EGG, "minecraft:zombie_horse_spawn_egg", "Zombie Horse Spawn Egg"},
        {ItemTypeIds::ZOMBIE_NAUTILUS_SPAWN_EGG, "minecraft:zombie_nautilus_spawn_egg", "Zombie Nautilus Spawn Egg"},
        {ItemTypeIds::ZOMBIE_PIGMAN_SPAWN_EGG, "minecraft:zombie_pigman_spawn_egg", "Zombie Pigman Spawn Egg"},
        {ItemTypeIds::ZOMBIE_SPAWN_EGG, "minecraft:zombie_spawn_egg", "Zombie Spawn Egg"},
        {ItemTypeIds::ZOMBIE_VILLAGER_SPAWN_EGG, "minecraft:zombie_villager_spawn_egg", "Zombie Villager Spawn Egg"},
        {ItemTypeIds::MUSIC_DISC_FLURRY, "minecraft:music_disc_flurry", "Music Disc Flurry"},
};

// left out of the game's item data and not stacking to 64: the written book and names of older versions
const std::pair<const char *, int32_t> gOtherStackSizes[] = {
        {"minecraft:banner_pattern", 1},
        {"minecraft:boat", 1},
        {"minecraft:chest_boat", 1},
        {"minecraft:shulker_box", 1},
        {"minecraft:written_book", 16},
};

// flags the game sets in code: its item data has them only for the items made of components
const char *const gFireResistantItems[] = {
        "minecraft:ancient_debris",
        "minecraft:netherite_axe",
        "minecraft:netherite_block",
        "minecraft:netherite_boots",
        "minecraft:netherite_chestplate",
        "minecraft:netherite_helmet",
        "minecraft:netherite_hoe",
        "minecraft:netherite_horse_armor",
        "minecraft:netherite_ingot",
        "minecraft:netherite_leggings",
        "minecraft:netherite_nautilus_armor",
        "minecraft:netherite_pickaxe",
        "minecraft:netherite_scrap",
        "minecraft:netherite_shovel",
        "minecraft:netherite_sword",
};

const char *const gOffHandItems[] = {
        "minecraft:arrow",
        "minecraft:empty_map",
        "minecraft:filled_map",
        "minecraft:firework_rocket",
        "minecraft:nautilus_shell",
        "minecraft:shield",
        "minecraft:totem_of_undying",
};

struct GameProperties {
    int32_t mMaxStackSize = 64;
    int32_t mMaxDurability = 0;
    std::string mCooldownCategory;
    int32_t mCooldownTicks = 0;
};

using GamePropertiesMap = std::unordered_map<std::string, GameProperties>;

int32_t integerIn(const json::Value &value, const char *key, int32_t fallback) {
    const json::Value *member = value.get(key);
    return member == nullptr ? fallback : member->integer(fallback);
}

GamePropertiesMap loadGameProperties() {
    GamePropertiesMap properties;
    for (const auto &[identifier, stackSize]: gOtherStackSizes)
        properties[identifier].mMaxStackSize = stackSize;

    const std::unique_ptr<json::Value> root = json::parse(FalconItemData::kItemPropertiesJson);
    const json::Value *items = root == nullptr ? nullptr : root->get("items");
    if (items == nullptr || !items->isArray()) {
        LOG_WARN(LogAreaID::Server, "Failed to parse the embedded item properties");
        return properties;
    }

    for (const std::unique_ptr<json::Value> &item: items->mArray) {
        const json::Value *identifier = item->get("id");
        if (identifier == nullptr)
            continue;

        GameProperties &entry = properties[identifier->string()];
        entry.mMaxStackSize = integerIn(*item, "max_stack_size", entry.mMaxStackSize);
        entry.mMaxDurability = integerIn(*item, "max_durability", 0);
        const json::Value *cooldown = item->get("cooldown");
        if (cooldown != nullptr && cooldown->get("category") != nullptr) {
            entry.mCooldownCategory = cooldown->get("category")->string();
            entry.mCooldownTicks = integerIn(*cooldown, "ticks", 0);
        }
    }
    return properties;
}

const GamePropertiesMap &gameProperties() {
    static const GamePropertiesMap properties = loadGameProperties();
    return properties;
}

// a number of the game's data is a byte, a short, an int or a float as its definition wrote it
float numberIn(const Tag &component, const char *key, float fallback = 0.0f) {
    const Tag *value = component.get(key);
    if (value == nullptr)
        return fallback;
    switch (value->getType()) {
        case Tag::Type::Byte:
            return (float) value->asByte();
        case Tag::Type::Short:
            return (float) value->asShort();
        case Tag::Type::Int:
            return (float) value->asInt();
        case Tag::Type::Float:
            return value->asFloat();
        default:
            return fallback;
    }
}

std::vector<ItemData> loadTable() {
    std::vector<ItemData> table;
    table.reserve(std::size(gItemRows));
    for (const ItemRow &row: gItemRows) {
        ItemData data{};
        data.mTypeId = row.mTypeId;
        data.mIdentifier = row.mIdentifier;
        data.mName = row.mName;
        data.mMaxStackSize = 64;
        data.mToolType = row.mToolType;
        data.mToolTier = row.mToolTier;
        data.mHarvestLevel = row.mToolTier;
        data.mArmorSlot = row.mArmorSlot;
        data.mArmorTier = row.mArmorTier;
        data.mArmorPoints = row.mArmorPoints;
        data.mArmorToughness = row.mArmorToughness;

        const auto properties = gameProperties().find(row.mIdentifier);
        if (properties != gameProperties().end()) {
            data.mMaxStackSize = properties->second.mMaxStackSize;
            data.mMaxDurability = properties->second.mMaxDurability;
        }

        const Tag *damage = ItemNetworkIdTable::findComponent(row.mIdentifier, "minecraft:damage");
        const int32_t own = damage == nullptr ? row.mDamage : (int32_t) numberIn(*damage, "value");
        data.mAttackDamage = own > 0 ? own + ItemData::EMPTY_HAND_DAMAGE : 0;
        table.push_back(data);
    }
    return table;
}

const std::vector<ItemData> &table() {
    static const std::vector<ItemData> loaded = loadTable();
    return loaded;
}

void addTableComponents(ItemComponents &out, const ItemData &data) {
    out.emplace<DisplayNameItemComponent>().mValue = data.mName;
    out.emplace<MaxStackSizeItemComponent>().mValue = data.mMaxStackSize;
    out.emplace<DamageItemComponent>().mDamage = data.mAttackDamage;

    if (data.mMaxDurability > 0)
        out.emplace<DurabilityItemComponent>().mMaxDurability = data.mMaxDurability;

    if (data.mToolType != ToolType::None) {
        auto &digger = out.emplace<DiggerItemComponent>();
        digger.mToolType = data.mToolType;
        digger.mTier = data.mToolTier;
        digger.mHarvestLevel = data.mHarvestLevel;
    }

    if (data.mArmorSlot != ArmorSlot::None) {
        auto &armor = out.emplace<ArmorItemComponent>();
        armor.mSlot = data.mArmorSlot;
        armor.mTier = data.mArmorTier;
        armor.mPoints = data.mArmorPoints;
        armor.mToughness = data.mArmorToughness;

        out.emplace<WearableItemComponent>().mSlot = data.mArmorSlot;
    }
}

void addFood(ItemComponents &out, const Tag &source) {
    auto &food = out.emplace<FoodItemComponent>();
    food.mNutrition = (int32_t) numberIn(source, "nutrition");
    food.mSaturationModifier = numberIn(source, "saturation_modifier");
    food.mCanAlwaysEat = numberIn(source, "can_always_eat") != 0.0f;
    food.mUsingConvertsTo = source.getString("using_converts_to");

    const Tag *effects = source.get("effects");
    if (effects != nullptr && effects->isList()) {
        for (const Tag &entry: effects->getList()) {
            FoodEffect effect;
            effect.mEffectId = (int32_t) numberIn(entry, "id");
            effect.mAmplifier = (int32_t) numberIn(entry, "amplifier");
            effect.mDurationTicks = (int32_t) std::lround(numberIn(entry, "duration") * TICKS_PER_SECOND);
            effect.mChance = numberIn(entry, "chance", 1.0f);
            food.addEffect(effect);
        }
    }

    const Tag *removed = source.get("remove_effects");
    if (removed != nullptr && removed->isList()) {
        for (const Tag &effect: removed->getList())
            food.mRemovedEffects.push_back(effect.asInt());
    }
}

// only what the server reads: the rest of the data is the client's
void addGameComponents(ItemComponents &out, const Tag &components) {
    if (const Tag *food = components.get("minecraft:food"))
        addFood(out, *food);

    // seconds in the component, ticks in the older form
    if (const Tag *modifiers = components.get("minecraft:use_modifiers"))
        out.emplace<UseModifiersItemComponent>().mUseDuration = numberIn(*modifiers, "use_duration");
    else if (components.get("minecraft:use_duration") != nullptr)
        out.emplace<UseModifiersItemComponent>().mUseDuration =
                numberIn(components, "minecraft:use_duration") / TICKS_PER_SECOND;

    if (const Tag *enchantable = components.get("minecraft:enchantable"))
        out.emplace<EnchantableItemComponent>().mValue = (int32_t) numberIn(*enchantable, "value");

    if (const Tag *compostable = components.get("minecraft:compostable"))
        out.emplace<CompostableItemComponent>().mChance = numberIn(*compostable, "composting_chance");

    if (const Tag *fuel = components.get("minecraft:fuel"))
        out.emplace<FuelItemComponent>().mBurnTimeTicks =
                (int32_t) std::lround(numberIn(*fuel, "duration") * TICKS_PER_SECOND);

    if (const Tag *source = components.get("minecraft:projectile")) {
        auto &projectile = out.emplace<ProjectileItemComponent>();
        // the actor and the event it spawns with: "minecraft:ice_ball<>"
        const std::string entity = source->getString("projectile_entity");
        projectile.mProjectileType = entity.substr(0, entity.find('<'));
        projectile.mMinimumCriticalPower = numberIn(*source, "minimum_critical_power");
    }

    if (const Tag *source = components.get("minecraft:throwable")) {
        auto &throwable = out.emplace<ThrowableItemComponent>();
        throwable.mLaunchPowerScale = numberIn(*source, "launch_power_scale", 1.0f);
        throwable.mMaxLaunchPower = numberIn(*source, "max_launch_power", 1.0f);
    }

    if (const Tag *limit = components.get("minecraft:storage_weight_limit"))
        out.emplace<StorageWeightLimitItemComponent>().mLimit = (int32_t) numberIn(*limit, "max_weight_limit");

    if (const Tag *modifier = components.get("minecraft:storage_weight_modifier"))
        out.emplace<StorageWeightModifierItemComponent>().mModifier = numberIn(*modifier, "weight_in_storage_item");

    if (const Tag *fireResistant = components.get("minecraft:fire_resistant"))
        out.emplace<FireResistantItemComponent>().mEnabled = numberIn(*fireResistant, "value", 1.0f) != 0.0f;

    const Tag *properties = components.get("item_properties");
    if (properties != nullptr && numberIn(*properties, "allow_off_hand") != 0.0f)
        out.emplace<AllowOffHandItemComponent>();
}

using ItemComponentsMap = std::unordered_map<std::string, ItemComponents>;

ItemComponentsMap loadComponents() {
    ItemComponentsMap components;
    for (const ItemData &data: table())
        addTableComponents(components[data.mIdentifier], data);

    for (const auto &[identifier, properties]: gameProperties()) {
        ItemComponents &item = components[identifier];
        item.emplace<MaxStackSizeItemComponent>().mValue = properties.mMaxStackSize;
        if (properties.mCooldownTicks > 0) {
            auto &cooldown = item.emplace<CooldownItemComponent>();
            cooldown.mCategory = properties.mCooldownCategory;
            cooldown.mDurationTicks = properties.mCooldownTicks;
        }
    }

    for (const char *identifier: gFireResistantItems)
        components[identifier].emplace<FireResistantItemComponent>();
    for (const char *identifier: gOffHandItems)
        components[identifier].emplace<AllowOffHandItemComponent>();

    for (size_t index = 0; index < ItemNetworkIdTable::getCount(); ++index) {
        const ItemNetworkIdEntry &entry = ItemNetworkIdTable::getEntries()[index];
        const Tag *source = entry.mComponents.get("components");
        if (source != nullptr)
            addGameComponents(components[entry.mIdentifier], *source);
    }
    return components;
}

}

const ItemData *ItemDataTable::getAll() {
    return table().data();
}

size_t ItemDataTable::getCount() {
    return table().size();
}

const ItemData &ItemDataTable::at(size_t index) {
    return table()[index];
}

const ItemData *ItemDataTable::find(const std::string &identifier) {
    static const std::unordered_map<std::string, const ItemData *> lookup = []() {
        std::unordered_map<std::string, const ItemData *> map;

        for (const ItemData &data: table())
            map[data.mIdentifier] = &data;

        return map;
    }();

    auto it = lookup.find(identifier);
    if (it == lookup.end())
        return nullptr;

    return it->second;
}

const ItemComponents &ItemDataTable::getComponents(const std::string &identifier) {
    static const ItemComponentsMap components = loadComponents();
    static const ItemComponents empty;
    static const ItemComponents packNetherite = []() {
        ItemComponents value;
        value.emplace<FireResistantItemComponent>();
        return value;
    }();

    const auto it = components.find(identifier);
    if (it != components.end())
        return it->second;

    // a pack's netherite, known by its name
    return identifier.find("netherite") != std::string::npos ? packNetherite : empty;
}
