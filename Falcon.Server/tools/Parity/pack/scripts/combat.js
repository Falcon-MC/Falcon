import { system, world } from "@minecraft/server";

// What a hit does beyond its damage, on the parity floor at y 210.
const dim = () => world.getDimension("overworld");
const run = command => { try { dim().runCommand(command); } catch { } };
const spawn = (type, x, z) => {
    for (;;) {
        const mob = dim().spawnEntity("minecraft:" + type, { x, y: 210, z });
        if (!mob.hasComponent("minecraft:is_baby")) return mob;
        mob.remove();
    }
};
const health = entity => { try { return entity.getComponent("minecraft:health").currentValue; } catch { return 0; } };
const burning = entity => { try { return entity.getComponent("minecraft:onfire")?.onFireTicksRemaining ?? 0; } catch { return 0; } };

function arena() {
    run("fill -8 209 0 8 209 16 stone");
    run("fill -8 210 0 8 216 16 glass hollow");
    run("fill -7 210 1 7 215 15 air");
    for (const entity of dim().getEntities({ location: { x: 0, y: 210, z: 8 }, maxDistance: 40 })) entity.remove();
}

function over(ticks, watch, read) {
    let tick = 0;
    const timer = system.runInterval(() => { if (++tick <= ticks) watch(tick); }, 1);
    const wait = () => {
        if (tick < ticks) return wait;
        system.clearRun(timer);
        const result = read();
        run("fill -8 210 0 8 216 16 air");
        run("difficulty normal");
        return result;
    };
    return wait;
}

// the longest a victim burns after the hit of a burning attacker, in whole seconds
const fireFrom = (attacker, victim, difficulty, weapon) => () => {
    arena();
    run("difficulty " + difficulty);
    run("time set midnight");
    const hitter = spawn(attacker, 0.5, 6.5), target = spawn(victim, 0.5, 8.5);
    hitter.runCommand(`replaceitem entity @s slot.weapon.mainhand 0 ${weapon ?? "air"}`);
    target.addEffect("slowness", 1200, { amplifier: 6, showParticles: false });
    hitter.setOnFire(60, false);
    hitter.addEffect("fire_resistance", 1200, { showParticles: false });
    hitter.applyDamage(1, { cause: "entityAttack", damagingEntity: target });
    // the victim may kill it before its first hit, or not: it lives long enough to hit every time
    hitter.addEffect("resistance", 1200, { amplifier: 4, showParticles: false });
    let longest = 0, hurt = false;
    const start = health(target);
    return () => over(300, () => {
        hurt ||= health(target) < start;
        longest = Math.max(longest, burning(target));
    }, () => [hurt, Math.ceil(longest / 20)]);
};

export const combatCases = {
    // the bee takes no damage: a golem that kills it after one sting would hide a second one
    "combat.bee.stings_once": () => {
        arena();
        const bee = spawn("bee", 0.5, 5.5), golem = spawn("iron_golem", 0.5, 8.5);
        bee.applyDamage(1, { cause: "entityAttack", damagingEntity: golem });
        bee.addEffect("resistance", 400, { amplifier: 4, showParticles: false });
        let last = health(golem), stings = 0;
        return () => over(200, () => {
            const now = health(golem);
            if (now < last) stings++;
            last = now;
        }, () => [stings, bee.isValid ? bee.getComponent("minecraft:mark_variant")?.value ?? 0 : "gone"]);
    },
    // which way a blast on the same floor throws: up or down, and away
    "combat.blast.direction": () => {
        arena();
        const stand = spawn("armor_stand", 0.5, 11.5), husk = spawn("husk", 3.5, 8.5);
        husk.addEffect("resistance", 200, { amplifier: 4, showParticles: false });
        husk.addEffect("slowness", 200, { amplifier: 6, showParticles: false });
        run("summon creeper 0.5 210 8.5 0 0 minecraft:start_exploding_forced");
        let thrown = {};
        const see = (name, entity) => {
            if (name in thrown || !entity.isValid) return;
            const { x, y, z } = entity.getVelocity();
            if (Math.hypot(x, z) > 0.1) thrown[name] = [Math.sign(Math.round(y * 100)), Math.sign(Math.round(x * 100)), Math.sign(Math.round(z * 100))];
        };
        return () => over(80, () => { see("stand", stand); see("husk", husk); }, () => [thrown.stand ?? null, thrown.husk ?? null]);
    },
    "combat.fire.husk_easy": fireFrom("husk", "villager_v2", "easy"),
    "combat.fire.husk_normal": fireFrom("husk", "villager_v2", "normal"),
    "combat.fire.husk_hard": fireFrom("husk", "iron_golem", "hard"),
    "combat.fire.husk_with_sword": fireFrom("husk", "iron_golem", "hard", "iron_sword"),
    "combat.fire.golem": fireFrom("iron_golem", "husk", "hard"),
    "combat.fire.spider": fireFrom("spider", "iron_golem", "hard")
};
