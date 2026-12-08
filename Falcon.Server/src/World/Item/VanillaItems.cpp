#include "World/Item/VanillaItems.h"

#include "World/Item/ItemClassRegistry.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemTypeIds.h"
#include "Falcon/Plugin/PluginContentRegistry.h"

#include <atomic>
#include <unordered_map>

Item VanillaItems::AIR() {
    return Item(ItemTypeIds::AIR, "minecraft:air", "Air");
}

// each constant finds its row by name: a row added anywhere in the table moves none of them
Item VanillaItems::ACACIA_BOAT() {
    return Item(*ItemDataTable::find("minecraft:acacia_boat"));
}

Item VanillaItems::ACACIA_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:acacia_chest_boat"));
}

Item VanillaItems::ACACIA_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:acacia_hanging_sign"));
}

Item VanillaItems::ACACIA_SIGN() {
    return Item(*ItemDataTable::find("minecraft:acacia_sign"));
}

Item VanillaItems::AGENT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:agent_spawn_egg"));
}

Item VanillaItems::ALLAY_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:allay_spawn_egg"));
}

Item VanillaItems::AMETHYST_SHARD() {
    return Item(*ItemDataTable::find("minecraft:amethyst_shard"));
}

Item VanillaItems::ANGLER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:angler_pottery_sherd"));
}

Item VanillaItems::APPLE() {
    return Item(*ItemDataTable::find("minecraft:apple"));
}

Item VanillaItems::ARCHER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:archer_pottery_sherd"));
}

Item VanillaItems::ARMADILLO_SCUTE() {
    return Item(*ItemDataTable::find("minecraft:armadillo_scute"));
}

Item VanillaItems::ARMADILLO_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:armadillo_spawn_egg"));
}

Item VanillaItems::ARMOR_STAND() {
    return Item(*ItemDataTable::find("minecraft:armor_stand"));
}

Item VanillaItems::ARMS_UP_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:arms_up_pottery_sherd"));
}

Item VanillaItems::ARROW() {
    return Item(*ItemDataTable::find("minecraft:arrow"));
}

Item VanillaItems::AXOLOTL_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:axolotl_bucket"));
}

Item VanillaItems::AXOLOTL_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:axolotl_spawn_egg"));
}

Item VanillaItems::BAKED_POTATO() {
    return Item(*ItemDataTable::find("minecraft:baked_potato"));
}

Item VanillaItems::BALLOON() {
    return Item(*ItemDataTable::find("minecraft:balloon"));
}

Item VanillaItems::BAMBOO_CHEST_RAFT() {
    return Item(*ItemDataTable::find("minecraft:bamboo_chest_raft"));
}

Item VanillaItems::BAMBOO_DOOR() {
    return Item(*ItemDataTable::find("minecraft:bamboo_door"));
}

Item VanillaItems::BAMBOO_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:bamboo_hanging_sign"));
}

Item VanillaItems::BAMBOO_RAFT() {
    return Item(*ItemDataTable::find("minecraft:bamboo_raft"));
}

Item VanillaItems::BAMBOO_SIGN() {
    return Item(*ItemDataTable::find("minecraft:bamboo_sign"));
}

Item VanillaItems::BANNER() {
    return Item(*ItemDataTable::find("minecraft:banner"));
}

Item VanillaItems::BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:banner_pattern"));
}

Item VanillaItems::BAT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:bat_spawn_egg"));
}

Item VanillaItems::BEE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:bee_spawn_egg"));
}

Item VanillaItems::BEEF() {
    return Item(*ItemDataTable::find("minecraft:beef"));
}

Item VanillaItems::BEETROOT_SEEDS() {
    return Item(*ItemDataTable::find("minecraft:beetroot_seeds"));
}

Item VanillaItems::BEETROOT_SOUP() {
    return Item(*ItemDataTable::find("minecraft:beetroot_soup"));
}

Item VanillaItems::BIRCH_BOAT() {
    return Item(*ItemDataTable::find("minecraft:birch_boat"));
}

Item VanillaItems::BIRCH_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:birch_chest_boat"));
}

Item VanillaItems::BIRCH_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:birch_hanging_sign"));
}

Item VanillaItems::BIRCH_SIGN() {
    return Item(*ItemDataTable::find("minecraft:birch_sign"));
}

Item VanillaItems::BLACK_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:black_bundle"));
}

Item VanillaItems::BLACK_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:black_cushion"));
}

Item VanillaItems::BLACK_DYE() {
    return Item(*ItemDataTable::find("minecraft:black_dye"));
}

Item VanillaItems::BLACK_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:black_harness"));
}

Item VanillaItems::BLADE_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:blade_pottery_sherd"));
}

Item VanillaItems::BLAZE_POWDER() {
    return Item(*ItemDataTable::find("minecraft:blaze_powder"));
}

Item VanillaItems::BLAZE_ROD() {
    return Item(*ItemDataTable::find("minecraft:blaze_rod"));
}

Item VanillaItems::BLAZE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:blaze_spawn_egg"));
}

Item VanillaItems::BLEACH() {
    return Item(*ItemDataTable::find("minecraft:bleach"));
}

Item VanillaItems::BLUE_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:blue_bundle"));
}

Item VanillaItems::BLUE_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:blue_cushion"));
}

Item VanillaItems::BLUE_DYE() {
    return Item(*ItemDataTable::find("minecraft:blue_dye"));
}

Item VanillaItems::BLUE_EGG() {
    return Item(*ItemDataTable::find("minecraft:blue_egg"));
}

Item VanillaItems::BLUE_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:blue_harness"));
}

Item VanillaItems::BOARD() {
    return Item(*ItemDataTable::find("minecraft:board"));
}

Item VanillaItems::BOAT() {
    return Item(*ItemDataTable::find("minecraft:boat"));
}

Item VanillaItems::BOGGED_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:bogged_spawn_egg"));
}

Item VanillaItems::BOLT_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:bolt_armor_trim_smithing_template"));
}

Item VanillaItems::BONE() {
    return Item(*ItemDataTable::find("minecraft:bone"));
}

Item VanillaItems::BONE_MEAL() {
    return Item(*ItemDataTable::find("minecraft:bone_meal"));
}

Item VanillaItems::BOOK() {
    return Item(*ItemDataTable::find("minecraft:book"));
}

Item VanillaItems::BORDURE_INDENTED_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:bordure_indented_banner_pattern"));
}

Item VanillaItems::BOW() {
    return Item(*ItemDataTable::find("minecraft:bow"));
}

Item VanillaItems::BOWL() {
    return Item(*ItemDataTable::find("minecraft:bowl"));
}

Item VanillaItems::BREAD() {
    return Item(*ItemDataTable::find("minecraft:bread"));
}

Item VanillaItems::BREEZE_ROD() {
    return Item(*ItemDataTable::find("minecraft:breeze_rod"));
}

Item VanillaItems::BREEZE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:breeze_spawn_egg"));
}

Item VanillaItems::BREWER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:brewer_pottery_sherd"));
}

Item VanillaItems::BRICK() {
    return Item(*ItemDataTable::find("minecraft:brick"));
}

Item VanillaItems::BROWN_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:brown_bundle"));
}

Item VanillaItems::BROWN_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:brown_cushion"));
}

Item VanillaItems::BROWN_DYE() {
    return Item(*ItemDataTable::find("minecraft:brown_dye"));
}

Item VanillaItems::BROWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:brown_egg"));
}

Item VanillaItems::BROWN_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:brown_harness"));
}

Item VanillaItems::BRUSH() {
    return Item(*ItemDataTable::find("minecraft:brush"));
}

Item VanillaItems::BUCKET() {
    return Item(*ItemDataTable::find("minecraft:bucket"));
}

Item VanillaItems::BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:bundle"));
}

Item VanillaItems::BURN_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:burn_pottery_sherd"));
}

Item VanillaItems::CAMEL_HUSK_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:camel_husk_spawn_egg"));
}

Item VanillaItems::CAMEL_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:camel_spawn_egg"));
}

Item VanillaItems::CARPET() {
    return Item(*ItemDataTable::find("minecraft:carpet"));
}

Item VanillaItems::CARROT() {
    return Item(*ItemDataTable::find("minecraft:carrot"));
}

Item VanillaItems::CARROT_ON_A_STICK() {
    return Item(*ItemDataTable::find("minecraft:carrot_on_a_stick"));
}

Item VanillaItems::CAT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:cat_spawn_egg"));
}

Item VanillaItems::CAVE_SPIDER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:cave_spider_spawn_egg"));
}

