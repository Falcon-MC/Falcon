import { BlockPermutation, BlockStates, StructureMirrorAxis, StructureRotation, world } from "@minecraft/server";

const air = "minecraft:air";
const stone = "minecraft:stone";
const axis = "pillar_axis";
const cardinal = "minecraft:cardinal_direction";
const half = "minecraft:vertical_half";
const corner = "minecraft:corner";
const facing = "facing_direction";
const railDirection = "rail_direction";
const center = [0, 32];

const dimension = () => world.getDimension("overworld");
const id = type => "minecraft:" + type;
const point = ([x, z], y = 210) => ({ x, y, z });
const coords = ([x, z]) => `${x} 210 ${z}`;
const block = (at, y) => dimension().getBlock(point(at, y));
const resolve = (type, states) => BlockPermutation.resolve(id(type), states);
const values = (permutation, keys) => keys.map(key => permutation.getState(key) ?? null);

function rect([minX, minZ], [maxX, maxZ]) {
    const cells = [];
    for (let z = minZ; z <= maxZ; z++) {
        for (let x = minX; x <= maxX; x++) cells.push([x, z]);
    }
    return cells;
}

function read(at, keys = []) {
    const current = block(at);
    return [current.typeId, ...values(current.permutation, keys)];
}

function write(at, type, states, y) {
    const target = block(at, y);
    if (states) target.setPermutation(resolve(type, states));
    else target.setType(id(type));
}

function reset(cells) {
    for (const at of cells) {
        const surface = block(at);
        if (!surface.isAir) surface.setType(air);
    }
    for (const at of cells) {
        const floor = block(at, 209);
        if (floor.typeId !== stone) floor.setType(stone);
    }
}

function clearDrops(cells) {
    const items = dimension().getEntities({ type: "minecraft:item", location: point(center), maxDistance: 4 });
    for (const item of items) {
        const { x, y, z } = item.location;
        if (y >= 209 && y < 211 && cells.some(([cx, cz]) => cx === Math.floor(x) && cz === Math.floor(z))) {
            item.remove();
        }
    }
}

function inPlot(cells, run, drops = false) {
    reset(cells);
    try {
        return run();
    } finally {
        reset(cells);
        if (drops) clearDrops(cells);
    }
}

function commandResult(text) {
    try {
        return dimension().runCommand(text).successCount ?? null;
    } catch {
        // keep the resulting block observation when the command rejects the operation
        return null;
    }
}

function rejects(run) {
    try {
        run();
        return false;
    } catch {
        return true;
    }
}

function defaultStates(type) {
    const permutation = resolve(type);
    return [permutation.type.id, permutation.getAllStates()];
}

function changeState(type, initial, changes, floor = "stone") {
    return inPlot([center], () => {
        if (floor !== "stone") write(center, floor, null, 209);
        write(center, type, initial);
        const original = block(center).permutation;
        const keys = [...new Set([...Object.keys(initial), ...Object.keys(changes)])];
        let changed = original;
        for (const [key, value] of Object.entries(changes)) changed = changed.withState(key, value);
        block(center).setPermutation(changed);
        return [values(original, keys), values(changed, keys), read(center, keys)];
    });
}

function floorSupport(type, states, original, replacement) {
    const keys = Object.keys(states);
    return inPlot([center], () => {
        write(center, original, null, 209);
        write(center, type, states);
        const placed = read(center, keys);
        write(center, replacement, null, 209);
        return [placed, block(center, 209).typeId, read(center, keys)];
    }, true);
}

function sideSupport(type, states, at, replacement = "air") {
    const keys = Object.keys(states);
    return inPlot([center, at], () => {
        write(at, "stone");
        write(center, type, states);
        const placed = read(center, keys);
        write(at, replacement);
        return [placed, block(at).typeId, read(center, keys)];
    }, true);
}

function neighborChange(type, initial, neighbors, keys) {
    return inPlot([center, ...neighbors.map(([at]) => at)], () => {
        write(center, type, initial);
        const isolated = read(center, keys);
        for (const [at, neighbor, states] of neighbors) write(at, neighbor, states);
        const joined = read(center, keys);
        write(neighbors[0][0], "air");
        return [isolated, joined, read(center, keys)];
    });
}

