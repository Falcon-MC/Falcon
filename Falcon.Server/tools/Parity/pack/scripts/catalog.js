import { world } from "@minecraft/server";

// one case for each block or mob: the same small experiment, set up for all of them at once
export const all = `
    activator_rail allium amethyst_block amethyst_cluster ancient_debris andesite anvil azalea azalea_leaves
    azalea_leaves_flowered azure_bluet bamboo bamboo_block bamboo_mosaic barrel barrier basalt beacon bed bedrock
    bee_nest beehive beetroot bell big_dripleaf blackstone blast_furnace blue_ice blue_orchid bone_block bookshelf
    brewing_stand brick_block brown_mushroom brown_mushroom_block budding_amethyst bush cactus cactus_flower cake
    calcite calibrated_sculk_sensor campfire candle candle_cake carrots cartography_table carved_pumpkin cauldron
    cave_vines cave_vines_body_with_berries cave_vines_head_with_berries chain_command_block chest chipped_anvil
    chiseled_bookshelf chiseled_cinnabar chiseled_copper chiseled_deepslate chiseled_nether_bricks
    chiseled_polished_blackstone chiseled_quartz_block chiseled_resin_bricks chiseled_sandstone
    chiseled_stone_bricks chiseled_sulfur chiseled_tuff chiseled_tuff_bricks chorus_flower chorus_plant cinnabar
    cinnabar_bricks clay closed_eyeblossom coal_block coal_ore coarse_dirt cobbled_deepslate cobblestone
    cobblestone_wall cocoa command_block composter conduit copper_bars copper_block copper_bulb copper_chain
    copper_chest copper_door copper_golem_statue copper_grate copper_lantern copper_ore copper_torch copper_trapdoor
    cornflower cracked_deepslate_bricks cracked_polished_blackstone_bricks cracked_stone_bricks crafter
    crafting_table creaking_heart creeper_head crimson_fungus crimson_hyphae crimson_nylium crimson_roots
    crimson_stem crying_obsidian cut_copper cut_copper_slab cut_sandstone damaged_anvil dandelion dark_prismarine
    daylight_detector daylight_detector_inverted dead_brain_coral dead_brain_coral_block dead_brain_coral_fan
    dead_brain_coral_wall_fan deadbush decorated_pot deepslate deepslate_bricks deepslate_diamond_ore
    deepslate_redstone_ore deepslate_tiles detector_rail diamond_block diamond_ore diorite dirt dirt_with_roots
    dispenser dragon_egg dragon_head dried_ghast dried_kelp_block dripstone_block dropper emerald_block emerald_ore
    enchanting_table end_bricks end_portal_frame end_rod end_stone end_stone_brick_wall ender_chest farmland
    fence_gate fern firefly_bush fletching_table flower_pot flowering_azalea frame frog_spawn furnace
    gilded_blackstone glass glass_pane glow_frame glow_lichen glowstone gold_block gold_ore golden_dandelion
    golden_rail granite grass grass_block grass_path gravel grindstone hanging_roots hardened_clay hay_block
    heavy_core heavy_weighted_pressure_plate honey_block honeycomb_block hopper ice ice_crystal icicle
    infested_deepslate infested_stone iron_bars iron_block iron_chain iron_door iron_ore iron_trapdoor jigsaw
    jukebox kelp ladder lantern lapis_block lapis_ore large_amethyst_bud large_fern leaf_litter lectern lever
    light_weighted_pressure_plate lightning_rod lilac lily_of_the_valley lit_blast_furnace lit_furnace lit_pumpkin
    lit_redstone_lamp lit_smoker lodestone loom magma mangrove_propagule mangrove_roots medium_amethyst_bud
    melon_block melon_stem mob_spawner moss_block moss_carpet mossy_cobblestone mossy_stone_bricks mud mud_bricks
    muddy_mangrove_roots mushroom_stem mycelium nether_brick nether_brick_fence nether_gold_ore nether_sprouts
    nether_wart nether_wart_block netherite_block netherrack normal_stone_slab noteblock oak_fence oak_hanging_sign
    oak_leaves oak_log oak_planks oak_sapling oak_shelf oak_slab oak_stairs oak_wood observer obsidian
    ochre_froglight open_eyeblossom oxeye_daisy packed_ice packed_mud pale_hanging_moss pale_moss_block
    pale_moss_carpet pearlescent_froglight peony petrified_oak_slab piglin_head pink_petals piston pitcher_crop
    pitcher_plant player_head podzol pointed_dripstone polished_basalt polished_blackstone
    polished_blackstone_bricks polished_blackstone_button polished_blackstone_pressure_plate polished_cinnabar
    polished_deepslate polished_sulfur polished_tuff poppy potatoes potent_sulfur powder_snow powered_comparator
    powered_repeater prismarine prismarine_bricks pumpkin pumpkin_stem purpur_block purpur_pillar quartz_block
    quartz_bricks quartz_ore quartz_pillar rail raw_copper_block raw_gold_block raw_iron_block red_mushroom
    red_mushroom_block red_nether_brick red_poplar_leaves red_sand red_sandstone red_shrub redstone_block
    redstone_lamp redstone_ore redstone_torch redstone_wire reeds reinforced_deepslate repeating_command_block
    resin_block resin_bricks resin_clump respawn_anchor rose_bush sand sandstone scaffolding sculk sculk_catalyst
    sculk_sensor sculk_shrieker sculk_vein sea_lantern sea_pickle seagrass shelf_mushroom short_dry_grass
    short_grass shroomlight skeleton_skull slime small_amethyst_bud small_dripleaf_block smithing_table smoker
    smooth_basalt smooth_quartz smooth_sandstone smooth_stone sniffer_egg snow snow_layer soul_campfire soul_lantern
    soul_sand soul_soil soul_torch sponge spore_blossom standing_banner standing_sign sticky_piston stone
    stone_bricks stone_button stone_pressure_plate stonecutter_block straw_bed stripped_oak_log structure_block
    structure_void sulfur sulfur_bricks sulfur_spike sunflower suspicious_gravel suspicious_sand sweet_berry_bush
    tall_dry_grass tall_grass target tinted_glass torch torchflower torchflower_crop trapdoor trapped_chest
    trial_spawner trip_wire tripwire_hook tuff tuff_bricks turtle_egg twisting_vines undyed_shulker_box
    unlit_redstone_torch unpowered_comparator unpowered_repeater vault verdant_froglight vine wall_banner wall_sign
    warped_fungus warped_hyphae warped_nylium warped_roots warped_stem warped_wart_block waterlily web weeping_vines
    wet_sponge wheat white_candle white_candle_cake white_carpet white_concrete white_concrete_powder
    white_glazed_terracotta white_shulker_box white_stained_glass white_stained_glass_pane white_terracotta
    white_tulip white_wool white_wool_slab wildflowers wither_rose wither_skeleton_skull wooden_button wooden_door
    wooden_pressure_plate zombie_head
`.trim().split(/\s+/);