Item VanillaItems::CHAINMAIL_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:chainmail_boots"));
}

Item VanillaItems::CHAINMAIL_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:chainmail_chestplate"));
}

Item VanillaItems::CHAINMAIL_HELMET() {
    return Item(*ItemDataTable::find("minecraft:chainmail_helmet"));
}

Item VanillaItems::CHAINMAIL_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:chainmail_leggings"));
}

Item VanillaItems::CHARCOAL() {
    return Item(*ItemDataTable::find("minecraft:charcoal"));
}

Item VanillaItems::CHEMISTRY_TABLE() {
    return Item(*ItemDataTable::find("minecraft:chemistry_table"));
}

Item VanillaItems::CHERRY_BOAT() {
    return Item(*ItemDataTable::find("minecraft:cherry_boat"));
}

Item VanillaItems::CHERRY_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:cherry_chest_boat"));
}

Item VanillaItems::CHERRY_DOOR() {
    return Item(*ItemDataTable::find("minecraft:cherry_door"));
}

Item VanillaItems::CHERRY_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:cherry_hanging_sign"));
}

Item VanillaItems::CHERRY_SIGN() {
    return Item(*ItemDataTable::find("minecraft:cherry_sign"));
}

Item VanillaItems::CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:chest_boat"));
}

Item VanillaItems::CHEST_MINECART() {
    return Item(*ItemDataTable::find("minecraft:chest_minecart"));
}

Item VanillaItems::CHICKEN() {
    return Item(*ItemDataTable::find("minecraft:chicken"));
}

Item VanillaItems::CHICKEN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:chicken_spawn_egg"));
}

Item VanillaItems::CHORUS_FRUIT() {
    return Item(*ItemDataTable::find("minecraft:chorus_fruit"));
}

Item VanillaItems::CLAY_BALL() {
    return Item(*ItemDataTable::find("minecraft:clay_ball"));
}

Item VanillaItems::CLOCK() {
    return Item(*ItemDataTable::find("minecraft:clock"));
}

Item VanillaItems::COAL() {
    return Item(*ItemDataTable::find("minecraft:coal"));
}

Item VanillaItems::COAST_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:coast_armor_trim_smithing_template"));
}

Item VanillaItems::COCOA_BEANS() {
    return Item(*ItemDataTable::find("minecraft:cocoa_beans"));
}

Item VanillaItems::COD() {
    return Item(*ItemDataTable::find("minecraft:cod"));
}

Item VanillaItems::COD_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:cod_bucket"));
}

Item VanillaItems::COD_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:cod_spawn_egg"));
}

Item VanillaItems::COLORED_TORCH_BP() {
    return Item(*ItemDataTable::find("minecraft:colored_torch_bp"));
}

Item VanillaItems::COLORED_TORCH_RG() {
    return Item(*ItemDataTable::find("minecraft:colored_torch_rg"));
}

Item VanillaItems::COMMAND_BLOCK_MINECART() {
    return Item(*ItemDataTable::find("minecraft:command_block_minecart"));
}

Item VanillaItems::COMPARATOR() {
    return Item(*ItemDataTable::find("minecraft:comparator"));
}

Item VanillaItems::COMPASS() {
    return Item(*ItemDataTable::find("minecraft:compass"));
}

Item VanillaItems::COMPOUND() {
    return Item(*ItemDataTable::find("minecraft:compound"));
}

Item VanillaItems::CONCRETE() {
    return Item(*ItemDataTable::find("minecraft:concrete"));
}

Item VanillaItems::CONCRETE_POWDER() {
    return Item(*ItemDataTable::find("minecraft:concrete_powder"));
}

Item VanillaItems::COOKED_BEEF() {
    return Item(*ItemDataTable::find("minecraft:cooked_beef"));
}

Item VanillaItems::COOKED_CHICKEN() {
    return Item(*ItemDataTable::find("minecraft:cooked_chicken"));
}

Item VanillaItems::COOKED_COD() {
    return Item(*ItemDataTable::find("minecraft:cooked_cod"));
}

Item VanillaItems::COOKED_MUTTON() {
    return Item(*ItemDataTable::find("minecraft:cooked_mutton"));
}

Item VanillaItems::COOKED_PORKCHOP() {
    return Item(*ItemDataTable::find("minecraft:cooked_porkchop"));
}

Item VanillaItems::COOKED_RABBIT() {
    return Item(*ItemDataTable::find("minecraft:cooked_rabbit"));
}

Item VanillaItems::COOKED_SALMON() {
    return Item(*ItemDataTable::find("minecraft:cooked_salmon"));
}

Item VanillaItems::COOKIE() {
    return Item(*ItemDataTable::find("minecraft:cookie"));
}

Item VanillaItems::COPPER_AXE() {
    return Item(*ItemDataTable::find("minecraft:copper_axe"));
}

Item VanillaItems::COPPER_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:copper_boots"));
}

Item VanillaItems::COPPER_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:copper_chestplate"));
}

Item VanillaItems::COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:copper_door"));
}

Item VanillaItems::COPPER_GOLEM_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:copper_golem_spawn_egg"));
}

Item VanillaItems::COPPER_HELMET() {
    return Item(*ItemDataTable::find("minecraft:copper_helmet"));
}

Item VanillaItems::COPPER_HOE() {
    return Item(*ItemDataTable::find("minecraft:copper_hoe"));
}

Item VanillaItems::COPPER_HORSE_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:copper_horse_armor"));
}

Item VanillaItems::COPPER_INGOT() {
    return Item(*ItemDataTable::find("minecraft:copper_ingot"));
}

Item VanillaItems::COPPER_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:copper_leggings"));
}

Item VanillaItems::COPPER_NAUTILUS_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:copper_nautilus_armor"));
}

Item VanillaItems::COPPER_NUGGET() {
    return Item(*ItemDataTable::find("minecraft:copper_nugget"));
}

Item VanillaItems::COPPER_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:copper_pickaxe"));
}

Item VanillaItems::COPPER_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:copper_shovel"));
}

Item VanillaItems::COPPER_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:copper_spear"));
}

Item VanillaItems::COPPER_SWORD() {
    return Item(*ItemDataTable::find("minecraft:copper_sword"));
}

Item VanillaItems::CORAL() {
    return Item(*ItemDataTable::find("minecraft:coral"));
}

Item VanillaItems::CORAL_BLOCK() {
    return Item(*ItemDataTable::find("minecraft:coral_block"));
}

Item VanillaItems::CORAL_FAN() {
    return Item(*ItemDataTable::find("minecraft:coral_fan"));
}

Item VanillaItems::CORAL_FAN_DEAD() {
    return Item(*ItemDataTable::find("minecraft:coral_fan_dead"));
}

Item VanillaItems::COW_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:cow_spawn_egg"));
}

Item VanillaItems::CREAKING_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:creaking_spawn_egg"));
}

Item VanillaItems::CREEPER_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:creeper_banner_pattern"));
}

Item VanillaItems::CREEPER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:creeper_spawn_egg"));
}

Item VanillaItems::CRIMSON_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:crimson_hanging_sign"));
}

Item VanillaItems::CRIMSON_SIGN() {
    return Item(*ItemDataTable::find("minecraft:crimson_sign"));
}

Item VanillaItems::CROSSBOW() {
    return Item(*ItemDataTable::find("minecraft:crossbow"));
}

Item VanillaItems::CYAN_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:cyan_bundle"));
}

Item VanillaItems::CYAN_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:cyan_cushion"));
}

Item VanillaItems::CYAN_DYE() {
    return Item(*ItemDataTable::find("minecraft:cyan_dye"));
}

Item VanillaItems::CYAN_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:cyan_harness"));
}

Item VanillaItems::DANGER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:danger_pottery_sherd"));
}

Item VanillaItems::DARK_OAK_BOAT() {
    return Item(*ItemDataTable::find("minecraft:dark_oak_boat"));
}

Item VanillaItems::DARK_OAK_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:dark_oak_chest_boat"));
}

Item VanillaItems::DARK_OAK_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:dark_oak_hanging_sign"));
}

Item VanillaItems::DARK_OAK_SIGN() {
    return Item(*ItemDataTable::find("minecraft:dark_oak_sign"));
}

Item VanillaItems::DIAMOND() {
    return Item(*ItemDataTable::find("minecraft:diamond"));
}

Item VanillaItems::DIAMOND_AXE() {
    return Item(*ItemDataTable::find("minecraft:diamond_axe"));
}

Item VanillaItems::DIAMOND_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:diamond_boots"));
}

Item VanillaItems::DIAMOND_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:diamond_chestplate"));
}

