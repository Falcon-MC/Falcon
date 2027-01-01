import { BlockPermutation, EffectTypes, ItemStack, system, world } from "@minecraft/server";

import { aiCases } from "./ai.js";
import { blockCases } from "./blocks.js";
import { catalogCases } from "./catalog.js";
import { combatCases } from "./combat.js";
import { entityCases } from "./entities.js";
import { itemCases } from "./items.js";
import { redstoneCases } from "./redstone.js";
import { surfaceCases } from "./surface.js";
import { worldCases } from "./world.js";

const emit = record => console.warn("FALCON_PARITY " + JSON.stringify(record));
const pos = (x, z) => ({ x, y: 210, z });
let dim;
const block = (x, z) => dim.getBlock(pos(x, z));
const container = (x, z) => block(x, z).getComponent("minecraft:inventory").container;
const command = text => dim.runCommand(text).successCount;
const slots = c => Array.from({ length: c.size }, (_, i) => {
    const item = c.getItem(i);
    return item && [i, item.typeId, item.amount, item.nameTag ?? null, item.getLore()];
}).filter(Boolean);

function chest(x, z) {
    command(`setblock ${x} 210 ${z} chest`);
    return container(x, z);
}

// Set up each drop independently. A bulk fill during world startup can miss
// columns, which otherwise makes a successful fall look like a lost block.
function prepareDrop(x, z) {
    const floor = dim.getBlock({ x, y: 209, z });
    if (floor.typeId !== "minecraft:stone") floor.setType("minecraft:stone");
    if (dim.getBlock({ x, y: 209, z }).typeId !== "minecraft:stone")
        throw new Error("Missing gravity test floor");
}

const events = [];
let watching = false;
function watch(signal, read) {
    signal.subscribe(event => {
        if (watching) {
            try {
                const value = read(event);
                if (value) events.push(value);
            } catch (error) {
                emit({ fatal: String(error) });
            }
        }
    });
}

