import { system, world } from "@minecraft/server";

// What mobs do by themselves. It is drawn at random, so each scenario gives a few numbers over many mobs or a long
// time, and the comparison allows each its own margin.
const FLOOR = 209;
const EAST = 8, WEST = -8, NORTH = 0, SOUTH = 60;
const dim = () => world.getDimension("overworld");
const round = value => value === null ? null : Math.round(value * 1000) / 1000;
const spread = (a, b) => Math.hypot(a.x - b.x, a.z - b.z);

let built = false;
function arena() {
    for (const entity of dim().getEntities({ location: { x: 0, y: 210, z: 30 }, maxDistance: 60 }))
        entity.remove();
    if (built) return;
    built = true;
    const put = (x, y, z, type) => {
        const block = dim().getBlock({ x, y, z });
        if (block.typeId !== type) block.setType(type);
    };
    for (let x = WEST; x <= EAST; x++) {
        for (let z = NORTH; z <= SOUTH; z++) {
            const wall = x === WEST || x === EAST || z === NORTH || z === SOUTH;
            put(x, FLOOR, z, "minecraft:stone");
            for (let y = 210; y <= 213; y++) put(x, y, z, wall ? "minecraft:glass" : "minecraft:air");
        }
    }
}

const spawn = (type, x, z) => dim().spawnEntity("minecraft:" + type, { x, y: 210, z });

// calls watch every `every` ticks until it is over, then reads the outcome
function over(ticks, every, watch, read) {
    let tick = 0;
    const timer = system.runInterval(() => {
        tick += every;
        if (tick <= ticks) watch(tick);
    }, every);
    const wait = () => {
        if (tick < ticks) return wait;
        system.clearRun(timer);
        return read();
    };
    return wait;
}

const approx = values => ({
    approx: Object.fromEntries(Object.entries(values).map(([name, [value]]) => [name, round(value)])),
    tolerance: Object.fromEntries(Object.entries(values).map(([name, [, margin]]) => [name, margin]))
});

// the share of the time ten mobs walk, and how fast they do
const wander = type => () => {
    arena();
    const mobs = Array.from({ length: 10 }, (_, i) => spawn(type, i % 2 ? 4.5 : -3.5, 6.5 + Math.floor(i / 2) * 11));
    let last = null, walked = 0, seen = 0;
    const steps = [];
    return over(900, 10, () => {
        const now = mobs.map(mob => mob.isValid ? mob.location : null);
        if (last) now.forEach((at, i) => {
            if (!at || !last[i]) return;
            const step = spread(at, last[i]);
            seen++;
            if (step > 0.1) {
                walked++;
                steps.push(step);
            }
        });
        last = now;
    }, () => {
        steps.sort((a, b) => a - b);
        const left = mobs.filter(mob => mob.isValid).length;
        for (const mob of mobs) if (mob.isValid) mob.remove();
        return approx({
            walking: [walked / seen, 0.15],
            speed: [steps.length ? steps[Math.floor(steps.length * 0.8)] : null, 0.35],
            left: [left, 1]
        });
    });
};

// how many of the hunted a mob gets to, and how soon: three pairs at once, several times over. A chase is long or short
// by chance, so the margins are those the real server needs to match itself
const hunt = (hunter, prey, gap, { rounds = 1, caught = 1, firstHit = 25 } = {}) => () => {
    const all = [];
    const round = () => {
        arena();
        const rows = [10.5, 30.5, 50.5].map(z => [spawn(hunter, 0.5, z - gap / 2), spawn(prey, 0.5, z + gap / 2)]);
        const health = mob => mob.isValid ? mob.getComponent("minecraft:health")?.currentValue ?? 0 : 0;
        const full = rows.map(([, target]) => health(target));
        const hits = rows.map(() => null);
        return over(300, 2, tick => rows.forEach(([, target], i) => {
            if (hits[i] === null && health(target) < full[i]) hits[i] = tick;
        }), () => {
            for (const mob of rows.flat()) if (mob.isValid) mob.remove();
            all.push(...hits.filter(tick => tick !== null));
        });
    };
    let done = 0, wait = round();
    const step = () => {
        const next = wait();
        if (typeof next === "function") return step;
        if (++done < rounds) {
            wait = round();
            return step;
        }
        all.sort((a, b) => a - b);
        return approx({
            caught: [all.length, caught],
            firstHit: [all.length ? all[Math.floor(all.length / 2)] : null, firstHit]
        });
    };
    return step;
};