function paletteAt(at, keys) {
    return keys.length ? read(at, keys) : block(at).typeId;
}

const lineFirst = [-2, 32];
const lineLast = [2, 32];
const line = rect(lineFirst, lineLast);

function fillCase(from, to, target, seeds = [], samples = line, keys = []) {
    return inPlot(samples, () => {
        for (const [at, type, states] of seeds) write(at, type, states);
        const count = commandResult(`fill ${coords(from)} ${coords(to)} ${target}`);
        return [count, samples.map(at => paletteAt(at, keys))];
    });
}

const sourceFirst = [-4, 32];
const sourceLast = [-2, 32];
const targetFirst = [1, 32];
const source = rect(sourceFirst, sourceLast);
const target = rect(targetFirst, [3, 32]);
const cloneSamples = [...source, ...target];
const cloneSourceSeeds = [
    [source[0], "gold_block"],
    [source[2], "iron_block"]
];
const cloneSeeds = [
    ...cloneSourceSeeds,
    [target[0], "stone"],
    [target[1], "dirt"],
    [target[2], "emerald_block"]
];

function cloneCase(mode, seeds = cloneSeeds, keys = [],
    from = sourceFirst, to = sourceLast, destination = targetFirst, samples = cloneSamples) {
    return inPlot(samples, () => {
        for (const [at, type, states] of seeds) write(at, type, states);
        const count = commandResult(`clone ${coords(from)} ${coords(to)} ${coords(destination)} ${mode}`.trimEnd());
        return [count, samples.map(at => paletteAt(at, keys))];
    });
}

const transformFirst = [-5, 30];
const transformLast = [-3, 31];
const transformTarget = [1, 33];
const transformResult = rect(transformTarget, [3, 35]);
const transformPlot = [...rect(transformFirst, transformLast), ...transformResult];

function transform(type, states, rotation, mirror = StructureMirrorAxis.None, method = "api") {
    const name = "parity:blocks_transform";
    const manager = world.structureManager;
    const keys = Object.keys(states);
    return inPlot(transformPlot, () => {
        write(transformFirst, type, states);
        write([-3, 30], "gold_block");
        write([-4, 31], "emerald_block");
        try {
            let count;
            if (method === "command") {
                const saved = commandResult(`structure save ${name} ${coords(transformFirst)} ${coords(transformLast)} false memory true`);
                count = [saved, commandResult(`structure load ${name} ${coords(transformTarget)} ${rotation} ${mirror}`)];
            } else {
                const structure = manager.createFromWorld(name, dimension(), point(transformFirst), point(transformLast),
                    { includeEntities: false });
                manager.place(structure, dimension(), point(transformTarget), { rotation, mirror });
                count = null;
            }
            return [count, read(transformFirst, keys), transformResult.map(at => paletteAt(at, keys))];
        } finally {
            if (method === "command") commandResult(`structure delete ${name}`);
            else if (manager.get(name)) manager.delete(name);
        }
    });
}

const R = StructureRotation;
const M = StructureMirrorAxis;

// down, up, north, south, west, east
const sides = [[0, -1, 0], [0, 1, 0], [0, 0, -1], [0, 0, 1], [-1, 0, 0], [1, 0, 0]];

// a block holding on to its six sides with something to hold on one of them only, for each side: the faces it is left
// with as the block next to it changes, down to the one that names the side
function facesLeft(type) {
    const beside = (index, [x, y, z]) =>
        dimension().getBlock({ x: -5 + (index % 3) * 5 + x, y: 214 + y, z: 29 + Math.floor(index / 3) * 6 + z });
    const here = [0, 0, 0];
    sides.forEach((side, index) => {
        beside(index, side).setType(stone);
        beside(index, here).setPermutation(resolve(type, { multi_face_direction_bits: 63 }));
    });
    const seen = sides.map(() => []);
    let changes = 0;
    const step = () => {
        sides.forEach((side, index) => {
            const { typeId, permutation } = beside(index, here);
            seen[index].push(permutation.getState("multi_face_direction_bits") ?? typeId);
            if (changes < 6) beside(index, sides[index === 1 ? 0 : 1]).setType(changes % 2 ? air : "minecraft:web");
        });
        if (changes++ < 6) return step;
        sides.forEach((side, index) => [side, here].forEach(at => beside(index, at).setType(air)));
        return seen;
    };
    return step;
}

