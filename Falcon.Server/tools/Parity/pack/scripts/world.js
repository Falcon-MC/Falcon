import { BlockPermutation, EntityTypes, system, world } from "@minecraft/server";

const short = id => id.replace("minecraft:", "");

// their size or health is drawn at the spawn; the agent belongs to Education Edition
const random = new Set(["agent", "donkey", "horse", "llama", "magma_cube", "mule", "slime", "trader_llama"]);
// the health every summoned actor starts with, and which have none
const health = () => EntityTypes.getAll().map(type => type.id).filter(id => !random.has(short(id))).sort().map(id => {
    try {
        const mob = world.getDimension("overworld").spawnEntity(id, { x: 0.5, y: 210, z: 5.5 });
        const read = mob.getComponent("minecraft:health");
        const seen = read ? [short(id), read.currentValue, read.effectiveMax, read.defaultValue] : null;
        mob.remove();
        return seen;
    } catch {
        return null;
    }
}).filter(Boolean);

const overworld = () => world.getDimension("overworld");
const run = command => { try { return overworld().runCommand(command).successCount; } catch { return -1; } };
const floors = ["grass_block", "dirt", "podzol", "mycelium", "stone", "sand", "gravel", "farmland", "crimson_nylium",
    "netherrack", "glass", "oak_leaves", "oak_log", "smooth_stone_slab"];
// which floors hold a mushroom under the sky and in the dark, once something beside it changes
const mushroomFloors = kind => () => {
    run("time set noon");
    run("fill -8 209 0 8 209 14 stone"); run("fill -8 210 0 8 216 14 air");
    run("fill -8 210 7 8 214 13 stone"); run("fill -7 211 8 7 213 12 air");
    const cells = floors.flatMap((floor, i) => [[floor, i - 7, 210, 3], [floor, i - 7, 210, 10]]);
    for (const [floor, x, y, z] of cells) overworld().getBlock({ x, y, z }).setPermutation(BlockPermutation.resolve("minecraft:" + floor));
    return () => {
        const placed = cells.map(([, x, y, z]) => run(`setblock ${x} ${y + 1} ${z} ${kind}`));
        return () => {
            const stood = cells.map(([, x, y, z]) => short(overworld().getBlock({ x, y: y + 1, z }).typeId));
            for (const [, x, y, z] of cells) overworld().getBlock({ x, y: y + 2, z }).setType("minecraft:glass");
            return () => {
                const seen = cells.map(([floor, x, y, z], i) =>
                    [floor + (z === 3 ? " sky" : " dark"), placed[i], stood[i], short(overworld().getBlock({ x, y: y + 1, z }).typeId)]);
                run("fill -8 210 0 8 216 14 air");
                return seen;
            };
        };
    };
};
// how a mushroom spreads over a floor at a high random tick speed
const spread = (kind, floor, dark) => () => {
    run("time set noon");
    run("fill -8 209 0 8 209 16 stone"); run("fill -8 210 0 8 216 16 air");
    if (dark) { run("fill -8 210 0 8 214 16 stone"); run("fill -7 211 1 7 213 15 air"); }
    run(`fill -7 210 1 7 210 15 ${floor}`);
    run(`setblock 0 211 8 ${kind}`);
    return () => {
        run("gamerule randomtickspeed 500");
        let left = 30;
        const wait = () => {
            let count = 0;
            for (let x = -7; x <= 7; x++) for (let z = 1; z <= 15; z++)
                count += overworld().getBlock({ x, y: 211, z }).typeId === "minecraft:" + kind;
            if (count < 5 && left-- > 0) return wait;
            run("gamerule randomtickspeed 1");
            run("fill -8 209 0 8 209 16 stone"); run("fill -8 210 0 8 216 16 air");
            return count;
        };
        return wait;
    };
};

export const worldCases = {
    "entities.component.health_of_all": health,
    "blocks.mushroom.brown_floors": mushroomFloors("brown_mushroom"),
    "blocks.mushroom.red_floors": mushroomFloors("red_mushroom"),
    "blocks.mushroom.spread_grass_sky": spread("brown_mushroom", "grass_block", false),
    // how fast it spreads is drawn: only what it ends at counts
    "blocks.mushroom.spread_stone_dark": spread("brown_mushroom", "stone", true),
    "blocks.mushroom.spread_mycelium_sky": spread("red_mushroom", "mycelium", false)
};