// how far a mob runs from a blow or from what it fears
const flee = (type, start) => () => {
    arena();
    const mobs = [10.5, 30.5, 50.5].map(z => spawn(type, 0.5, z));
    const from = mobs.map(mob => mob.location);
    const others = start(mobs);
    let last = from, path = 0;
    return over(80, 5, () => {
        const now = mobs.map((mob, i) => mob.isValid ? mob.location : last[i]);
        now.forEach((at, i) => { path += spread(at, last[i]); });
        last = now;
    }, () => {
        for (const mob of [...mobs, ...others]) if (mob.isValid) mob.remove();
        return approx({ path: [path / mobs.length, 5] });
    });
};
const struck = mobs => {
    for (const mob of mobs) mob.applyDamage(1);
    return [];
};
const beside = (type, gap = 3) => mobs => mobs.map(mob => spawn(type, mob.location.x, mob.location.z + gap));

// an armadillo that no threat holds rests 2.5 seconds, then uncurls
const uncurl = () => {
    arena();
    const mob = spawn("armadillo", 0.5, 30.5);
    const state = () => mob.getProperty("minecraft:armadillo_state");
    return () => {
        mob.triggerEvent("minecraft:threat_detected");
        const states = [state()];
        return () => {
            states.push(state());
            return () => {
                states.push(state());
                return () => {
                    states.push(state());
                    mob.remove();
                    return states;
                };
            };
        };
    };
};

// which way what hits its side pushes a cow, the shooter standing east of it
const pushed = (type, owned) => () => {
    arena();
    const cow = spawn("cow", -2.5, 30.5);
    const shooter = spawn("cow", 6.5, 30.5);
    const shot = dim().spawnEntity("minecraft:" + type, { x: -2.3, y: 211, z: 27.8 });
    const projectile = shot.getComponent("minecraft:projectile");
    if (owned) projectile.owner = shooter;
    projectile.shoot({ x: 0, y: 0.05, z: 1 }, { uncertainty: 0 });
    let push = null;
    const watch = system.runInterval(() => {
        const { y, x, z } = cow.getVelocity();
        if (push === null && (y > 0.05 || Math.hypot(x, z) > 0.15)) push = [Math.sign(Math.round(x * 20)), Math.sign(Math.round(z * 20))];
    }, 1);
    return () => {
        system.clearRun(watch);
        for (const entity of [cow, shooter, shot]) if (entity.isValid) entity.remove();
        return push ?? "not hit";
    };
};

export const aiCases = {
    "ai.armadillo.uncurl": uncurl,
    "ai.pushed.arrow": pushed("arrow", true),
    "ai.pushed.arrow_unowned": pushed("arrow", false),
    "ai.pushed.snowball": pushed("snowball", true),
    "ai.pushed.egg": pushed("egg", true),
    "ai.wander.cow": wander("cow"),
    "ai.wander.sheep": wander("sheep"),
    "ai.wander.chicken": wander("chicken"),
    "ai.wander.husk": wander("husk"),
    "ai.wander.creeper": wander("creeper"),
    "ai.hunt.husk_villager": hunt("husk", "villager_v2", 8, { rounds: 3, caught: 4, firstHit: 80 }),
    "ai.hunt.golem_husk": hunt("iron_golem", "husk", 8),
    "ai.hunt.wolf_sheep": hunt("wolf", "sheep", 6, { rounds: 3, caught: 3, firstHit: 110 }),
    "ai.hunt.snow_golem_husk": hunt("snow_golem", "husk", 7),
    "ai.hunt.pillager_golem": hunt("pillager", "iron_golem", 7, { rounds: 3, caught: 4 }),
    "ai.hunt.vindicator_villager": hunt("vindicator", "villager_v2", 8),
    "ai.flee.cow_struck": flee("cow", struck),
    "ai.flee.villager_husk": flee("villager_v2", beside("husk")),
    "ai.flee.creeper_cat": flee("creeper", beside("cat")),
    "ai.flee.creeper_cat_far": flee("creeper", beside("cat", 5)),
    "ai.flee.villager_husk_far": flee("villager_v2", beside("husk", 6)),
    "ai.flee.rabbit_wolf": flee("rabbit", beside("wolf"))
};
