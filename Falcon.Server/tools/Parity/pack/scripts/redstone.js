import { BlockPermutation, ItemStack, system, world } from "@minecraft/server";

// Circuits, block by block and tick by tick. The game evaluates its circuits every second tick, on a beat of its own:
// the times count from the first thing that moved.
const Y = 210;
const dim = () => world.getDimension("overworld");
const at = (x, z, y = Y) => dim().getBlock({ x, y, z });
const full = name => name.includes(":") ? name : "minecraft:" + name;
const run = command => { try { return dim().runCommand(command).successCount; } catch { return -1; } };

function put(x, z, type, states, y = Y) {
    at(x, z, y).setPermutation(states ? BlockPermutation.resolve(full(type), states) : BlockPermutation.resolve(full(type)));
}

const watched = ["redstone_signal", "open_bit", "powered_bit", "output_lit_bit", "rail_data_bit", "triggered_bit",
    "toggle_bit", "lit", "crafting", "minecraft:cardinal_direction", "facing_direction"];
function see(block) {
    const states = block.permutation.getAllStates();
    const shown = watched.slice(0, 9).filter(key => key in states && states[key] !== false && states[key] !== 0)
        .map(key => states[key] === true ? key : key + states[key]);
    return [block.typeId.replace("minecraft:", ""), ...shown].join(" ");
}

function clear() {
    run("fill -8 209 0 8 209 30 stone");
    run("fill -8 210 0 8 217 30 air");
    for (const entity of dim().getEntities({ location: { x: 0, y: 210, z: 15 }, maxDistance: 40 })) entity.remove();
}

// build, let it settle, change something, then what the watched blocks go through
const circuit = (build, change, cells, ticks = 40, extra) => () => {
    clear();
    build();
    return () => {
        const look = () => {
            const seen = cells().map(([x, z, y]) => see(at(x, z, y)));
            if (extra) seen.push(...extra());
            return seen;
        };
        const initial = look();
        let last = JSON.stringify(initial), tick = 0, first = null;
        const changes = [];
        change();
        const timer = system.runInterval(() => {
            tick++;
            const now = look(), text = JSON.stringify(now);
            if (text === last) return;
            first ??= tick;
            const before = JSON.parse(last);
            changes.push([tick - first, ...now.flatMap((value, i) => value === before[i] ? [] : [i + "=" + value])]);
            last = text;
        }, 1);
        const wait = () => {
            if (tick < ticks) return wait;
            system.clearRun(timer);
            clear();
            return [initial, changes];
        };
        return wait;
    };
};

const line = (from, to, x = 0, y) => Array.from({ length: to - from + 1 }, (_, i) => [x, from + i, y]);
const on = (x, z, y) => () => put(x, z, "redstone_block", undefined, y);
const off = (x, z, y) => () => put(x, z, "air", undefined, y);
const directions = ["south", "west", "north", "east"];
const wires = (from, to, x = 0) => line(from, to, x).forEach(([a, b]) => put(a, b, "redstone_wire"));