Item VanillaItems::DIAMOND_HELMET() {
    return Item(*ItemDataTable::find("minecraft:diamond_helmet"));
}

Item VanillaItems::DIAMOND_HOE() {
    return Item(*ItemDataTable::find("minecraft:diamond_hoe"));
}

Item VanillaItems::DIAMOND_HORSE_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:diamond_horse_armor"));
}

Item VanillaItems::DIAMOND_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:diamond_leggings"));
}

Item VanillaItems::DIAMOND_NAUTILUS_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:diamond_nautilus_armor"));
}

Item VanillaItems::DIAMOND_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:diamond_pickaxe"));
}

Item VanillaItems::DIAMOND_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:diamond_shovel"));
}

Item VanillaItems::DIAMOND_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:diamond_spear"));
}

Item VanillaItems::DIAMOND_SWORD() {
    return Item(*ItemDataTable::find("minecraft:diamond_sword"));
}

Item VanillaItems::DISC_FRAGMENT_5() {
    return Item(*ItemDataTable::find("minecraft:disc_fragment_5"));
}

Item VanillaItems::DOLPHIN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:dolphin_spawn_egg"));
}

Item VanillaItems::DONKEY_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:donkey_spawn_egg"));
}

Item VanillaItems::DOUBLE_PLANT() {
    return Item(*ItemDataTable::find("minecraft:double_plant"));
}

Item VanillaItems::DOUBLE_STONE_BLOCK_SLAB() {
    return Item(*ItemDataTable::find("minecraft:double_stone_block_slab"));
}

Item VanillaItems::DOUBLE_STONE_BLOCK_SLAB2() {
    return Item(*ItemDataTable::find("minecraft:double_stone_block_slab2"));
}

Item VanillaItems::DOUBLE_STONE_BLOCK_SLAB3() {
    return Item(*ItemDataTable::find("minecraft:double_stone_block_slab3"));
}

Item VanillaItems::DOUBLE_STONE_BLOCK_SLAB4() {
    return Item(*ItemDataTable::find("minecraft:double_stone_block_slab4"));
}

Item VanillaItems::DRAGON_BREATH() {
    return Item(*ItemDataTable::find("minecraft:dragon_breath"));
}

Item VanillaItems::DRIED_KELP() {
    return Item(*ItemDataTable::find("minecraft:dried_kelp"));
}

Item VanillaItems::DROWNED_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:drowned_spawn_egg"));
}

Item VanillaItems::DUNE_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:dune_armor_trim_smithing_template"));
}

Item VanillaItems::DYE() {
    return Item(*ItemDataTable::find("minecraft:dye"));
}

Item VanillaItems::ECHO_SHARD() {
    return Item(*ItemDataTable::find("minecraft:echo_shard"));
}

Item VanillaItems::EGG() {
    return Item(*ItemDataTable::find("minecraft:egg"));
}

Item VanillaItems::ELDER_GUARDIAN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:elder_guardian_spawn_egg"));
}

Item VanillaItems::ELYTRA() {
    return Item(*ItemDataTable::find("minecraft:elytra"));
}

Item VanillaItems::EMERALD() {
    return Item(*ItemDataTable::find("minecraft:emerald"));
}

Item VanillaItems::EMPTY_MAP() {
    return Item(*ItemDataTable::find("minecraft:empty_map"));
}

Item VanillaItems::ENCHANTED_BOOK() {
    return Item(*ItemDataTable::find("minecraft:enchanted_book"));
}

Item VanillaItems::ENCHANTED_GOLDEN_APPLE() {
    return Item(*ItemDataTable::find("minecraft:enchanted_golden_apple"));
}

Item VanillaItems::END_CRYSTAL() {
    return Item(*ItemDataTable::find("minecraft:end_crystal"));
}

Item VanillaItems::ENDER_DRAGON_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:ender_dragon_spawn_egg"));
}

Item VanillaItems::ENDER_EYE() {
    return Item(*ItemDataTable::find("minecraft:ender_eye"));
}

Item VanillaItems::ENDER_PEARL() {
    return Item(*ItemDataTable::find("minecraft:ender_pearl"));
}

Item VanillaItems::ENDERMAN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:enderman_spawn_egg"));
}

Item VanillaItems::ENDERMITE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:endermite_spawn_egg"));
}

Item VanillaItems::EVOKER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:evoker_spawn_egg"));
}

Item VanillaItems::EXPERIENCE_BOTTLE() {
    return Item(*ItemDataTable::find("minecraft:experience_bottle"));
}

Item VanillaItems::EXPLORER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:explorer_pottery_sherd"));
}

Item VanillaItems::EXPOSED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:exposed_copper_door"));
}

Item VanillaItems::EYE_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:eye_armor_trim_smithing_template"));
}

Item VanillaItems::FEATHER() {
    return Item(*ItemDataTable::find("minecraft:feather"));
}

Item VanillaItems::FENCE() {
    return Item(*ItemDataTable::find("minecraft:fence"));
}

Item VanillaItems::FERMENTED_SPIDER_EYE() {
    return Item(*ItemDataTable::find("minecraft:fermented_spider_eye"));
}

Item VanillaItems::FIELD_MASONED_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:field_masoned_banner_pattern"));
}

Item VanillaItems::FILLED_MAP() {
    return Item(*ItemDataTable::find("minecraft:filled_map"));
}

Item VanillaItems::FIRE_CHARGE() {
    return Item(*ItemDataTable::find("minecraft:fire_charge"));
}

Item VanillaItems::FIREWORK_ROCKET() {
    return Item(*ItemDataTable::find("minecraft:firework_rocket"));
}

Item VanillaItems::FIREWORK_STAR() {
    return Item(*ItemDataTable::find("minecraft:firework_star"));
}

Item VanillaItems::FISHING_ROD() {
    return Item(*ItemDataTable::find("minecraft:fishing_rod"));
}

Item VanillaItems::FLINT() {
    return Item(*ItemDataTable::find("minecraft:flint"));
}

Item VanillaItems::FLINT_AND_STEEL() {
    return Item(*ItemDataTable::find("minecraft:flint_and_steel"));
}

Item VanillaItems::FLOW_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:flow_armor_trim_smithing_template"));
}

Item VanillaItems::FLOW_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:flow_banner_pattern"));
}

Item VanillaItems::FLOW_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:flow_pottery_sherd"));
}

Item VanillaItems::FLOWER_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:flower_banner_pattern"));
}

Item VanillaItems::FOX_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:fox_spawn_egg"));
}

Item VanillaItems::FRIEND_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:friend_pottery_sherd"));
}

Item VanillaItems::FROG_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:frog_spawn_egg"));
}

Item VanillaItems::GHAST_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:ghast_spawn_egg"));
}

Item VanillaItems::GHAST_TEAR() {
    return Item(*ItemDataTable::find("minecraft:ghast_tear"));
}

Item VanillaItems::GLASS_BOTTLE() {
    return Item(*ItemDataTable::find("minecraft:glass_bottle"));
}

Item VanillaItems::GLISTERING_MELON_SLICE() {
    return Item(*ItemDataTable::find("minecraft:glistering_melon_slice"));
}

Item VanillaItems::GLOBE_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:globe_banner_pattern"));
}

Item VanillaItems::GLOW_BERRIES() {
    return Item(*ItemDataTable::find("minecraft:glow_berries"));
}

Item VanillaItems::GLOW_INK_SAC() {
    return Item(*ItemDataTable::find("minecraft:glow_ink_sac"));
}

Item VanillaItems::GLOW_SQUID_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:glow_squid_spawn_egg"));
}

Item VanillaItems::GLOW_STICK() {
    return Item(*ItemDataTable::find("minecraft:glow_stick"));
}

Item VanillaItems::GLOWSTONE_DUST() {
    return Item(*ItemDataTable::find("minecraft:glowstone_dust"));
}

Item VanillaItems::GOAT_HORN() {
    return Item(*ItemDataTable::find("minecraft:goat_horn"));
}

Item VanillaItems::GOAT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:goat_spawn_egg"));
}

Item VanillaItems::GOLD_INGOT() {
    return Item(*ItemDataTable::find("minecraft:gold_ingot"));
}

Item VanillaItems::GOLD_NUGGET() {
    return Item(*ItemDataTable::find("minecraft:gold_nugget"));
}

Item VanillaItems::GOLDEN_APPLE() {
    return Item(*ItemDataTable::find("minecraft:golden_apple"));
}

Item VanillaItems::GOLDEN_AXE() {
    return Item(*ItemDataTable::find("minecraft:golden_axe"));
}