const cases = {
    "fill.chunk_boundary"() {
        const count = command("fill -2 210 1 2 210 1 stone");
        return [count, [-3, -2, -1, 0, 1, 2, 3].map(x => block(x, 1).typeId)];
    },
    "fill.keep"() {
        block(0, 2).setType("minecraft:gold_block");
        const count = command("fill -1 210 2 1 210 2 dirt keep");
        return [count, [-1, 0, 1].map(x => block(x, 2).typeId)];
    },
    "clone.move"() {
        block(-3, 3).setType("minecraft:emerald_block");
        command("clone -3 210 3 -3 210 3 2 210 3 replace move");
        return [block(-3, 3).typeId, block(2, 3).typeId];
    },
    "clone.masked"() {
        block(-3, 4).setType("minecraft:gold_block");
        block(3, 4).setType("minecraft:stone");
        command("clone -3 210 4 -2 210 4 2 210 4 masked normal");
        return [block(2, 4).typeId, block(3, 4).typeId];
    },
    "block.wheat"() {
        dim.getBlock({ x: 5, y: 209, z: 1 }).setType("minecraft:farmland");
        const crop = block(5, 1);
        crop.setPermutation(BlockPermutation.resolve("minecraft:wheat", { growth: 5 }));
        return [crop.typeId, crop.permutation.getAllStates()];
    },
    "block.stairs"() {
        const stairs = block(5, 2);
        stairs.setPermutation(BlockPermutation.resolve("minecraft:oak_stairs",
            { upside_down_bit: true, weirdo_direction: 3 }));
        return [stairs.typeId, stairs.permutation.getAllStates()];
    },
    "block.chest_component"() {
        block(6, 6).setType("minecraft:chest");
        const placed = block(6, 6);
        return [placed.typeId, placed.getComponent("minecraft:inventory")?.container?.size ?? null];
    },
    "chest.merge_stacks"() {
        const c = chest(-6, 6);
        c.setItem(0, new ItemStack("minecraft:ender_pearl", 15));
        const left = c.addItem(new ItemStack("minecraft:ender_pearl", 3));
        return [c.size, slots(c), left?.amount ?? 0];
    },
    "chest.full"() {
        const c = chest(-3, 6);
        for (let i = 0; i < c.size; i++) c.setItem(i, new ItemStack("minecraft:stone", 64));
        const left = c.addItem(new ItemStack("minecraft:stone", 2));
        return [c.emptySlotsCount, c.getItem(0).amount, left?.amount ?? 0];
    },
    "chest.clone_metadata"() {
        const c = chest(0, 6);
        const item = new ItemStack("minecraft:diamond", 7);
        item.nameTag = "Test";
        item.setLore(["one", "two"]);
        c.setItem(4, item);
        command("clone 0 210 6 0 210 6 3 210 6");
        c.setItem(4, undefined);
        return [slots(c), slots(container(3, 6))];
    },
    "chest.double_clone"() {
        command("fill -5 210 9 -4 210 9 chest");
        const source = container(-5, 9);
        source.setItem(0, new ItemStack("minecraft:apple", 3));
        command("clone -5 210 9 -4 210 9 2 210 9");
        return [source.size, container(2, 9).size, container(3, 9).size, slots(container(3, 9))];
    },
    "chest.partial_clone"() {
        command("fill -2 210 8 -1 210 8 chest");
        command("clone -2 210 8 -2 210 8 6 210 8");
        const copy = block(6, 8);
        return [container(-2, 8).size, copy.typeId, copy.getComponent("minecraft:inventory")?.container?.size ?? null];
    },
    "structure.chest"() {
        const c = chest(-6, 11);
        c.setItem(1, new ItemStack("minecraft:apple", 6));
        command("structure save parity:box -6 210 11 -6 210 11 false memory true");
        c.setItem(1, undefined);
        command("structure load parity:box 6 210 11");
        return [slots(c), slots(container(6, 11))];
    },
    "item.durability"() {
        return ["iron_pickaxe", "diamond_sword", "crossbow", "trident", "shears"].map(name => {
            const item = new ItemStack("minecraft:" + name);
            const durability = item.getComponent("minecraft:durability");
            durability.damage = 3;
            const copy = item.clone();
            const damage = copy.getComponent("minecraft:durability").damage;
            return [durability.maxDurability, damage, copy.typeId];
        });
    },
    "item.stack_metadata"() {
        const a = new ItemStack("minecraft:stone");
        const b = new ItemStack("minecraft:stone", 5);
        const initial = a.isStackableWith(b);
        b.nameTag = "Named";
        const named = a.isStackableWith(b);
        a.nameTag = "Named";
        const both = a.isStackableWith(b);
        b.setLore(["extra"]);
        return [initial, named, both, a.isStackableWith(b)];
    },
    "item.clone"() {
        const original = new ItemStack("minecraft:apple", 5);
        original.setLore(["first"]);
        const copy = original.clone();
        copy.amount = 2;
        copy.setLore(["second"]);
        return [original.amount, original.getLore(), copy.amount, copy.getLore()];
    },
    "item.stack_limits"() {
        return ["stone", "ender_pearl", "diamond_sword", "snowball", "bucket", "honey_bottle"]
            .map(name => new ItemStack("minecraft:" + name).maxAmount);
    },
    "scoreboard.add"() {
        const obj = world.scoreboard.addObjective("parity", "Parity");
        obj.setScore("subject", -3);
        obj.addScore("subject", 8);
        const score = obj.getScore("subject");
        obj.removeParticipant("subject");
        return [score, obj.hasParticipant("subject")];
    },
    "entity.effect"() {
        const cow = dim.spawnEntity("minecraft:cow", pos(4, 11));
        cow.addEffect("speed", 100, { amplifier: 2 });
        const effect = cow.getEffect("speed");
        const result = [effect.typeId, effect.amplifier, effect.duration];
        cow.removeEffect("speed");
        result.push(cow.getEffect("speed") === undefined);
        cow.remove();
        return result;
    },
    "entity.effect_names"() {
        const cow = dim.spawnEntity("minecraft:cow", pos(4, 11));
        const values = [];
        const before = e => values.push(e.effectType);
        world.beforeEvents.effectAdd.subscribe(before);
        try {
            for (const id of ["speed", "haste", "mining_fatigue"]) {
                const effect = cow.addEffect(id, 100);
                values.push(EffectTypes.get(id).getName(), effect.typeId);
            }
            return values;
        } finally {
            world.beforeEvents.effectAdd.unsubscribe(before);
            cow.remove();
        }
    },
    "entity.damage"() {
        const pig = dim.spawnEntity("minecraft:pig", pos(-4, 11));
        const health = pig.getComponent("minecraft:health");
        const before = health.currentValue;
        const accepted = pig.applyDamage(3);
        const result = [before, accepted, health.currentValue];
        pig.remove();
        return result;
    },
    "events.spawn_effect_hurt"() {
        watch(world.afterEvents.entitySpawn, e => e.entity.typeId === "minecraft:sheep" && ["spawn", e.entity.typeId]);
        watch(world.afterEvents.effectAdd, e => e.entity.typeId === "minecraft:sheep" && ["effect", e.effect.typeId]);
        watch(world.afterEvents.entityHurt, e => e.hurtEntity.typeId === "minecraft:sheep" && ["hurt", e.damage]);
        watching = true;
        const sheep = dim.spawnEntity("minecraft:sheep", pos(0, 12));
        sheep.addEffect("speed", 100);
        sheep.applyDamage(1);
        return () => {
            watching = false;
            sheep.remove();
            if (!events.length) throw new Error("No events observed");
            return events;
        };
    },
    "gravity.sand_command"() {
        prepareDrop(-6, 12);
        command("setblock -6 214 12 sand");
        return () => [210, 211, 212, 213, 214].map(y => dim.getBlock({ x: -6, y, z: 12 }).typeId);
    },
    "gravity.sand"() {
        prepareDrop(6, 12);
        dim.getBlock({ x: 6, y: 214, z: 12 }).setType("minecraft:sand");
        return () => [210, 211, 212, 213, 214].map(y => dim.getBlock({ x: 6, y, z: 12 }).typeId);
    }
};