export const redstoneCases = {
    "redstone.wire.decay": circuit(() => wires(3, 20), on(0, 2), () => line(3, 20)),
    "redstone.wire.release": circuit(() => { put(0, 2, "redstone_block"); wires(3, 20); }, off(0, 2), () => line(3, 20)),
    "redstone.wire.climbs": circuit(() => {
        wires(3, 4);
        put(0, 5, "stone"); put(0, 5, "redstone_wire", undefined, Y + 1);
        put(0, 6, "stone"); put(0, 6, "stone", undefined, Y + 1); put(0, 6, "redstone_wire", undefined, Y + 2);
    }, on(0, 2), () => [[0, 3], [0, 4], [0, 5, Y + 1], [0, 6, Y + 2]]),
    "redstone.wire.cut_by_block": circuit(() => {
        wires(3, 4);
        put(0, 5, "stone"); put(0, 5, "redstone_wire", undefined, Y + 1);
    }, () => { put(0, 2, "redstone_block"); put(0, 4, "stone", undefined, Y + 1); }, () => [[0, 3], [0, 4], [0, 5, Y + 1]]),
    "redstone.wire.glass_and_slab": circuit(() => {
        wires(3, 4); put(0, 5, "glass"); put(0, 5, "redstone_wire", undefined, Y + 1);
        wires(3, 4, 4); put(4, 5, "smooth_stone_slab", { "minecraft:vertical_half": "top" });
        put(4, 5, "redstone_wire", undefined, Y + 1);
        put(0, 8, "glass"); put(0, 8, "redstone_wire", undefined, Y + 1); wires(9, 10);
    }, () => { on(0, 2)(); on(4, 2)(); put(0, 7, "redstone_block", undefined, Y + 1); },
        () => [[0, 4], [0, 5, Y + 1], [4, 4], [4, 5, Y + 1], [0, 8, Y + 1], [0, 9], [0, 10]]),
    "redstone.power.through_block": circuit(() => {
        wires(3, 4); put(0, 5, "stone"); put(0, 6, "redstone_wire"); put(1, 5, "redstone_lamp");
        put(4, 3, "unpowered_repeater", { "minecraft:cardinal_direction": "north" });
        put(4, 4, "stone"); put(4, 5, "redstone_wire"); put(5, 4, "redstone_lamp");
        put(-4, 3, "unpowered_repeater", { "minecraft:cardinal_direction": "south" });
        put(-4, 4, "stone"); put(-4, 5, "redstone_wire"); put(-5, 4, "redstone_lamp");
    }, () => { on(0, 2)(); on(4, 2)(); on(-4, 2)(); },
        () => [[0, 6], [1, 5], [4, 3], [4, 5], [5, 4], [-4, 3], [-4, 5], [-5, 4]]),
    "redstone.lamp.on_off": circuit(() => put(0, 3, "redstone_lamp"), () => {
        put(0, 2, "redstone_block");
        system.runTimeout(off(0, 2), 10);
    }, () => [[0, 3]]),
    "redstone.torch.inverts": circuit(() => {
        put(0, 3, "redstone_wire"); put(0, 4, "stone");
        put(0, 5, "redstone_torch", { torch_facing_direction: "north" });
        put(0, 4, "redstone_torch", { torch_facing_direction: "top" }, Y + 1);
        put(0, 6, "redstone_wire"); put(1, 4, "redstone_wire", undefined, Y);
    }, () => { put(0, 2, "redstone_block"); system.runTimeout(off(0, 2), 12); },
        () => [[0, 3], [0, 5], [0, 4, Y + 1], [0, 6]]),
    "redstone.torch.burns_out": circuit(() => {
        put(0, 4, "stone"); put(0, 4, "redstone_torch", { torch_facing_direction: "top" }, Y + 1);
        put(0, 5, "stone"); put(0, 5, "stone", undefined, Y + 1); put(0, 3, "redstone_wire");
        put(0, 3, "stone", undefined, Y + 1);
    }, () => { put(0, 3, "redstone_wire"); put(0, 3, "air", undefined, Y + 1); put(0, 3, "redstone_wire"); },
        () => [[0, 3], [0, 4, Y + 1]], 90),
    "redstone.repeater.delays": circuit(() => [0, 1, 2, 3].forEach(delay => {
        put(delay * 2 - 6, 3, "unpowered_repeater", { "minecraft:cardinal_direction": "north", repeater_delay: delay });
        put(delay * 2 - 6, 4, "redstone_wire");
        put(delay * 2 + 1, 3, "unpowered_repeater", { "minecraft:cardinal_direction": "south", repeater_delay: delay });
        put(delay * 2 + 1, 4, "redstone_wire");
    }), () => [0, 1, 2, 3].forEach(delay => { on(delay * 2 - 6, 2)(); on(delay * 2 + 1, 2)(); }),
        () => [0, 1, 2, 3].flatMap(d => [[d * 2 - 6, 3], [d * 2 - 6, 4], [d * 2 + 1, 3], [d * 2 + 1, 4]])),
    "redstone.repeater.short_pulse": circuit(() => [0, 1, 2, 3].forEach(delay => ["north", "south"].forEach((way, w) => {
        put(delay * 2 - 7 + w * 8, 3, "unpowered_repeater", { "minecraft:cardinal_direction": way, repeater_delay: delay });
        put(delay * 2 - 7 + w * 8, 4, "redstone_wire");
    })), () => [0, 1, 2, 3].forEach(d => [0, 8].forEach(w => {
        put(d * 2 - 7 + w, 2, "redstone_block"); system.runTimeout(off(d * 2 - 7 + w, 2), 4);
    })), () => [0, 1, 2, 3].flatMap(d => [[d * 2 - 7, 4], [d * 2 + 1, 4]])),
    "redstone.repeater.every_way": circuit(() => directions.forEach((way, i) => {
        const x = i * 4 - 6;
        put(x, 6, "unpowered_repeater", { "minecraft:cardinal_direction": way });
        for (const [dx, dz] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) put(x + dx, 6 + dz, "redstone_wire");
    }), () => directions.forEach((_, i) => put(i * 4 - 6, 4, "redstone_block")),
        () => directions.flatMap((_, i) => [[1, 0], [-1, 0], [0, 1], [0, -1], [0, 0]].map(([a, b]) => [i * 4 - 6 + a, 6 + b]))),
    "redstone.repeater.lock": circuit(() => ["north", "south"].forEach((way, w) => {
        const x = w * 8 - 4;
        put(x, 3, "unpowered_repeater", { "minecraft:cardinal_direction": way }); put(x, 4, "redstone_wire");
        for (const side of ["east", "west"])
            put(x + (side === "east" ? 1 : -1), 3, "unpowered_repeater", { "minecraft:cardinal_direction": side });
        put(x + 2, 3, "redstone_block"); put(x - 2, 3, "redstone_block");
    }), () => { on(-4, 2)(); on(4, 2)(); system.runTimeout(() => { off(-6, 3)(); off(-2, 3)(); off(2, 3)(); off(6, 3)(); }, 14); },
        () => [[-4, 3], [-4, 4], [-5, 3], [-3, 3], [4, 3], [4, 4], [3, 3], [5, 3]]),
    "redstone.clock.repeaters": circuit(() => ["north", "south"].forEach((way, w) => {
        const x = w * 8 - 5, back = way === "north" ? "south" : "north";
        put(x, 4, "unpowered_repeater", { "minecraft:cardinal_direction": way, repeater_delay: 1 });
        put(x + 1, 4, "unpowered_repeater", { "minecraft:cardinal_direction": back, repeater_delay: 1 });
        for (const z of [3, 5]) { put(x, z, "redstone_wire"); put(x + 1, z, "redstone_wire"); }
    }), () => [-5, 3].forEach(x => { put(x - 1, 3, "redstone_block"); system.runTimeout(off(x - 1, 3), 4); }),
        () => [[-5, 3], [-5, 5], [3, 3], [3, 5]], 60),
    "redstone.comparator.modes": circuit(() => ["north", "south"].forEach((way, w) => [false, true].forEach((subtract, s) => {
        const x = w * 8 - 6 + s * 4;
        put(x, 6, "unpowered_comparator", { "minecraft:cardinal_direction": way, output_subtract_bit: subtract });
        wires(3, 5, x); put(x, 7, "redstone_wire"); put(x + 1, 6, "redstone_wire");
    })), () => [-6, -2, 2, 6].forEach(x => {
        put(x, 2, "redstone_block");
        system.runTimeout(() => put(x + 1, 5, "redstone_block"), 12);
    }), () => [-6, -2, 2, 6].flatMap(x => [[x, 5], [x, 6], [x, 7], [x + 1, 6]])),
    // two observers set off a tick apart, one on each half of the circuits' beat
    "redstone.observer.pulse": () => {
        clear();
        for (const x of [-4, 4]) {
            put(x, 6, "observer", { "minecraft:facing_direction": "north" });
            put(x, 7, "redstone_wire"); put(x + 1, 6, "redstone_wire"); put(x, 5, "stone");
        }
        return () => {
            const seen = [-4, 4].map(() => []);
            const last = [-4, 4].map(() => "");
            let tick = 0;
            put(-4, 5, "dirt");
            const timer = system.runInterval(() => {
                if (++tick === 1) put(4, 5, "dirt");
                [-4, 4].forEach((x, i) => {
                    const now = [see(at(x, 6)), see(at(x, 7)), see(at(x + 1, 6))].join(", ");
                    if (now !== last[i]) seen[i].push([tick, now]);
                    last[i] = now;
                });
            }, 1);
            const wait = () => {
                if (tick < 24) return wait;
                system.clearRun(timer);
                clear();
                // from the observer's own pulse on
                return seen.map(rows => {
                    const first = rows.findIndex(([, now]) => now.includes("observer powered_bit"));
                    return first < 0 ? rows.map(([, now]) => now) : rows.slice(first).map(([at, now]) => [at - rows[first][0], now]);
                }).sort((a, b) => JSON.stringify(a) < JSON.stringify(b) ? -1 : 1);
            };
            return wait;
        };
    },
    "redstone.doors": circuit(() => {
        put(-6, 3, "iron_trapdoor"); put(-4, 3, "wooden_door"); put(-4, 3, "wooden_door", { upper_block_bit: true }, Y + 1);
        put(-2, 3, "fence_gate"); put(0, 3, "iron_door"); put(0, 3, "iron_door", { upper_block_bit: true }, Y + 1);
        put(2, 3, "trapdoor"); put(4, 3, "copper_bulb"); put(6, 3, "tnt");
    }, () => [-6, -4, -2, 0, 2, 4].forEach(x => { put(x, 2, "redstone_block"); system.runTimeout(off(x, 2), 10); }),
        () => [[-6, 3], [-4, 3], [-4, 3, Y + 1], [-2, 3], [0, 3], [0, 3, Y + 1], [2, 3], [4, 3]]),
    "redstone.tnt": circuit(() => put(0, 3, "tnt"), on(0, 2), () => [[0, 3]], 12,
        () => [String(dim().getEntities({ type: "minecraft:tnt", location: { x: 0, y: 210, z: 3 }, maxDistance: 5 }).length)]),
    "redstone.rail.range": circuit(() => line(3, 20).forEach(([x, z]) => put(x, z, "golden_rail")), on(0, 2),
        () => line(3, 20)),
    "redstone.piston.push": circuit(() => [0, 1, 2, 3, 4, 5].forEach(face => {
        const x = face * 2 - 6;
        put(x, 8, "piston", { facing_direction: face }, Y + 2);
    }), () => [0, 1, 2, 3, 4, 5].forEach(f => { put(f * 2 - 5, 8, "redstone_block", undefined, Y + 2); }),
        () => [0, 1, 2, 3, 4, 5].flatMap(f => [[f * 2 - 6, 8, Y + 2], [f * 2 - 6, 7, Y + 2], [f * 2 - 6, 9, Y + 2],
            [f * 2 - 6, 8, Y + 1], [f * 2 - 6, 8, Y + 3]])),
    "redstone.piston.limit": circuit(() => [12, 13].forEach((count, i) => {
        const x = i * 6 - 3;
        put(x, 3, "piston", { facing_direction: 2 }); put(x, 28, "stone");
        put(x + 2, 24, "piston", { facing_direction: 3 });
        for (let n = 1; n <= count; n++) { put(x, 3 + n, "stone"); put(x + 2, 24 - n, "stone"); }
    }), () => [-3, 3].forEach(x => { put(x, 2, "redstone_block"); put(x + 2, 25, "redstone_block"); }),
        () => [-3, 3].flatMap(x => [[x, 4], [x, 16], [x, 17], [x + 2, 23], [x + 2, 11], [x + 2, 10]])),
    "redstone.piston.sticky": circuit(() => [2, 3].forEach((face, i) => {
        const x = i * 6 - 3, way = i === 0 ? 1 : -1;
        put(x, 10, "sticky_piston", { facing_direction: face });
        put(x, 10 + way, "slime"); put(x + 1, 10 + way, "stone"); put(x, 10 + 2 * way, "gold_block");
    }), () => [-3, 3].forEach(x => {
        put(x, 10, "redstone_block", undefined, Y + 1); system.runTimeout(off(x, 10, Y + 1), 16);
    }), () => [[-3, 10], [-3, 11], [-2, 11], [-3, 12], [-2, 12], [-3, 13], [3, 10], [3, 9], [4, 9], [3, 8], [4, 8], [3, 7]]),
    "redstone.piston.quasi": circuit(() => {
        put(0, 5, "piston", { facing_direction: 4 }); put(4, 5, "dispenser", { facing_direction: 1 });
        put(1, 5, "stone", undefined, Y + 1);
    }, () => { put(0, 5, "redstone_block", undefined, Y + 2); put(4, 5, "redstone_block", undefined, Y + 2); },
        () => [[0, 5], [1, 5], [-1, 5], [4, 5]]),
    "redstone.hopper": circuit(() => {
        put(0, 5, "chest", undefined, Y + 2); put(0, 5, "hopper", { facing_direction: 0 }, Y + 1); put(0, 5, "chest");
        put(4, 5, "chest", undefined, Y + 2); put(4, 5, "hopper", { facing_direction: 0 }, Y + 1); put(4, 5, "chest");
        put(5, 5, "redstone_block", undefined, Y + 1);
        for (const x of [0, 4]) run(`replaceitem block ${x} ${Y + 2} 5 slot.container 0 stone 5`);
    }, () => system.runTimeout(off(5, 5, Y + 1), 60), () => [[0, 5, Y + 1], [4, 5, Y + 1]], 130,
        () => [0, 4].map(x => { try { return String(at(x, 5).getComponent("minecraft:inventory").container.getItem(0)?.amount ?? 0); }
            catch { return "?"; } })),
    "redstone.comparator.container": circuit(() => [1, 32, 64, 320, 1728].forEach((count, i) => {
        const x = i * 3 - 6;
        put(x, 5, "chest");
        put(x, 6, "unpowered_comparator", { "minecraft:cardinal_direction": "north" }); put(x, 7, "redstone_wire");
        put(x, 4, "unpowered_comparator", { "minecraft:cardinal_direction": "south" }); put(x, 3, "redstone_wire");
        put(x + 1, 5, "unpowered_comparator", { "minecraft:cardinal_direction": "east" });
        put(x - 1, 5, "unpowered_comparator", { "minecraft:cardinal_direction": "west" });
    }), () => [1, 32, 64, 320, 1728].forEach((count, i) => {
        for (let slot = 0, left = count; left > 0; slot++, left -= 64)
            run(`replaceitem block ${i * 3 - 6} ${Y} 5 slot.container ${slot} stone ${Math.min(64, left)}`);
    }), () => [0, 1, 2, 3, 4].flatMap(i => [[i * 3 - 6, 6], [i * 3 - 6, 7], [i * 3 - 6, 4], [i * 3 - 6, 3]])),
    "redstone.dropper": circuit(() => {
        put(0, 5, "dropper", { facing_direction: 3 }); put(0, 6, "chest"); put(4, 5, "dispenser", { facing_direction: 3 });
        run(`replaceitem block 0 ${Y} 5 slot.container 0 stone 3`);
    }, () => [0, 4].forEach(x => { put(x, 4, "redstone_block"); system.runTimeout(off(x, 4), 8); system.runTimeout(on(x, 4), 16); }),
        () => [[0, 5], [4, 5]], 40,
        () => { try { return [String(at(0, 6).getComponent("minecraft:inventory").container.getItem(0)?.amount ?? 0)]; } catch { return ["?"]; } }),
    "redstone.comparator.hives_and_statues": circuit(() => {
        put(0, 3, "unpowered_comparator", { "minecraft:cardinal_direction": "north" }); wires(4, 9);
        put(4, 3, "unpowered_comparator", { "minecraft:cardinal_direction": "north" }); wires(4, 9, 4);
    }, () => { put(0, 2, "beehive", { honey_level: 4 }); put(4, 2, "copper_golem_statue"); },
        () => [...line(3, 8), ...line(3, 6, 4)]),
    "redstone.plate.items": circuit(() => {
        ["stone", "wooden", "light_weighted", "heavy_weighted"].forEach((kind, i) => put(i * 3 - 5, 5, kind + "_pressure_plate"));
    }, () => {
        for (let i = 0; i < 4; i++)
            for (const type of ["minecraft:stone", "minecraft:dirt"])
                dim().spawnItem(new ItemStack(type, 1), { x: i * 3 - 4.5, y: Y + 0.3, z: 5.5 }).clearVelocity();
    }, () => [[-5, 5], [-2, 5], [1, 5], [4, 5]]),
    "redstone.plate.edge": circuit(() => {
        put(0, 5, "stone_pressure_plate"); put(4, 5, "stone_pressure_plate");
    }, () => { run("summon armor_stand 1.1 210 5.5"); run("summon armor_stand 5.4 210 5.5"); }, () => [[0, 5], [4, 5]]),
    "redstone.wire.past_hopper_and_piston": circuit(() => {
        ["hopper", "piston", "structure_block", "dropper"].forEach((type, i) => {
            const x = i * 3 - 5;
            put(x, 3, "redstone_wire"); put(x, 3, type, type === "piston" ? { facing_direction: 1 } : undefined, Y + 1);
            put(x, 4, "stone"); put(x, 4, "redstone_wire", undefined, Y + 1);
        });
    }, () => [-5, -2, 1, 4].forEach(x => put(x, 2, "redstone_block")),
        () => [-5, -2, 1, 4].flatMap(x => [[x, 3], [x, 4, Y + 1]])),
    "redstone.wire.on_hopper": circuit(() => {
        put(0, 3, "hopper"); put(0, 3, "redstone_wire", undefined, Y + 1); put(0, 4, "redstone_wire");
        put(4, 3, "stone"); put(4, 3, "redstone_wire", undefined, Y + 1); put(4, 4, "redstone_wire");
    }, () => [0, 4].forEach(x => put(x, 2, "redstone_block", undefined, Y + 1)),
        () => [0, 4].flatMap(x => [[x, 3, Y + 1], [x, 4]])),
    "redstone.target.conducts": circuit(() => {
        put(0, 3, "redstone_wire"); put(0, 4, "target"); put(0, 5, "redstone_lamp"); put(1, 4, "redstone_wire");
    }, on(0, 2), () => [[0, 3], [0, 5], [1, 4]]),
    "redstone.crafter.own_torch": circuit(() => put(0, 3, "crafter"), () => {
        put(0, 4, "redstone_torch", { torch_facing_direction: "north" });
        system.runTimeout(on(0, 2), 12);
    }, () => [[0, 3], [0, 4]]),
    "redstone.rail.junction": circuit(() => {
        put(0, 4, "rail", { rail_direction: 0 }); put(0, 6, "rail", { rail_direction: 0 });
        put(1, 5, "rail", { rail_direction: 1 }); put(0, 5, "rail", { rail_direction: 6 });
    }, () => { put(-1, 5, "redstone_block"); system.runTimeout(off(-1, 5), 12); }, () => [],
        40, () => [[0, 4], [0, 6], [1, 5], [0, 5]].map(([x, z]) => at(x, z).permutation.getState("rail_direction") ?? -1)),
    "redstone.torch.tries_again": circuit(() => {
        put(0, 4, "stone"); put(0, 5, "stone", undefined, Y + 1);
        put(0, 5, "redstone_torch", { torch_facing_direction: "north" }); put(0, 4, "redstone_wire", undefined, Y + 1);
    }, () => system.runTimeout(on(0, 6), 100), () => [[0, 5], [0, 4, Y + 1]], 160),
    "redstone.daylight.foot_of_block": circuit(() => {
        run("time set noon"); run("weather clear");
        put(0, 3, "stone"); put(0, 3, "redstone_wire", undefined, Y + 1); put(0, 4, "redstone_wire");
        put(4, 3, "stone"); put(4, 4, "redstone_wire"); put(4, 2, "redstone_lamp");
    }, () => put(4, 3, "daylight_detector", undefined, Y + 1), () => [[4, 3, Y + 1], [4, 4], [4, 2]], 60)
};