Item VanillaItems::GOLDEN_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:golden_boots"));
}

Item VanillaItems::GOLDEN_CARROT() {
    return Item(*ItemDataTable::find("minecraft:golden_carrot"));
}

Item VanillaItems::GOLDEN_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:golden_chestplate"));
}

Item VanillaItems::GOLDEN_HELMET() {
    return Item(*ItemDataTable::find("minecraft:golden_helmet"));
}

Item VanillaItems::GOLDEN_HOE() {
    return Item(*ItemDataTable::find("minecraft:golden_hoe"));
}

Item VanillaItems::GOLDEN_HORSE_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:golden_horse_armor"));
}

Item VanillaItems::GOLDEN_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:golden_leggings"));
}

Item VanillaItems::GOLDEN_NAUTILUS_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:golden_nautilus_armor"));
}

Item VanillaItems::GOLDEN_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:golden_pickaxe"));
}

Item VanillaItems::GOLDEN_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:golden_shovel"));
}

Item VanillaItems::GOLDEN_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:golden_spear"));
}

Item VanillaItems::GOLDEN_SWORD() {
    return Item(*ItemDataTable::find("minecraft:golden_sword"));
}

Item VanillaItems::GRAY_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:gray_bundle"));
}

Item VanillaItems::GRAY_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:gray_cushion"));
}

Item VanillaItems::GRAY_DYE() {
    return Item(*ItemDataTable::find("minecraft:gray_dye"));
}

Item VanillaItems::GRAY_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:gray_harness"));
}

Item VanillaItems::GREEN_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:green_bundle"));
}

Item VanillaItems::GREEN_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:green_cushion"));
}

Item VanillaItems::GREEN_DYE() {
    return Item(*ItemDataTable::find("minecraft:green_dye"));
}

Item VanillaItems::GREEN_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:green_harness"));
}

Item VanillaItems::GUARDIAN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:guardian_spawn_egg"));
}

Item VanillaItems::GUNPOWDER() {
    return Item(*ItemDataTable::find("minecraft:gunpowder"));
}

Item VanillaItems::GUSTER_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:guster_banner_pattern"));
}

Item VanillaItems::GUSTER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:guster_pottery_sherd"));
}

Item VanillaItems::HAPPY_GHAST_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:happy_ghast_spawn_egg"));
}

Item VanillaItems::HARD_STAINED_GLASS() {
    return Item(*ItemDataTable::find("minecraft:hard_stained_glass"));
}

Item VanillaItems::HARD_STAINED_GLASS_PANE() {
    return Item(*ItemDataTable::find("minecraft:hard_stained_glass_pane"));
}

Item VanillaItems::HEART_OF_THE_SEA() {
    return Item(*ItemDataTable::find("minecraft:heart_of_the_sea"));
}

Item VanillaItems::HEART_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:heart_pottery_sherd"));
}

Item VanillaItems::HEARTBREAK_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:heartbreak_pottery_sherd"));
}

Item VanillaItems::HOGLIN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:hoglin_spawn_egg"));
}

Item VanillaItems::HONEY_BOTTLE() {
    return Item(*ItemDataTable::find("minecraft:honey_bottle"));
}

Item VanillaItems::HONEYCOMB() {
    return Item(*ItemDataTable::find("minecraft:honeycomb"));
}

Item VanillaItems::HOPPER_MINECART() {
    return Item(*ItemDataTable::find("minecraft:hopper_minecart"));
}

Item VanillaItems::HORSE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:horse_spawn_egg"));
}

Item VanillaItems::HOST_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:host_armor_trim_smithing_template"));
}

Item VanillaItems::HOWL_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:howl_pottery_sherd"));
}

Item VanillaItems::HUSK_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:husk_spawn_egg"));
}

Item VanillaItems::ICE_BOMB() {
    return Item(*ItemDataTable::find("minecraft:ice_bomb"));
}

Item VanillaItems::INK_SAC() {
    return Item(*ItemDataTable::find("minecraft:ink_sac"));
}

Item VanillaItems::IRON_AXE() {
    return Item(*ItemDataTable::find("minecraft:iron_axe"));
}

Item VanillaItems::IRON_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:iron_boots"));
}

Item VanillaItems::IRON_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:iron_chestplate"));
}

Item VanillaItems::IRON_GOLEM_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:iron_golem_spawn_egg"));
}

Item VanillaItems::IRON_HELMET() {
    return Item(*ItemDataTable::find("minecraft:iron_helmet"));
}

Item VanillaItems::IRON_HOE() {
    return Item(*ItemDataTable::find("minecraft:iron_hoe"));
}

Item VanillaItems::IRON_HORSE_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:iron_horse_armor"));
}

Item VanillaItems::IRON_INGOT() {
    return Item(*ItemDataTable::find("minecraft:iron_ingot"));
}

Item VanillaItems::IRON_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:iron_leggings"));
}

Item VanillaItems::IRON_NAUTILUS_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:iron_nautilus_armor"));
}

Item VanillaItems::IRON_NUGGET() {
    return Item(*ItemDataTable::find("minecraft:iron_nugget"));
}

Item VanillaItems::IRON_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:iron_pickaxe"));
}

Item VanillaItems::IRON_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:iron_shovel"));
}

Item VanillaItems::IRON_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:iron_spear"));
}

Item VanillaItems::IRON_SWORD() {
    return Item(*ItemDataTable::find("minecraft:iron_sword"));
}

Item VanillaItems::JUNGLE_BOAT() {
    return Item(*ItemDataTable::find("minecraft:jungle_boat"));
}

Item VanillaItems::JUNGLE_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:jungle_chest_boat"));
}

Item VanillaItems::JUNGLE_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:jungle_hanging_sign"));
}

Item VanillaItems::JUNGLE_SIGN() {
    return Item(*ItemDataTable::find("minecraft:jungle_sign"));
}

Item VanillaItems::LAPIS_LAZULI() {
    return Item(*ItemDataTable::find("minecraft:lapis_lazuli"));
}

Item VanillaItems::LAVA_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:lava_bucket"));
}

Item VanillaItems::LEAD() {
    return Item(*ItemDataTable::find("minecraft:lead"));
}

Item VanillaItems::LEATHER() {
    return Item(*ItemDataTable::find("minecraft:leather"));
}

Item VanillaItems::LEATHER_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:leather_boots"));
}

Item VanillaItems::LEATHER_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:leather_chestplate"));
}

Item VanillaItems::LEATHER_HELMET() {
    return Item(*ItemDataTable::find("minecraft:leather_helmet"));
}

Item VanillaItems::LEATHER_HORSE_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:leather_horse_armor"));
}

Item VanillaItems::LEATHER_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:leather_leggings"));
}

Item VanillaItems::LEAVES() {
    return Item(*ItemDataTable::find("minecraft:leaves"));
}

Item VanillaItems::LEAVES2() {
    return Item(*ItemDataTable::find("minecraft:leaves2"));
}

Item VanillaItems::LIGHT_BLOCK() {
    return Item(*ItemDataTable::find("minecraft:light_block"));
}

Item VanillaItems::LIGHT_BLUE_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:light_blue_bundle"));
}

Item VanillaItems::LIGHT_BLUE_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:light_blue_cushion"));
}

Item VanillaItems::LIGHT_BLUE_DYE() {
    return Item(*ItemDataTable::find("minecraft:light_blue_dye"));
}

Item VanillaItems::LIGHT_BLUE_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:light_blue_harness"));
}

Item VanillaItems::LIGHT_GRAY_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:light_gray_bundle"));
}

Item VanillaItems::LIGHT_GRAY_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:light_gray_cushion"));
}

Item VanillaItems::LIGHT_GRAY_DYE() {
    return Item(*ItemDataTable::find("minecraft:light_gray_dye"));
}

Item VanillaItems::LIGHT_GRAY_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:light_gray_harness"));
}

Item VanillaItems::LIME_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:lime_bundle"));
}

Item VanillaItems::LIME_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:lime_cushion"));
}

Item VanillaItems::LIME_DYE() {
    return Item(*ItemDataTable::find("minecraft:lime_dye"));
}

Item VanillaItems::LIME_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:lime_harness"));
}

Item VanillaItems::LINGERING_POTION() {
    return Item(*ItemDataTable::find("minecraft:lingering_potion"));
}

Item VanillaItems::LLAMA_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:llama_spawn_egg"));
}

Item VanillaItems::LODESTONE_COMPASS() {
    return Item(*ItemDataTable::find("minecraft:lodestone_compass"));
}