// Keep the original column checks above. These controls distinguish a delayed
// landing from a missing floor, an item drop and a block still in flight.
for (const [mode, x] of [["command", -5], ["script", 5]]) {
    cases["gravity.trace_" + mode] = () => {
        const z = 15;
        prepareDrop(x, z);
        const at = y => dim.getBlock({ x, y, z });
        const sample = () => {
            const nearby = dim.getEntities({ location: { x: x + 0.5, y: 212, z: z + 0.5 }, maxDistance: 4 })
                .filter(e => e.typeId === "minecraft:falling_block" || e.typeId === "minecraft:item")
                .map(e => [e.typeId, Math.floor(e.location.y)]).sort();
            return [[209, 210, 211, 212, 213, 214].map(y => at(y).typeId), nearby];
        };
        if (mode === "command") command(`setblock ${x} 214 ${z} sand`);
        else at(214).setType("minecraft:sand");
        const initial = sample();
        return () => {
            const first = sample();
            return () => [initial, first, sample()];
        };
    };
}

cases["blocks.support.carpet_later"] = () => {
    const support = block(0, 15);
    const carpet = dim.getBlock({ x: 0, y: 211, z: 15 });
    support.setType("minecraft:stone");
    carpet.setType("minecraft:white_carpet");
    support.setType("minecraft:air");
    const immediate = carpet.typeId;
    return () => [immediate, carpet.typeId];
};

// what a component event and a push show now, then later: both are only visible from the next tick
cases["entity.event_timing"] = () => {
    const pig = dim.spawnEntity("minecraft:pig", pos(4, 11));
    const baby = () => pig.hasComponent("minecraft:is_baby");
    pig.triggerEvent("minecraft:ageable_grow_up");
    return () => {
        const grown = baby();
        pig.triggerEvent("minecraft:entity_born");
        const now = baby();
        const next = [];
        system.run(() => next.push(baby()));
        return () => {
            const later = baby();
            pig.triggerEvent("minecraft:ageable_grow_up");
            const stays = baby();
            pig.remove();
            return [grown, now, next[0] ?? null, later, stays];
        };
    };
};

cases["entity.push_timing"] = () => {
    const pig = dim.spawnEntity("minecraft:pig", pos(4, 11));
    return () => {
        const moves = () => pig.getVelocity().y > 0.05;
        const before = moves();
        pig.applyImpulse({ x: 0, y: 0.4, z: 0 });
        const now = moves();
        const next = [];
        system.run(() => next.push(moves()));
        return () => {
            pig.remove();
            return [before, now, next[0] ?? null];
        };
    };
};

function observeChest(x, z) {
    const placed = block(x, z);
    return [placed.typeId, placed.getComponent("minecraft:inventory")?.container?.size ?? null];
}