export const mobs = `
    allay armadillo armor_stand arrow axolotl bat bee blaze bogged boat breeze camel cat cave_spider chest_boat
    chest_minecart chicken cod command_block_minecart copper_golem cow creaking creeper dolphin donkey drowned
    elder_guardian ender_crystal enderman endermite evocation_illager falling_block fox frog ghast glow_squid goat
    guardian happy_ghast hoglin hopper_minecart horse husk iron_golem leash_knot llama magma_cube minecart mooshroom
    mule nautilus npc ocelot painting panda parrot phantom pig piglin piglin_brute pillager polar_bear pufferfish
    rabbit ravager salmon sheep shulker silverfish skeleton skeleton_horse slime sniffer snow_golem snowball spider
    squid stray strider tadpole tnt tnt_minecart trader_llama trident tropicalfish turtle vex villager_v2 vindicator
    wandering_trader warden witch wither wither_skeleton wolf zoglin zombie zombie_horse zombie_pigman
    zombie_villager_v2 zombie_nautilus parched camel_husk
`.trim().split(/\s+/);

const dim = () => world.getDimension("overworld");
const short = id => id.replace("minecraft:", "");
const run = command => { try { return dim().runCommand(command).successCount; } catch { return -1; } };
const at = (x, y, z) => dim().getBlock({ x, y, z });
const type = (x, y, z) => {
    const id = short(at(x, y, z).typeId);
    return id.startsWith("flowing_") ? id.slice(8) : id;
};
const put = (x, y, z, id) => {
    try {
        at(x, y, z).setType("minecraft:" + id);
        return true;
    } catch {
        return false;
    }
};

// builds a cell for each block, waits, then reads them all: the first case does it, the others take their share.
// It waits in steps of 30 ticks.
function experiment(name, columns, rows, step, bottom, height, steps, layer, build, observe, blocks = all) {
    const perLayer = columns.length * rows;
    const cells = blocks.map((id, i) => ({
        id,
        x: columns[i % columns.length],
        y: bottom + Math.floor(i / perLayer) * height,
        z: 1 + (Math.floor(i / columns.length) % rows) * step
    }));
    const levels = [...new Set(cells.map(cell => cell.y))];
    const clear = () => {
        for (const y of levels) for (let from = y - 3; from <= y + 1; from++) run(`fill -8 ${from} 0 8 ${from} 60 air`);
        run("kill @e[type=item]");
        run("kill @e[type=falling_block]");
    };

    let seen;
    const first = () => {
        clear();
        // nothing decays, grows or rusts by chance meanwhile
        run("gamerule randomtickspeed 0");
        for (const y of levels) layer(y);
        const placed = cells.map(build);
        let left = steps;
        const wait = () => {
            if (left-- > 0) return wait;
            seen = cells.map((cell, i) => placed[i] ? observe(cell) : ["missing"]);
            clear();
            run("gamerule randomtickspeed 1");
            return seen[0];
        };
        return wait;
    };
    return Object.fromEntries(blocks.map((id, i) => [`catalog.${name}.${id}`, () => {
        if (i === 0) return first();
        if (!seen) throw new Error("The cells were not read");
        return seen[i];
    }]));
}