Item VanillaItems::LOG() {
    return Item(*ItemDataTable::find("minecraft:log"));
}

Item VanillaItems::LOG2() {
    return Item(*ItemDataTable::find("minecraft:log2"));
}

Item VanillaItems::MACE() {
    return Item(*ItemDataTable::find("minecraft:mace"));
}

Item VanillaItems::MAGENTA_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:magenta_bundle"));
}

Item VanillaItems::MAGENTA_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:magenta_cushion"));
}

Item VanillaItems::MAGENTA_DYE() {
    return Item(*ItemDataTable::find("minecraft:magenta_dye"));
}

Item VanillaItems::MAGENTA_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:magenta_harness"));
}

Item VanillaItems::MAGMA_CREAM() {
    return Item(*ItemDataTable::find("minecraft:magma_cream"));
}

Item VanillaItems::MAGMA_CUBE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:magma_cube_spawn_egg"));
}

Item VanillaItems::MANGROVE_BOAT() {
    return Item(*ItemDataTable::find("minecraft:mangrove_boat"));
}

Item VanillaItems::MANGROVE_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:mangrove_chest_boat"));
}

Item VanillaItems::MANGROVE_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:mangrove_hanging_sign"));
}

Item VanillaItems::MANGROVE_SIGN() {
    return Item(*ItemDataTable::find("minecraft:mangrove_sign"));
}

Item VanillaItems::MEDICINE() {
    return Item(*ItemDataTable::find("minecraft:medicine"));
}

Item VanillaItems::MELON_SEEDS() {
    return Item(*ItemDataTable::find("minecraft:melon_seeds"));
}

Item VanillaItems::MELON_SLICE() {
    return Item(*ItemDataTable::find("minecraft:melon_slice"));
}

Item VanillaItems::MILK_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:milk_bucket"));
}

Item VanillaItems::MINECART() {
    return Item(*ItemDataTable::find("minecraft:minecart"));
}

Item VanillaItems::MINER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:miner_pottery_sherd"));
}

Item VanillaItems::MOJANG_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:mojang_banner_pattern"));
}

Item VanillaItems::MONSTER_EGG() {
    return Item(*ItemDataTable::find("minecraft:monster_egg"));
}

Item VanillaItems::MOOSHROOM_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:mooshroom_spawn_egg"));
}

Item VanillaItems::MOURNER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:mourner_pottery_sherd"));
}

Item VanillaItems::MULE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:mule_spawn_egg"));
}

Item VanillaItems::MUSHROOM_STEW() {
    return Item(*ItemDataTable::find("minecraft:mushroom_stew"));
}

Item VanillaItems::MUSIC_DISC_11() {
    return Item(*ItemDataTable::find("minecraft:music_disc_11"));
}

Item VanillaItems::MUSIC_DISC_13() {
    return Item(*ItemDataTable::find("minecraft:music_disc_13"));
}

Item VanillaItems::MUSIC_DISC_5() {
    return Item(*ItemDataTable::find("minecraft:music_disc_5"));
}

Item VanillaItems::MUSIC_DISC_BLOCKS() {
    return Item(*ItemDataTable::find("minecraft:music_disc_blocks"));
}

Item VanillaItems::MUSIC_DISC_BOUNCE() {
    return Item(*ItemDataTable::find("minecraft:music_disc_bounce"));
}

Item VanillaItems::MUSIC_DISC_CAT() {
    return Item(*ItemDataTable::find("minecraft:music_disc_cat"));
}

Item VanillaItems::MUSIC_DISC_CHIRP() {
    return Item(*ItemDataTable::find("minecraft:music_disc_chirp"));
}

Item VanillaItems::MUSIC_DISC_CREATOR() {
    return Item(*ItemDataTable::find("minecraft:music_disc_creator"));
}

Item VanillaItems::MUSIC_DISC_CREATOR_MUSIC_BOX() {
    return Item(*ItemDataTable::find("minecraft:music_disc_creator_music_box"));
}

Item VanillaItems::MUSIC_DISC_FAR() {
    return Item(*ItemDataTable::find("minecraft:music_disc_far"));
}

Item VanillaItems::MUSIC_DISC_FLURRY() {
    return Item(*ItemDataTable::find("minecraft:music_disc_flurry"));
}

Item VanillaItems::MUSIC_DISC_LAVA_CHICKEN() {
    return Item(*ItemDataTable::find("minecraft:music_disc_lava_chicken"));
}

Item VanillaItems::MUSIC_DISC_MALL() {
    return Item(*ItemDataTable::find("minecraft:music_disc_mall"));
}

Item VanillaItems::MUSIC_DISC_MELLOHI() {
    return Item(*ItemDataTable::find("minecraft:music_disc_mellohi"));
}

Item VanillaItems::MUSIC_DISC_OTHERSIDE() {
    return Item(*ItemDataTable::find("minecraft:music_disc_otherside"));
}

Item VanillaItems::MUSIC_DISC_PIGSTEP() {
    return Item(*ItemDataTable::find("minecraft:music_disc_pigstep"));
}

Item VanillaItems::MUSIC_DISC_PRECIPICE() {
    return Item(*ItemDataTable::find("minecraft:music_disc_precipice"));
}

Item VanillaItems::MUSIC_DISC_RELIC() {
    return Item(*ItemDataTable::find("minecraft:music_disc_relic"));
}

Item VanillaItems::MUSIC_DISC_STAL() {
    return Item(*ItemDataTable::find("minecraft:music_disc_stal"));
}

Item VanillaItems::MUSIC_DISC_STRAD() {
    return Item(*ItemDataTable::find("minecraft:music_disc_strad"));
}

Item VanillaItems::MUSIC_DISC_TEARS() {
    return Item(*ItemDataTable::find("minecraft:music_disc_tears"));
}

Item VanillaItems::MUSIC_DISC_WAIT() {
    return Item(*ItemDataTable::find("minecraft:music_disc_wait"));
}

Item VanillaItems::MUSIC_DISC_WARD() {
    return Item(*ItemDataTable::find("minecraft:music_disc_ward"));
}

Item VanillaItems::MUTTON() {
    return Item(*ItemDataTable::find("minecraft:mutton"));
}

Item VanillaItems::NAME_TAG() {
    return Item(*ItemDataTable::find("minecraft:name_tag"));
}

Item VanillaItems::NAUTILUS_SHELL() {
    return Item(*ItemDataTable::find("minecraft:nautilus_shell"));
}

Item VanillaItems::NAUTILUS_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:nautilus_spawn_egg"));
}

Item VanillaItems::NETHER_STAR() {
    return Item(*ItemDataTable::find("minecraft:nether_star"));
}

Item VanillaItems::NETHERBRICK() {
    return Item(*ItemDataTable::find("minecraft:netherbrick"));
}

Item VanillaItems::NETHERITE_AXE() {
    return Item(*ItemDataTable::find("minecraft:netherite_axe"));
}

Item VanillaItems::NETHERITE_BOOTS() {
    return Item(*ItemDataTable::find("minecraft:netherite_boots"));
}

Item VanillaItems::NETHERITE_CHESTPLATE() {
    return Item(*ItemDataTable::find("minecraft:netherite_chestplate"));
}

Item VanillaItems::NETHERITE_HELMET() {
    return Item(*ItemDataTable::find("minecraft:netherite_helmet"));
}

Item VanillaItems::NETHERITE_HOE() {
    return Item(*ItemDataTable::find("minecraft:netherite_hoe"));
}

Item VanillaItems::NETHERITE_HORSE_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:netherite_horse_armor"));
}

Item VanillaItems::NETHERITE_INGOT() {
    return Item(*ItemDataTable::find("minecraft:netherite_ingot"));
}

Item VanillaItems::NETHERITE_LEGGINGS() {
    return Item(*ItemDataTable::find("minecraft:netherite_leggings"));
}

Item VanillaItems::NETHERITE_NAUTILUS_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:netherite_nautilus_armor"));
}

Item VanillaItems::NETHERITE_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:netherite_pickaxe"));
}

Item VanillaItems::NETHERITE_SCRAP() {
    return Item(*ItemDataTable::find("minecraft:netherite_scrap"));
}

Item VanillaItems::NETHERITE_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:netherite_shovel"));
}

Item VanillaItems::NETHERITE_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:netherite_spear"));
}

Item VanillaItems::NETHERITE_SWORD() {
    return Item(*ItemDataTable::find("minecraft:netherite_sword"));
}

Item VanillaItems::NETHERITE_UPGRADE_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:netherite_upgrade_smithing_template"));
}

Item VanillaItems::NPC_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:npc_spawn_egg"));
}