for (const [i, mode] of ["replace normal", "masked normal", "replace move"].entries()) {
    for (const [j, x] of [-4, -3].entries()) {
        const z = 48 + i * 4 + j * 2;
        cases["clone.half_" + mode.replace(" ", "_") + "_" + j] = () => {
            command(`fill -4 210 ${z} -3 210 ${z} chest`);
            command(`setblock 3 210 ${z} stone`);
            const count = command(`clone ${x} 210 ${z} ${x} 210 ${z} 3 210 ${z} ${mode}`);
            return [count, observeChest(-4, z), observeChest(-3, z), observeChest(3, z)];
        };
    }
}

for (const [i, mode] of ["normal", "move"].entries()) {
    const z = 48 + i * 2;
    cases["clone.mixed_half_" + mode] = () => {
        command(`setblock -6 211 ${z} gold_block`);
        command(`fill -5 211 ${z} -4 211 ${z} chest`);
        command(`fill 2 211 ${z} 3 211 ${z} stone`);
        const count = command(`clone -6 211 ${z} -5 211 ${z} 2 211 ${z} replace ${mode}`);
        return [count, [-6, -5, -4, 2, 3].map(x => dim.getBlock({ x, y: 211, z }).typeId)];
    };
}

const effects = [
    "speed", "slowness", "haste", "mining_fatigue", "strength", "instant_health", "instant_damage",
    "jump_boost", "nausea", "regeneration", "resistance", "fire_resistance", "water_breathing", "invisibility",
    "blindness", "night_vision", "hunger", "weakness", "poison", "wither", "health_boost", "absorption",
    "saturation", "levitation", "fatal_poison", "conduit_power", "slow_falling", "bad_omen", "village_hero",
    "darkness", "trial_omen", "wind_charged", "weaving", "oozing", "infested", "raid_omen", "freezing"
];
for (const id of effects) {
    cases["effect.cancel_" + id] = () => {
        const type = EffectTypes.get(id);
        if (!type) return ["unknown"];
        const cow = dim.spawnEntity("minecraft:cow", pos(4, 11));
        const values = [type.getName()];
        const cancel = e => {
            if (e.entity.id !== cow.id) return;
            values.push(e.effectType);
            e.cancel = true;
        };
        world.beforeEvents.effectAdd.subscribe(cancel);
        try {
            cow.addEffect(type, 100);
            return [...values, cow.getEffect(type) !== undefined];
        } finally {
            world.beforeEvents.effectAdd.unsubscribe(cancel);
            cow.remove();
        }
    };
}

for (const suite of [blockCases, entityCases, itemCases, redstoneCases, worldCases, aiCases, combatCases, catalogCases]) {
    for (const [name, test] of Object.entries(suite)) {
        if (name in cases) throw new Error("Duplicate parity scenario " + name);
        cases[name] = test;
    }
}

Object.assign(cases, surfaceCases);
const names = Object.keys(cases);
function run(index) {
    if (index === names.length) {
        emit({ end: index });
        return;
    }
    const name = names[index];
    function finish(record) {
        emit({ name, ...record });
        system.runTimeout(() => run(index + 1), 1);
    }
    function check(fn) {
        try {
            const value = fn();
            if (typeof value === "function") system.runTimeout(() => check(value), 30);
            else {
                if (value === undefined) throw new Error("Missing observation");
                finish({ value });
            }
        } catch (error) {
            finish({ error: String(error) });
        }
    }
    check(cases[name]);
}

function ready(attempt) {
    try {
        if ([-8, 8].every(x => [0, 16, 32, 48].every(z => block(x, z)))) {
            block(-8, 0).setType("minecraft:stone");
            command("fill -8 209 0 8 209 60 stone");
            command("fill -8 210 0 8 216 60 air");
            run(0);
            return;
        }
    } catch (error) {
        if (attempt === 0) return emit({ fatal: String(error) });
    }
    if (attempt === 0) return emit({ fatal: "Chunks did not load" });
    system.runTimeout(() => ready(attempt - 1), 5);
}

system.runTimeout(() => {
    for (let i = 0; i < names.length; i += 12)
        emit({ offset: i, begin: names.slice(i, i + 12) });
    try {
        dim = world.getDimension("overworld");
        command("tickingarea add -24 210 -16 24 210 76 parity true");
        system.runTimeout(() => ready(100), 10);
    } catch (error) {
        emit({ fatal: String(error) });
    }
}, 10);