// what a structure leaves of the water it lands in: over kelp, then over plain water
function structureInWater() {
    const name = "parity:blocks_in_water";
    const manager = world.structureManager;
    const kinds = ["air", "stone", "glass", "stone_brick_stairs", "smooth_stone_slab", "oak_fence", "white_carpet"];
    const at = (index, y, z) => dimension().getBlock({ x: -3 + index, y, z });
    const area = (y, z) => [{ x: -3, y, z }, { x: 3, y, z }];
    const fill = (y, z, type) => dimension().runCommand(`fill -3 ${y} ${z} 3 ${y} ${z} ${type}`);
    try {
        fill(213, 30, "stone");
        kinds.forEach((kind, index) => at(index, 214, 30).setType(id(kind)));
        const structure = manager.createFromWorld(name, dimension(), ...area(214, 30), { includeEntities: false });
        return ["kelp", "water"].map(plant => {
            fill(213, 34, "stone");
            fill(214, 34, "water");
            if (plant === "kelp") fill(214, 34, "kelp");
            manager.place(structure, dimension(), { x: -3, y: 214, z: 34 });
            const seen = kinds.map((_, index) => [at(index, 214, 34).typeId, at(index, 214, 34).isWaterlogged]);
            // the second time takes the water the first one leaves
            for (let pass = 0; pass < 2; pass++) fill(214, 34, "air");
            return seen;
        });
    } finally {
        if (manager.get(name)) manager.delete(name);
        for (const z of [30, 34]) for (const y of [214, 213]) fill(y, z, "air");
    }
}