Item VanillaItems::OAK_BOAT() {
    return Item(*ItemDataTable::find("minecraft:oak_boat"));
}

Item VanillaItems::OAK_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:oak_chest_boat"));
}

Item VanillaItems::OAK_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:oak_hanging_sign"));
}

Item VanillaItems::OAK_SIGN() {
    return Item(*ItemDataTable::find("minecraft:oak_sign"));
}

Item VanillaItems::OCELOT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:ocelot_spawn_egg"));
}

Item VanillaItems::OMINOUS_BOTTLE() {
    return Item(*ItemDataTable::find("minecraft:ominous_bottle"));
}

Item VanillaItems::OMINOUS_TRIAL_KEY() {
    return Item(*ItemDataTable::find("minecraft:ominous_trial_key"));
}

Item VanillaItems::ORANGE_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:orange_bundle"));
}

Item VanillaItems::ORANGE_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:orange_cushion"));
}

Item VanillaItems::ORANGE_DYE() {
    return Item(*ItemDataTable::find("minecraft:orange_dye"));
}

Item VanillaItems::ORANGE_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:orange_harness"));
}

Item VanillaItems::OXIDIZED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:oxidized_copper_door"));
}

Item VanillaItems::PAINTING() {
    return Item(*ItemDataTable::find("minecraft:painting"));
}

Item VanillaItems::PALE_OAK_BOAT() {
    return Item(*ItemDataTable::find("minecraft:pale_oak_boat"));
}

Item VanillaItems::PALE_OAK_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:pale_oak_chest_boat"));
}

Item VanillaItems::PALE_OAK_DOOR() {
    return Item(*ItemDataTable::find("minecraft:pale_oak_door"));
}

Item VanillaItems::PALE_OAK_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:pale_oak_hanging_sign"));
}

Item VanillaItems::PALE_OAK_SIGN() {
    return Item(*ItemDataTable::find("minecraft:pale_oak_sign"));
}

Item VanillaItems::PANDA_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:panda_spawn_egg"));
}

Item VanillaItems::PAPER() {
    return Item(*ItemDataTable::find("minecraft:paper"));
}

Item VanillaItems::PARCHED_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:parched_spawn_egg"));
}

Item VanillaItems::PARROT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:parrot_spawn_egg"));
}

Item VanillaItems::PHANTOM_MEMBRANE() {
    return Item(*ItemDataTable::find("minecraft:phantom_membrane"));
}

Item VanillaItems::PHANTOM_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:phantom_spawn_egg"));
}

Item VanillaItems::PIG_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:pig_spawn_egg"));
}

Item VanillaItems::PIGLIN_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:piglin_banner_pattern"));
}

Item VanillaItems::PIGLIN_BRUTE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:piglin_brute_spawn_egg"));
}

Item VanillaItems::PIGLIN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:piglin_spawn_egg"));
}

Item VanillaItems::PILLAGER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:pillager_spawn_egg"));
}

Item VanillaItems::PINK_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:pink_bundle"));
}

Item VanillaItems::PINK_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:pink_cushion"));
}

Item VanillaItems::PINK_DYE() {
    return Item(*ItemDataTable::find("minecraft:pink_dye"));
}

Item VanillaItems::PINK_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:pink_harness"));
}

Item VanillaItems::PITCHER_POD() {
    return Item(*ItemDataTable::find("minecraft:pitcher_pod"));
}

Item VanillaItems::PLANKS() {
    return Item(*ItemDataTable::find("minecraft:planks"));
}

Item VanillaItems::PLENTY_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:plenty_pottery_sherd"));
}

Item VanillaItems::POISONOUS_POTATO() {
    return Item(*ItemDataTable::find("minecraft:poisonous_potato"));
}

Item VanillaItems::POLAR_BEAR_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:polar_bear_spawn_egg"));
}

Item VanillaItems::POPLAR_BOAT() {
    return Item(*ItemDataTable::find("minecraft:poplar_boat"));
}

Item VanillaItems::POPLAR_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:poplar_chest_boat"));
}

Item VanillaItems::POPLAR_DOOR() {
    return Item(*ItemDataTable::find("minecraft:poplar_door"));
}

Item VanillaItems::POPLAR_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:poplar_hanging_sign"));
}

Item VanillaItems::POPLAR_SIGN() {
    return Item(*ItemDataTable::find("minecraft:poplar_sign"));
}

Item VanillaItems::POPPED_CHORUS_FRUIT() {
    return Item(*ItemDataTable::find("minecraft:popped_chorus_fruit"));
}

Item VanillaItems::PORKCHOP() {
    return Item(*ItemDataTable::find("minecraft:porkchop"));
}

Item VanillaItems::POTATO() {
    return Item(*ItemDataTable::find("minecraft:potato"));
}

Item VanillaItems::POTION() {
    return Item(*ItemDataTable::find("minecraft:potion"));
}

Item VanillaItems::POWDER_SNOW_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:powder_snow_bucket"));
}

Item VanillaItems::PRISMARINE_CRYSTALS() {
    return Item(*ItemDataTable::find("minecraft:prismarine_crystals"));
}

Item VanillaItems::PRISMARINE_SHARD() {
    return Item(*ItemDataTable::find("minecraft:prismarine_shard"));
}

Item VanillaItems::PRIZE_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:prize_pottery_sherd"));
}

Item VanillaItems::PUFFERFISH() {
    return Item(*ItemDataTable::find("minecraft:pufferfish"));
}

Item VanillaItems::PUFFERFISH_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:pufferfish_bucket"));
}

Item VanillaItems::PUFFERFISH_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:pufferfish_spawn_egg"));
}

Item VanillaItems::PUMPKIN_PIE() {
    return Item(*ItemDataTable::find("minecraft:pumpkin_pie"));
}

Item VanillaItems::PUMPKIN_SEEDS() {
    return Item(*ItemDataTable::find("minecraft:pumpkin_seeds"));
}

Item VanillaItems::PURPLE_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:purple_bundle"));
}

Item VanillaItems::PURPLE_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:purple_cushion"));
}

Item VanillaItems::PURPLE_DYE() {
    return Item(*ItemDataTable::find("minecraft:purple_dye"));
}

Item VanillaItems::PURPLE_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:purple_harness"));
}

Item VanillaItems::QUARTZ() {
    return Item(*ItemDataTable::find("minecraft:quartz"));
}

Item VanillaItems::RABBIT() {
    return Item(*ItemDataTable::find("minecraft:rabbit"));
}

Item VanillaItems::RABBIT_FOOT() {
    return Item(*ItemDataTable::find("minecraft:rabbit_foot"));
}

Item VanillaItems::RABBIT_HIDE() {
    return Item(*ItemDataTable::find("minecraft:rabbit_hide"));
}

Item VanillaItems::RABBIT_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:rabbit_spawn_egg"));
}

Item VanillaItems::RABBIT_STEW() {
    return Item(*ItemDataTable::find("minecraft:rabbit_stew"));
}

Item VanillaItems::RAISER_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:raiser_armor_trim_smithing_template"));
}

Item VanillaItems::RAPID_FERTILIZER() {
    return Item(*ItemDataTable::find("minecraft:rapid_fertilizer"));
}

Item VanillaItems::RAVAGER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:ravager_spawn_egg"));
}

Item VanillaItems::RAW_COPPER() {
    return Item(*ItemDataTable::find("minecraft:raw_copper"));
}

Item VanillaItems::RAW_GOLD() {
    return Item(*ItemDataTable::find("minecraft:raw_gold"));
}

Item VanillaItems::RAW_IRON() {
    return Item(*ItemDataTable::find("minecraft:raw_iron"));
}

Item VanillaItems::RECOVERY_COMPASS() {
    return Item(*ItemDataTable::find("minecraft:recovery_compass"));
}

Item VanillaItems::RED_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:red_bundle"));
}

Item VanillaItems::RED_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:red_cushion"));
}

Item VanillaItems::RED_DYE() {
    return Item(*ItemDataTable::find("minecraft:red_dye"));
}

Item VanillaItems::RED_FLOWER() {
    return Item(*ItemDataTable::find("minecraft:red_flower"));
}

Item VanillaItems::RED_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:red_harness"));
}

Item VanillaItems::REDSTONE() {
    return Item(*ItemDataTable::find("minecraft:redstone"));
}

Item VanillaItems::REPEATER() {
    return Item(*ItemDataTable::find("minecraft:repeater"));
}

Item VanillaItems::RESIN_BRICK() {
    return Item(*ItemDataTable::find("minecraft:resin_brick"));
}