// a piston pushes it: it moves, breaks or holds
const pushed = experiment("pushed", [-8, -3, 2], 30, 2, 230, 4, 2,
    y => run(`fill -8 ${y - 1} 0 8 ${y - 1} 60 obsidian`),
    ({ id, x, y, z }) => {
        // a piston's number is that of the side opposite to its head
        run(`setblock ${x + 1} ${y} ${z} piston ["facing_direction"=4]`);
        const placed = put(x + 2, y, z, id);
        put(x, y, z, "redstone_block");
        return placed;
    },
    ({ x, y, z }) => [type(x + 1, y, z), type(x + 2, y, z), type(x + 3, y, z)]);

// water reaches it: it breaks, holds or takes the water in, and lets it through or not
const washed = experiment("washed", [-7, -3, 1, 5], 29, 2, 250, 4, 2,
    y => {
        run(`fill -8 ${y - 1} 0 8 ${y - 1} 60 dirt`);
        run(`fill -8 ${y} 0 8 ${y} 60 glass`);
    },
    ({ id, x, y, z }) => {
        put(x + 2, y, z, "air");
        const placed = put(x + 1, y, z, id);
        put(x, y, z, "water");
        return placed;
    },
    ({ x, y, z }) => [type(x + 1, y, z), at(x + 1, y, z).isWaterlogged, type(x + 2, y, z)]);

// its floor goes: it stays, falls or breaks
const loosened = experiment("loosened", [-8, -6, -4, -2, 0, 2, 4, 6, 8], 30, 2, 266, 5, 2,
    y => run(`fill -8 ${y - 3} 0 8 ${y - 3} 60 glass`),
    ({ id, x, y, z }) => {
        put(x, y - 1, z, "stone");
        const placed = put(x, y, z, id);
        put(x, y - 1, z, "air");
        return placed;
    },
    // an anvil may crack or break as it lands: only its fall counts
    ({ id, x, y, z }) => id.endsWith("anvil") ? [type(x, y, z)] : [type(x, y, z), type(x, y - 1, z), type(x, y - 2, z)],
    // these leave water behind them, which runs over the other cells
    all.filter(id => !["kelp", "sea_pickle", "seagrass"].includes(id)));

const traits = ["can_climb", "can_fly", "can_power_jump", "fire_immune", "floats_in_liquid", "inventory", "is_stackable",
    "leashable", "lava_movement", "movement", "navigation.climb", "navigation.fly", "navigation.generic",
    "navigation.hover", "navigation.walk", "projectile", "push_through", "rideable", "tameable", "tamemount",
    "underwater_movement", "wants_jockey"];
// what a mob draws at its spawn: one draw is kept, or the drawn part is left out
const professions = ["armorer", "artisan", "blacksmith", "butcher", "cartographer", "cleric", "craftsman", "farmer", "fisherman",
    "fletcher", "leatherworker", "librarian", "nitwit", "peasant", "priest", "shepherd", "stone_mason", "toolsmith",
    "weaponsmith", "unskilled"];
const speedRanges = { horse: [0.1125, 0.3375], zombie_horse: [0.205, 0.275] };
const isOtherDraw = (id, mob, speed) => (id === "panda" && speed < 0.1)
    || (id === "panda" && mob.getComponent("minecraft:type_family")?.getTypeFamilies().some(f => f.startsWith("panda_")))
    || (id === "strider" && mob.hasComponent("minecraft:rideable"))
    || (["slime", "magma_cube"].includes(id) && mob.getComponent("minecraft:variant")?.value !== 1);
// an adult's families, its speed, what its components say it can do and its seats
const facts = id => () => {
    for (let attempt = 0; attempt < 60; attempt++) {
        let mob;
        try {
            mob = dim().spawnEntity("minecraft:" + id, { x: 0.5, y: 212, z: 5.5 });
        } catch {
            return ["cannot be summoned"];
        }
        try {
            if (mob.hasComponent("minecraft:is_baby")) continue;
            const families = mob.getComponent("minecraft:type_family")?.getTypeFamilies()
                .filter(family => !professions.includes(family)).sort() ?? null;
            let speed = mob.getComponent("minecraft:movement")?.defaultValue ?? null;
            if (isOtherDraw(id, mob, speed)) continue;
            const range = speedRanges[id];
            if (range && speed >= range[0] - 1e-4 && speed <= range[1] + 1e-4) speed = range[0];
            const holds = traits.filter(trait => mob.hasComponent("minecraft:" + trait));
            const seats = mob.getComponent("minecraft:rideable")?.seatCount ?? null;
            return [families, speed === null ? null : Math.round(speed * 1e4) / 1e4, holds, seats];
        } finally {
            if (mob.isValid) mob.remove();
        }
    }
    return ["always a baby"];
};

export const catalogCases = {
    ...pushed,
    ...washed,
    ...loosened,
    ...Object.fromEntries(mobs.map(id => ["catalog.mob." + id, facts(id)]))
};