export const blockCases = {
    "blocks.structure.in_water": structureInWater,
    "blocks.multiface.glow_lichen": () => facesLeft("glow_lichen"),
    "blocks.multiface.sculk_vein": () => facesLeft("sculk_vein"),
    "blocks.permutation.default_air": () => defaultStates("air"),
    "blocks.permutation.default_stairs": () => defaultStates("oak_stairs"),
    "blocks.permutation.default_wall": () => defaultStates("cobblestone_wall"),
    "blocks.permutation.partial_stairs"() {
        const permutation = resolve("oak_stairs", { weirdo_direction: 3 });
        return [permutation.getAllStates(), permutation.matches(id("oak_stairs"), { weirdo_direction: 3 }),
            permutation.matches(id("oak_stairs"), { weirdo_direction: 0 })];
    },
    "blocks.permutation.partial_wall"() {
        const permutation = resolve("cobblestone_wall", { wall_connection_type_east: "tall", wall_post_bit: false });
        return [permutation.getAllStates(), permutation.getState("wall_post_bit") ?? null];
    },
    "blocks.permutation.matches_subset"() {
        const permutation = resolve("cauldron", { cauldron_liquid: "water", fill_level: 5 });
        return [permutation.matches(id("cauldron")), permutation.matches(id("cauldron"), { fill_level: 5 }),
            permutation.matches(id("cauldron"), { cauldron_liquid: "lava", fill_level: 5 })];
    },
    "blocks.permutation.all_states_copy"() {
        const permutation = resolve("oak_log", { [axis]: "x" });
        const states = permutation.getAllStates();
        states[axis] = "z";
        return [states[axis], permutation.getState(axis) ?? null];
    },
    "blocks.permutation.invalid_value"() {
        const permutation = resolve("oak_log", { [axis]: "y" });
        return [rejects(() => resolve("oak_log", { [axis]: "north" })),
            rejects(() => permutation.withState(axis, "north")), permutation.getState(axis) ?? null];
    },
    "blocks.permutation.foreign_state"() {
        const permutation = resolve("stone");
        return [permutation.getState(axis) ?? null, rejects(() => permutation.withState(axis, "x")),
            rejects(() => resolve("stone", { [axis]: "x" }))];
    },
    "blocks.permutation.state_domains"() {
        return [axis, half, "upside_down_bit", railDirection].map(key => {
            const state = BlockStates.get(key);
            if (!state) return null;
            const domain = state.validValues;
            return [state.id, Array.isArray(domain) ? domain.slice().sort() : typeof domain];
        });
    },
    "blocks.permutation.world_matches"() {
        return inPlot([center], () => {
            write(center, "oak_stairs", { weirdo_direction: 2, upside_down_bit: true });
            const current = block(center);
            return [current.matches(id("oak_stairs")), current.matches(id("oak_stairs"), { upside_down_bit: true }),
                current.matches(id("oak_stairs"), { weirdo_direction: 1 }), current.matches(id("brick_stairs"))];
        });
    },
    "blocks.permutation.set_type_resets"() {
        return inPlot([center], () => {
            write(center, "oak_log", { [axis]: "x" });
            const before = read(center, [axis]);
            block(center).setType(resolve("birch_log").type);
            return [before, read(center, [axis])];
        });
    },

    "blocks.state.log_axis": () => changeState("oak_log", { [axis]: "x" }, { [axis]: "z" }),
    "blocks.state.deepslate_axis": () => changeState("deepslate", { [axis]: "y" }, { [axis]: "x" }),
    "blocks.state.chain_axis": () => changeState("iron_chain", { [axis]: "z" }, { [axis]: "y" }),
    "blocks.state.slab_half": () => changeState("oak_slab", { [half]: "bottom" }, { [half]: "top" }),
    "blocks.state.stairs_facing": () => changeState("oak_stairs",
        { weirdo_direction: 1, upside_down_bit: true }, { weirdo_direction: 3 }),
    "blocks.state.stairs_corner": () => changeState("brick_stairs",
        { weirdo_direction: 2, [corner]: "none" }, { [corner]: "outer_left" }),
    "blocks.state.stairs_invert": () => changeState("oak_stairs",
        { weirdo_direction: 0, upside_down_bit: false }, { upside_down_bit: true }),
    "blocks.state.trapdoor_open": () => changeState("iron_trapdoor",
        { direction: 2, upside_down_bit: true, open_bit: false }, { open_bit: true }),
    "blocks.state.trapdoor_flip": () => changeState("trapdoor",
        { direction: 1, upside_down_bit: false, open_bit: true }, { direction: 3, upside_down_bit: true }),
    "blocks.state.gate_facing": () => changeState("fence_gate",
        { [cardinal]: "east", open_bit: true }, { [cardinal]: "north" }),
    "blocks.state.barrel_open": () => changeState("barrel",
        { [facing]: 1, open_bit: false }, { open_bit: true }),
    "blocks.state.pumpkin_turn": () => changeState("carved_pumpkin", { [cardinal]: "west" }, { [cardinal]: "south" }),
    "blocks.state.observer_flip": () => changeState("observer",
        { "minecraft:facing_direction": "up", powered_bit: false }, { "minecraft:facing_direction": "north" }),
    "blocks.state.dispenser_face": () => changeState("dispenser",
        { [facing]: 3, triggered_bit: false }, { [facing]: 0 }),
    "blocks.state.beehive_honey": () => changeState("beehive", { direction: 2, honey_level: 0 }, { honey_level: 5 }),
    "blocks.state.standing_sign_turn": () => changeState("standing_sign",
        { ground_sign_direction: 1 }, { ground_sign_direction: 15 }),
    "blocks.state.wheat_growth": () => changeState("wheat", { growth: 1 }, { growth: 7 }, "farmland"),
    "blocks.state.nether_wart_age": () => changeState("nether_wart", { age: 0 }, { age: 3 }, "soul_sand"),
    "blocks.state.cactus_age": () => changeState("cactus", { age: 0 }, { age: 15 }, "sand"),
    "blocks.state.pink_petals": () => changeState("pink_petals",
        { [cardinal]: "east", growth: 0 }, { growth: 3 }, "grass_block"),
    "blocks.state.rail_shape": () => changeState("rail", { [railDirection]: 0 }, { [railDirection]: 6 }),
    "blocks.state.repeater_delay": () => changeState("unpowered_repeater",
        { [cardinal]: "west", repeater_delay: 0 }, { repeater_delay: 3 }),
    "blocks.state.comparator_mode": () => changeState("unpowered_comparator",
        { [cardinal]: "south", output_subtract_bit: false }, { output_subtract_bit: true }),
    "blocks.state.snow_layers": () => changeState("snow_layer", { height: 0, covered_bit: false }, { height: 7 }),
    "blocks.state.cake_bites": () => changeState("cake", { bite_counter: 0 }, { bite_counter: 6 }),
    "blocks.state.composter_ready": () => changeState("composter",
        { composter_fill_level: 6 }, { composter_fill_level: 8 }),
    "blocks.state.cauldron_liquid": () => changeState("cauldron",
        { cauldron_liquid: "water", fill_level: 3 }, { cauldron_liquid: "powder_snow" }),
    "blocks.state.cauldron_level": () => changeState("cauldron",
        { cauldron_liquid: "water", fill_level: 1 }, { fill_level: 6 }),
    "blocks.state.respawn_anchor_charge": () => changeState("respawn_anchor",
        { respawn_anchor_charge: 0 }, { respawn_anchor_charge: 4 }),
    "blocks.state.candle_light": () => changeState("blue_candle", { candles: 3, lit: false }, { lit: true }),
    "blocks.state.copper_bulb_power": () => changeState("copper_bulb",
        { lit: true, powered_bit: false }, { powered_bit: true }),
    "blocks.state.turtle_egg_count": () => changeState("turtle_egg",
        { cracked_state: "cracked", turtle_egg_count: "one_egg" }, { turtle_egg_count: "four_egg" }, "sand"),

    "blocks.support.floor_torch_removed": () => floorSupport("torch", { torch_facing_direction: "top" }, "stone", "air"),
    "blocks.support.floor_torch_replaced": () => floorSupport("torch", { torch_facing_direction: "top" }, "stone", "gold_block"),
    "blocks.support.floor_lantern": () => floorSupport("lantern", { hanging: false }, "stone", "air"),
    "blocks.support.floor_rail": () => floorSupport("rail", { [railDirection]: 1 }, "stone", "air"),
    "blocks.support.floor_powered_rail": () => floorSupport("golden_rail",
        { [railDirection]: 1, rail_data_bit: false }, "stone", "glass"),
    "blocks.support.floor_carpet": () => floorSupport("white_carpet", {}, "stone", "air"),
    "blocks.support.floor_wheat": () => floorSupport("wheat", { growth: 7 }, "farmland", "dirt"),
    "blocks.support.floor_carrots": () => floorSupport("carrots", { growth: 4 }, "farmland", "stone"),
    "blocks.support.floor_wart": () => floorSupport("nether_wart", { age: 2 }, "soul_sand", "sand"),
    "blocks.support.floor_cactus": () => floorSupport("cactus", { age: 0 }, "sand", "dirt"),
    "blocks.support.floor_flower": () => floorSupport("poppy", {}, "grass_block", "stone"),
    "blocks.support.floor_snow": () => floorSupport("snow_layer", { height: 1 }, "stone", "air"),
    "blocks.support.side_torch": () => sideSupport("torch", { torch_facing_direction: "east" }, [-1, 32]),
    "blocks.support.side_ladder": () => sideSupport("ladder", { [facing]: 2 }, [0, 33]),
    "blocks.support.side_ladder_glass": () => sideSupport("ladder", { [facing]: 5 }, [-1, 32], "glass"),
    "blocks.support.side_wall_sign": () => sideSupport("wall_sign", { [facing]: 3 }, [0, 31]),
    "blocks.support.side_button": () => sideSupport("stone_button", { [facing]: 4, button_pressed_bit: false }, [1, 32]),

    "blocks.neighbor.fence_mixed_wood": () => neighborChange("oak_fence", null,
        [[[1, 32], "spruce_fence"], [[0, 31], "stone"]], ["minecraft:connection_east", "minecraft:connection_north"]),
    "blocks.neighbor.fence_nether_brick": () => neighborChange("oak_fence", null,
        [[[-1, 32], "nether_brick_fence"]], ["minecraft:connection_west"]),
    "blocks.neighbor.fence_gate": () => neighborChange("oak_fence", null,
        [[[1, 32], "fence_gate", { [cardinal]: "north" }]], ["minecraft:connection_east"]),
    "blocks.neighbor.pane_corner": () => neighborChange("glass_pane", null,
        [[[1, 32], "white_stained_glass_pane"], [[0, 33], "glass"]], ["minecraft:connection_east", "minecraft:connection_south"]),
    "blocks.neighbor.iron_bars_pane": () => neighborChange("iron_bars", null,
        [[[-1, 32], "glass_pane"]], ["minecraft:connection_west"]),
    "blocks.neighbor.wall_straight_to_end": () => neighborChange("cobblestone_wall", null,
        [[[-1, 32], "andesite_wall"], [[1, 32], "cobblestone_wall"]],
        ["wall_connection_type_west", "wall_connection_type_east", "wall_post_bit"]),
    "blocks.neighbor.wall_glass_and_stone": () => neighborChange("cobblestone_wall", null,
        [[[0, 31], "glass"], [[0, 33], "stone"]], ["wall_connection_type_north", "wall_connection_type_south"]),
    "blocks.neighbor.rail_corner": () => neighborChange("rail", { [railDirection]: 1 },
        [[[1, 32], "rail", { [railDirection]: 1 }], [[0, 33], "rail", { [railDirection]: 0 }]], [railDirection]),
    "blocks.neighbor.stairs_corner": () => neighborChange("oak_stairs", { weirdo_direction: 0, upside_down_bit: false },
        [[[1, 32], "oak_stairs", { weirdo_direction: 2, upside_down_bit: false }]], [corner, "weirdo_direction"]),
    "blocks.neighbor.redstone_wire": () => neighborChange("redstone_wire", null,
        [[[1, 32], "redstone_wire"], [[0, 31], "redstone_block"]], ["redstone_east", "redstone_north", "redstone_signal"]),

    "blocks.fill.replace_default": () => fillCase([-1, 32], [1, 32], "dirt", [[center, "gold_block"]]),
    "blocks.fill.replace_explicit": () => fillCase(lineFirst, lineLast, "stone replace",
        [[[-1, 32], "dirt"], [[1, 32], "stone"]]),
    "blocks.fill.reversed_corners": () => fillCase(lineLast, lineFirst, "gold_block"),
    "blocks.fill.keep_mixed": () => fillCase(lineFirst, lineLast, "dirt keep",
        [[lineFirst, "glass"], [center, "gold_block"], [lineLast, "white_carpet"]]),
    "blocks.fill.keep_occupied": () => fillCase(center, center, "gold_block keep", [[center, "stone"]]),
    "blocks.fill.keep_air_target": () => fillCase(lineFirst, lineLast, "air keep", [[center, "stone"]]),
    "blocks.fill.clear": () => fillCase(lineFirst, lineLast, "air",
        [[lineFirst, "stone"], [center, "gold_block"], [lineLast, "glass"]]),
    "blocks.fill.unchanged": () => fillCase(center, center, "stone", [[center, "stone"]]),
    "blocks.fill.destroy_glass": () => fillCase([-1, 32], [1, 32], "iron_block destroy",
        [[[-1, 32], "glass"], [[1, 32], "glass"]]),
    "blocks.fill.single_layer_outline": () => fillCase([-1, 31], [1, 33], "stone outline",
        [[center, "gold_block"], [[2, 32], "glass"]], rect([-2, 30], [2, 34])),
    "blocks.fill.single_layer_hollow": () => fillCase([-1, 31], [1, 33], "stone hollow",
        [[[-1, 31], "stone"], [center, "gold_block"]], rect([-2, 30], [2, 34])),
    "blocks.fill.chunk_corner": () => fillCase([-1, 31], [0, 32], "emerald_block",
        [], rect([-2, 30], [1, 33])),
    "blocks.fill.negative_x_column": () => fillCase([-8, 34], [-8, 31], "glass",
        [[[-7, 32], "gold_block"]], rect([-8, 30], [-7, 35])),
    "blocks.fill.filter_type": () => fillCase(lineFirst, lineLast, "emerald_block replace dirt",
        [[lineFirst, "dirt"], [center, "stone"], [lineLast, "dirt"]]),
    "blocks.fill.filter_air": () => fillCase(lineFirst, lineLast, "glass replace air",
        [[lineFirst, "stone"], [lineLast, "white_carpet"]]),
    "blocks.fill.filter_absent": () => fillCase(lineFirst, lineLast, "stone replace glass", [[center, "dirt"]]),
    "blocks.fill.filter_log_axis": () => fillCase(lineFirst, lineLast, 'gold_block replace oak_log ["pillar_axis"="x"]',
        [[lineFirst, "oak_log", { [axis]: "x" }], [center, "oak_log", { [axis]: "z" }]], line, [axis]),
    "blocks.fill.set_log_axis": () => fillCase(lineFirst, lineLast, 'oak_log ["pillar_axis"="z"]',
        [[center, "oak_log", { [axis]: "x" }]], line, [axis]),
    "blocks.fill.set_slab_half": () => fillCase([-1, 32], [1, 32], 'oak_slab ["minecraft:vertical_half"="top"] keep',
        [[center, "oak_slab", { [half]: "bottom" }]], line, [half]),
    "blocks.fill.set_stair_states": () => fillCase(lineFirst, lineLast,
        'oak_stairs ["weirdo_direction"=2,"upside_down_bit"=true]', [], line, ["weirdo_direction", "upside_down_bit"]),
    "blocks.fill.same_state": () => fillCase(center, center, 'oak_log ["pillar_axis"="z"]',
        [[center, "oak_log", { [axis]: "z" }]], line, [axis]),

    "blocks.clone.replace_default": () => cloneCase(""),
    "blocks.clone.replace_normal": () => cloneCase("replace normal",
        [...cloneSeeds, [source[1], "dirt"], [target[0], "gold_block"]]),
    "blocks.clone.masked_normal": () => cloneCase("masked normal"),
    "blocks.clone.replace_move": () => cloneCase("replace move"),
    "blocks.clone.masked_move": () => cloneCase("masked move"),
    "blocks.clone.filtered_move": () => cloneCase("filtered move gold_block"),
    "blocks.clone.filtered_type": () => cloneCase("filtered normal gold_block",
        [...cloneSeeds, [source[2], "gold_block"]]),
    "blocks.clone.filtered_absent": () => cloneCase("filtered normal glass"),
    "blocks.clone.filtered_air": () => cloneCase("filtered normal air"),
    "blocks.clone.filtered_log_axis": () => cloneCase('filtered normal oak_log ["pillar_axis"="x"]',
        [[source[0], "oak_log", { [axis]: "x" }], [source[1], "oak_log", { [axis]: "z" }],
            [source[2], "birch_log", { [axis]: "x" }], [target[1], "stone"]], [axis]),
    "blocks.clone.copy_air": () => cloneCase("replace normal", [[target[1], "stone"]]),
    "blocks.clone.mask_all_air": () => cloneCase("masked normal", [[target[1], "stone"]]),
    "blocks.clone.same_destination": () => cloneCase("replace normal", cloneSeeds, [], sourceFirst, sourceLast, sourceFirst),
    "blocks.clone.overlap_normal": () => cloneCase("replace normal", cloneSourceSeeds, [], sourceFirst, sourceLast, [-3, 32],
        rect(sourceFirst, [0, 32])),
    "blocks.clone.overlap_force_right": () => cloneCase("replace force", cloneSourceSeeds, [], sourceFirst, sourceLast, [-3, 32],
        rect(sourceFirst, [0, 32])),
    "blocks.clone.overlap_force_left": () => cloneCase("replace force", cloneSourceSeeds, [], sourceFirst, sourceLast, [-5, 32],
        rect([-5, 32], [-1, 32])),
    "blocks.clone.overlap_force_masked": () => cloneCase("masked force", cloneSourceSeeds, [], sourceFirst, sourceLast, [-3, 32],
        rect(sourceFirst, [0, 32])),
    "blocks.clone.overlap_move": () => cloneCase("replace move", cloneSourceSeeds, [], sourceFirst, sourceLast, [-3, 32],
        rect(sourceFirst, [0, 32])),
    "blocks.clone.reversed_corners": () => cloneCase("masked normal", cloneSeeds, [], sourceLast, sourceFirst),
    "blocks.clone.copy_stair_states": () => cloneCase("replace normal",
        [[source[0], "oak_stairs", { weirdo_direction: 2, upside_down_bit: true }],
            [source[2], "brick_stairs", { weirdo_direction: 1, upside_down_bit: false }]],
        ["weirdo_direction", "upside_down_bit"]),
    "blocks.clone.chunk_corner_move": () => cloneCase("masked move",
        [[[-1, 31], "gold_block"], [[0, 32], "iron_block"], [[2, 34], "glass"]], [],
        [-1, 31], [0, 32], [2, 33], rect([-2, 30], [4, 35])),

    "blocks.transform.layout_identity": () => transform("stone", {}, R.None),
    "blocks.transform.layout_90": () => transform("stone", {}, R.Rotate90),
    "blocks.transform.layout_180": () => transform("stone", {}, R.Rotate180),
    "blocks.transform.layout_270": () => transform("stone", {}, R.Rotate270),
    "blocks.transform.layout_mirror_x": () => transform("stone", {}, R.None, M.X),
    "blocks.transform.layout_mirror_z": () => transform("stone", {}, R.None, M.Z),
    "blocks.transform.layout_mirror_both": () => transform("stone", {}, R.None, M.XZ),
    "blocks.transform.layout_mirror_then_rotate": () => transform("stone", {}, R.Rotate90, M.X),
    "blocks.transform.log_axis_90": () => transform("oak_log", { [axis]: "x" }, R.Rotate90),
    "blocks.transform.log_axis_180": () => transform("oak_log", { [axis]: "z" }, R.Rotate180),
    "blocks.transform.pumpkin_cardinal": () => transform("carved_pumpkin", { [cardinal]: "north" }, R.Rotate270),
    "blocks.transform.observer_facing": () => transform("observer", { "minecraft:facing_direction": "west" }, R.Rotate90, M.X),
    "blocks.transform.dispenser_facing": () => transform("dispenser", { [facing]: 3 }, R.Rotate90),
    "blocks.transform.stairs_upside_down": () => transform("oak_stairs",
        { weirdo_direction: 1, upside_down_bit: true }, R.Rotate90),
    "blocks.transform.stairs_corner_mirror": () => transform("brick_stairs",
        { weirdo_direction: 2, [corner]: "outer_left" }, R.None, M.X),
    "blocks.transform.trapdoor_open": () => transform("trapdoor",
        { direction: 1, upside_down_bit: true, open_bit: true }, R.Rotate270, M.Z),
    "blocks.transform.rail_curve": () => transform("rail", { [railDirection]: 7 }, R.Rotate90, M.Z),
    "blocks.transform.sign_yaw": () => transform("standing_sign", { ground_sign_direction: 1 }, R.Rotate90, M.Z),
    "blocks.transform.command_rotate": () => transform("carved_pumpkin", { [cardinal]: "east" }, "90_degrees", "none", "command"),
    "blocks.transform.command_mirror": () => transform("oak_stairs",
        { weirdo_direction: 2, upside_down_bit: true }, "0_degrees", "z", "command")
};