Item VanillaItems::RIB_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:rib_armor_trim_smithing_template"));
}

Item VanillaItems::ROTTEN_FLESH() {
    return Item(*ItemDataTable::find("minecraft:rotten_flesh"));
}

Item VanillaItems::SADDLE() {
    return Item(*ItemDataTable::find("minecraft:saddle"));
}

Item VanillaItems::SALMON() {
    return Item(*ItemDataTable::find("minecraft:salmon"));
}

Item VanillaItems::SALMON_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:salmon_bucket"));
}

Item VanillaItems::SALMON_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:salmon_spawn_egg"));
}

Item VanillaItems::SAPLING() {
    return Item(*ItemDataTable::find("minecraft:sapling"));
}

Item VanillaItems::SCRAPE_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:scrape_pottery_sherd"));
}

Item VanillaItems::SENTRY_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:sentry_armor_trim_smithing_template"));
}

Item VanillaItems::SHAPER_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:shaper_armor_trim_smithing_template"));
}

Item VanillaItems::SHEAF_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:sheaf_pottery_sherd"));
}

Item VanillaItems::SHEARS() {
    return Item(*ItemDataTable::find("minecraft:shears"));
}

Item VanillaItems::SHEEP_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:sheep_spawn_egg"));
}

Item VanillaItems::SHELTER_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:shelter_pottery_sherd"));
}

Item VanillaItems::SHIELD() {
    return Item(*ItemDataTable::find("minecraft:shield"));
}

Item VanillaItems::SHULKER_BOX() {
    return Item(*ItemDataTable::find("minecraft:shulker_box"));
}

Item VanillaItems::SHULKER_SHELL() {
    return Item(*ItemDataTable::find("minecraft:shulker_shell"));
}

Item VanillaItems::SHULKER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:shulker_spawn_egg"));
}

Item VanillaItems::SILENCE_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:silence_armor_trim_smithing_template"));
}

Item VanillaItems::SILVERFISH_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:silverfish_spawn_egg"));
}

Item VanillaItems::SKELETON_HORSE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:skeleton_horse_spawn_egg"));
}

Item VanillaItems::SKELETON_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:skeleton_spawn_egg"));
}

Item VanillaItems::SKULL() {
    return Item(*ItemDataTable::find("minecraft:skull"));
}

Item VanillaItems::SKULL_BANNER_PATTERN() {
    return Item(*ItemDataTable::find("minecraft:skull_banner_pattern"));
}

Item VanillaItems::SKULL_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:skull_pottery_sherd"));
}

Item VanillaItems::SLIME_BALL() {
    return Item(*ItemDataTable::find("minecraft:slime_ball"));
}

Item VanillaItems::SLIME_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:slime_spawn_egg"));
}

Item VanillaItems::SNIFFER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:sniffer_spawn_egg"));
}

Item VanillaItems::SNORT_POTTERY_SHERD() {
    return Item(*ItemDataTable::find("minecraft:snort_pottery_sherd"));
}

Item VanillaItems::SNOUT_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:snout_armor_trim_smithing_template"));
}

Item VanillaItems::SNOW_GOLEM_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:snow_golem_spawn_egg"));
}

Item VanillaItems::SNOWBALL() {
    return Item(*ItemDataTable::find("minecraft:snowball"));
}

Item VanillaItems::SPARKLER() {
    return Item(*ItemDataTable::find("minecraft:sparkler"));
}

Item VanillaItems::SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:spawn_egg"));
}

Item VanillaItems::SPIDER_EYE() {
    return Item(*ItemDataTable::find("minecraft:spider_eye"));
}

Item VanillaItems::SPIDER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:spider_spawn_egg"));
}

Item VanillaItems::SPIRE_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:spire_armor_trim_smithing_template"));
}

Item VanillaItems::SPLASH_POTION() {
    return Item(*ItemDataTable::find("minecraft:splash_potion"));
}

Item VanillaItems::SPRUCE_BOAT() {
    return Item(*ItemDataTable::find("minecraft:spruce_boat"));
}

Item VanillaItems::SPRUCE_CHEST_BOAT() {
    return Item(*ItemDataTable::find("minecraft:spruce_chest_boat"));
}

Item VanillaItems::SPRUCE_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:spruce_hanging_sign"));
}

Item VanillaItems::SPRUCE_SIGN() {
    return Item(*ItemDataTable::find("minecraft:spruce_sign"));
}

Item VanillaItems::SPYGLASS() {
    return Item(*ItemDataTable::find("minecraft:spyglass"));
}

Item VanillaItems::SQUID_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:squid_spawn_egg"));
}

Item VanillaItems::STAINED_GLASS() {
    return Item(*ItemDataTable::find("minecraft:stained_glass"));
}

Item VanillaItems::STAINED_GLASS_PANE() {
    return Item(*ItemDataTable::find("minecraft:stained_glass_pane"));
}

Item VanillaItems::STAINED_HARDENED_CLAY() {
    return Item(*ItemDataTable::find("minecraft:stained_hardened_clay"));
}

Item VanillaItems::STICK() {
    return Item(*ItemDataTable::find("minecraft:stick"));
}

Item VanillaItems::STONE_AXE() {
    return Item(*ItemDataTable::find("minecraft:stone_axe"));
}

Item VanillaItems::STONE_BLOCK_SLAB() {
    return Item(*ItemDataTable::find("minecraft:stone_block_slab"));
}

Item VanillaItems::STONE_BLOCK_SLAB2() {
    return Item(*ItemDataTable::find("minecraft:stone_block_slab2"));
}

Item VanillaItems::STONE_BLOCK_SLAB3() {
    return Item(*ItemDataTable::find("minecraft:stone_block_slab3"));
}

Item VanillaItems::STONE_BLOCK_SLAB4() {
    return Item(*ItemDataTable::find("minecraft:stone_block_slab4"));
}

Item VanillaItems::STONE_HOE() {
    return Item(*ItemDataTable::find("minecraft:stone_hoe"));
}

Item VanillaItems::STONE_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:stone_pickaxe"));
}

Item VanillaItems::STONE_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:stone_shovel"));
}

Item VanillaItems::STONE_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:stone_spear"));
}

Item VanillaItems::STONE_SWORD() {
    return Item(*ItemDataTable::find("minecraft:stone_sword"));
}

Item VanillaItems::STONEBRICK() {
    return Item(*ItemDataTable::find("minecraft:stonebrick"));
}

Item VanillaItems::STRAY_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:stray_spawn_egg"));
}

Item VanillaItems::STRIDER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:strider_spawn_egg"));
}

Item VanillaItems::STRING() {
    return Item(*ItemDataTable::find("minecraft:string"));
}

Item VanillaItems::SUGAR() {
    return Item(*ItemDataTable::find("minecraft:sugar"));
}

Item VanillaItems::SUGAR_CANE() {
    return Item(*ItemDataTable::find("minecraft:sugar_cane"));
}

Item VanillaItems::SULFUR_CUBE_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:sulfur_cube_bucket"));
}

Item VanillaItems::SULFUR_CUBE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:sulfur_cube_spawn_egg"));
}

Item VanillaItems::SUSPICIOUS_STEW() {
    return Item(*ItemDataTable::find("minecraft:suspicious_stew"));
}

Item VanillaItems::SWEET_BERRIES() {
    return Item(*ItemDataTable::find("minecraft:sweet_berries"));
}

Item VanillaItems::TADPOLE_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:tadpole_bucket"));
}

Item VanillaItems::TADPOLE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:tadpole_spawn_egg"));
}

Item VanillaItems::TALLGRASS() {
    return Item(*ItemDataTable::find("minecraft:tallgrass"));
}

Item VanillaItems::TIDE_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:tide_armor_trim_smithing_template"));
}

Item VanillaItems::TNT_MINECART() {
    return Item(*ItemDataTable::find("minecraft:tnt_minecart"));
}

Item VanillaItems::TORCHFLOWER_SEEDS() {
    return Item(*ItemDataTable::find("minecraft:torchflower_seeds"));
}

Item VanillaItems::TOTEM_OF_UNDYING() {
    return Item(*ItemDataTable::find("minecraft:totem_of_undying"));
}

Item VanillaItems::TRADER_LLAMA_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:trader_llama_spawn_egg"));
}

Item VanillaItems::TRIAL_KEY() {
    return Item(*ItemDataTable::find("minecraft:trial_key"));
}

Item VanillaItems::TRIDENT() {
    return Item(*ItemDataTable::find("minecraft:trident"));
}

Item VanillaItems::TROPICAL_FISH() {
    return Item(*ItemDataTable::find("minecraft:tropical_fish"));
}

Item VanillaItems::TROPICAL_FISH_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:tropical_fish_bucket"));
}

Item VanillaItems::TROPICAL_FISH_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:tropical_fish_spawn_egg"));
}

Item VanillaItems::TURTLE_HELMET() {
    return Item(*ItemDataTable::find("minecraft:turtle_helmet"));
}

Item VanillaItems::TURTLE_SCUTE() {
    return Item(*ItemDataTable::find("minecraft:turtle_scute"));
}

Item VanillaItems::TURTLE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:turtle_spawn_egg"));
}

Item VanillaItems::VEX_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:vex_armor_trim_smithing_template"));
}

Item VanillaItems::VEX_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:vex_spawn_egg"));
}

Item VanillaItems::VILLAGER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:villager_spawn_egg"));
}

Item VanillaItems::VINDICATOR_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:vindicator_spawn_egg"));
}

Item VanillaItems::WANDERING_TRADER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:wandering_trader_spawn_egg"));
}

Item VanillaItems::WARD_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:ward_armor_trim_smithing_template"));
}

Item VanillaItems::WARDEN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:warden_spawn_egg"));
}

Item VanillaItems::WARPED_FUNGUS_ON_A_STICK() {
    return Item(*ItemDataTable::find("minecraft:warped_fungus_on_a_stick"));
}

Item VanillaItems::WARPED_HANGING_SIGN() {
    return Item(*ItemDataTable::find("minecraft:warped_hanging_sign"));
}

Item VanillaItems::WARPED_SIGN() {
    return Item(*ItemDataTable::find("minecraft:warped_sign"));
}

Item VanillaItems::WATER_BUCKET() {
    return Item(*ItemDataTable::find("minecraft:water_bucket"));
}

Item VanillaItems::WAXED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:waxed_copper_door"));
}

Item VanillaItems::WAXED_EXPOSED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:waxed_exposed_copper_door"));
}

Item VanillaItems::WAXED_OXIDIZED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:waxed_oxidized_copper_door"));
}

Item VanillaItems::WAXED_WEATHERED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:waxed_weathered_copper_door"));
}

Item VanillaItems::WAYFINDER_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:wayfinder_armor_trim_smithing_template"));
}

Item VanillaItems::WEATHERED_COPPER_DOOR() {
    return Item(*ItemDataTable::find("minecraft:weathered_copper_door"));
}

Item VanillaItems::WHEAT_SEEDS() {
    return Item(*ItemDataTable::find("minecraft:wheat_seeds"));
}

Item VanillaItems::WHITE_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:white_bundle"));
}

Item VanillaItems::WHITE_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:white_cushion"));
}

Item VanillaItems::WHITE_DYE() {
    return Item(*ItemDataTable::find("minecraft:white_dye"));
}

Item VanillaItems::WHITE_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:white_harness"));
}

Item VanillaItems::WILD_ARMOR_TRIM_SMITHING_TEMPLATE() {
    return Item(*ItemDataTable::find("minecraft:wild_armor_trim_smithing_template"));
}

Item VanillaItems::WIND_CHARGE() {
    return Item(*ItemDataTable::find("minecraft:wind_charge"));
}

Item VanillaItems::WITCH_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:witch_spawn_egg"));
}

Item VanillaItems::WITHER_SKELETON_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:wither_skeleton_spawn_egg"));
}

Item VanillaItems::WITHER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:wither_spawn_egg"));
}

Item VanillaItems::WOLF_ARMOR() {
    return Item(*ItemDataTable::find("minecraft:wolf_armor"));
}

Item VanillaItems::WOLF_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:wolf_spawn_egg"));
}

Item VanillaItems::WOOD() {
    return Item(*ItemDataTable::find("minecraft:wood"));
}

Item VanillaItems::WOODEN_AXE() {
    return Item(*ItemDataTable::find("minecraft:wooden_axe"));
}

Item VanillaItems::WOODEN_HOE() {
    return Item(*ItemDataTable::find("minecraft:wooden_hoe"));
}

Item VanillaItems::WOODEN_PICKAXE() {
    return Item(*ItemDataTable::find("minecraft:wooden_pickaxe"));
}

Item VanillaItems::WOODEN_SHOVEL() {
    return Item(*ItemDataTable::find("minecraft:wooden_shovel"));
}

Item VanillaItems::WOODEN_SLAB() {
    return Item(*ItemDataTable::find("minecraft:wooden_slab"));
}

Item VanillaItems::WOODEN_SPEAR() {
    return Item(*ItemDataTable::find("minecraft:wooden_spear"));
}

Item VanillaItems::WOODEN_SWORD() {
    return Item(*ItemDataTable::find("minecraft:wooden_sword"));
}

Item VanillaItems::WOOL() {
    return Item(*ItemDataTable::find("minecraft:wool"));
}

Item VanillaItems::WRITABLE_BOOK() {
    return Item(*ItemDataTable::find("minecraft:writable_book"));
}

Item VanillaItems::WRITTEN_BOOK() {
    return Item(*ItemDataTable::find("minecraft:written_book"));
}

Item VanillaItems::YELLOW_BUNDLE() {
    return Item(*ItemDataTable::find("minecraft:yellow_bundle"));
}

Item VanillaItems::YELLOW_CUSHION() {
    return Item(*ItemDataTable::find("minecraft:yellow_cushion"));
}

Item VanillaItems::YELLOW_DYE() {
    return Item(*ItemDataTable::find("minecraft:yellow_dye"));
}

Item VanillaItems::YELLOW_HARNESS() {
    return Item(*ItemDataTable::find("minecraft:yellow_harness"));
}

Item VanillaItems::ZOGLIN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:zoglin_spawn_egg"));
}

Item VanillaItems::ZOMBIE_HORSE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:zombie_horse_spawn_egg"));
}

Item VanillaItems::ZOMBIE_NAUTILUS_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:zombie_nautilus_spawn_egg"));
}

Item VanillaItems::ZOMBIE_PIGMAN_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:zombie_pigman_spawn_egg"));
}

Item VanillaItems::ZOMBIE_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:zombie_spawn_egg"));
}

Item VanillaItems::ZOMBIE_VILLAGER_SPAWN_EGG() {
    return Item(*ItemDataTable::find("minecraft:zombie_villager_spawn_egg"));
}

namespace {
    std::unique_ptr<Item> makeItem(const Item &base) {
        return ItemClassRegistry::create(base);
    }

    struct ItemOverrides {
        std::unordered_map<std::string, std::unique_ptr<Item>> mByIdentifier;
    };

    std::atomic<const ItemOverrides *> gItemOverrides{nullptr};

    std::vector<std::unique_ptr<ItemOverrides>> &publishedOverrides() {
        static auto *published = new std::vector<std::unique_ptr<ItemOverrides>>();
        return *published;
    }
}

const std::vector<std::unique_ptr<Item>> &VanillaItems::getAll() {
    static const std::vector<std::unique_ptr<Item>> items = []() {
        std::vector<std::unique_ptr<Item>> result;
        result.reserve(ItemDataTable::getCount() + 1);
        result.push_back(makeItem(AIR()));

        for (size_t i = 0; i < ItemDataTable::getCount(); ++i)
            result.push_back(makeItem(Item(ItemDataTable::at(i))));

        return result;
    }();

    return items;
}

const Item *VanillaItems::fromIdentifier(const std::string &identifier) {
    const ItemOverrides *overrides = gItemOverrides.load(std::memory_order_acquire);
    if (overrides != nullptr) {
        const auto overridden = overrides->mByIdentifier.find(identifier);
        if (overridden != overrides->mByIdentifier.end())
            return overridden->second.get();
    }

    for (const std::unique_ptr<Item> &item: getAll()) {
        if (item->getIdentifier() == identifier)
            return item.get();
    }

    return PluginContentRegistry::getInstance().getItemType(identifier);
}

void VanillaItems::refreshOverrides() {
    auto overrides = std::make_unique<ItemOverrides>();

    for (size_t i = 0; i < ItemDataTable::getCount(); ++i) {
        const Item base(ItemDataTable::at(i));
        if (ItemClassRegistry::findOwner(base.getIdentifier()) != nullptr)
            overrides->mByIdentifier[base.getIdentifier()] = makeItem(base);
    }

    if (overrides->mByIdentifier.empty()) {
        gItemOverrides.store(nullptr, std::memory_order_release);
        return;
    }

    gItemOverrides.store(overrides.get(), std::memory_order_release);
    publishedOverrides().push_back(std::move(overrides));
}
