import { EffectTypes, EntityDamageCause, ItemStack, world } from "@minecraft/server";

const pos = (x = 0.5, z = 43.5) => ({ x, y: 210, z });
const round = value => Math.round(value * 100000) / 100000;
const vec = ({ x, y, z }) => [round(x), round(y), round(z)];
const rotation = entity => {
    const { x, y } = entity.getRotation();
    return [round(x), round(y)];
};
const health = entity => entity.getComponent("minecraft:health");
const fireTicks = entity => entity.getComponent("minecraft:onfire")?.onFireTicksRemaining ?? null;
const effectState = effect => effect ? [effect.typeId, effect.amplifier, effect.duration] : null;
const readEffect = (entity, type) => effectState(entity.getEffect(type));
const scope = { location: pos(0), maxDistance: 2.25 };
const objectiveId = "parity_ent_a";
const secondObjectiveId = "parity_ent_b";

function attempt(operation) {
    try {
        return ["ok", operation() ?? null];
    } catch (error) {
        return ["error", error.name ?? "Error"];
    }
}

function scenario(observe) {
    return () => {
        const cleanup = [];
        const failures = [];
        let value;
        try {
            const dim = world.getDimension("overworld");
            function track(entity) {
                cleanup.push(() => {
                    if (entity.isValid) entity.remove();
                });
                return entity;
            }
            function objective(id = objectiveId) {
                const board = world.scoreboard;
                const obj = board.addObjective(id, "Entity parity");
                cleanup.push(() => {
                    if (board.getObjective(id)) board.removeObjective(id);
                });
                return obj;
            }
            value = observe({
                dim,
                spawn: (type = "pig", x, z) => track(dim.spawnEntity("minecraft:" + type, pos(x, z))),
                drop: stack => track(dim.spawnItem(stack, pos())),
                objective,
                cleanup
            });
        } finally {
            // each resource gets its own cleanup attempt even if another cleanup fails
            for (const dispose of cleanup.reverse()) {
                try {
                    dispose();
                } catch (error) {
                    failures.push(String(error));
                }
            }
        }
        if (failures.length) throw new Error("Cleanup: " + failures.join(", "));
        return value;
    };
}

const pigCase = observe => scenario(({ spawn }) => observe(spawn()));

function queryLabels(entities, fixtures, ordered = false) {
    const labels = new Map(fixtures.map((entity, index) => [entity.id, index]));
    const hits = entities.filter(entity => labels.has(entity.id)).map(entity => labels.get(entity.id));
    return ordered ? hits : hits.sort((a, b) => a - b);
}

function queryCase(options, ordered = false) {
    return scenario(({ dim, spawn }) => {
        const fixtures = [spawn("pig", -1.5), spawn("cow", -0.5), spawn("pig", 0.75), spawn("sheep", 2)];
        for (const [index, entity] of fixtures.entries()) {
            entity.nameTag = index < 2 ? "Near" : "Far";
            if (index !== 1) entity.addTag("marked");
            if (index >= 2) entity.addTag("far");
            entity.setRotation({ x: 0, y: [-90, -15, 30, 75][index] });
        }
        return queryLabels(dim.getEntities({ ...scope, ...options }), fixtures, ordered);
    });
}

function damageCase(amount, cause, effect, type = "pig") {
    return scenario(({ spawn }) => {
        const entity = spawn(type);
        if (effect) entity.addEffect(effect, 120);
        const hp = health(entity);
        const before = hp.currentValue;
        const accepted = cause === undefined ? entity.applyDamage(amount) : entity.applyDamage(amount, { cause });
        return [before, accepted, hp.currentValue];
    });
}

function repeatedDamage(second) {
    return pigCase(pig => {
        const hp = health(pig);
        const first = pig.applyDamage(2);
        const afterFirst = hp.currentValue;
        const again = pig.applyDamage(second);
        return [first, afterFirst, again, hp.currentValue];
    });
}

function effectCase(type, duration, options) {
    return pigCase(pig => {
        const added = pig.addEffect(type, duration, options);
        return [effectState(added), readEffect(pig, type)];
    });
}

function replaceEffect(duration, amplifier, nextDuration, nextAmplifier) {
    return pigCase(pig => {
        pig.addEffect("speed", duration, { amplifier });
        const before = readEffect(pig, "speed");
        const added = pig.addEffect("speed", nextDuration, { amplifier: nextAmplifier });
        return [before, effectState(added), readEffect(pig, "speed")];
    });
}

function tagLength(length) {
    return pigCase(pig => {
        const tag = "a".repeat(length);
        return [attempt(() => pig.addTag(tag)), pig.getTags().map(value => value.length)];
    });
}

function scoreCase(observe) {
    return scenario(({ spawn, objective }) => observe(objective(), spawn()));
}

function scoreQuery(...scoreOptions) {
    return scenario(({ dim, spawn, objective }) => {
        const fixtures = [-1.5, -0.5, 0.75, 2].map(x => spawn("pig", x));
        const first = objective();
        const second = objective(secondObjectiveId);
        [-3, 0, 7].forEach((value, index) => first.setScore(fixtures[index], value));
        [4, 4, 1, 4].forEach((value, index) => second.setScore(fixtures[index], value));
        return queryLabels(dim.getEntities({ ...scope, scoreOptions }), fixtures);
    });
}

export const entityCases = {
    "entities.spawn.type_location_dimension": scenario(({ spawn }) => {
        const cow = spawn("cow", -4.25, 45.25);
        return [cow.typeId, vec(cow.location), cow.dimension.id, cow.isValid];
    }),
    "entities.spawn.world_lookup": scenario(({ spawn }) => {
        const pig = spawn();
        const found = world.getEntity(pig.id);
        return [found?.id === pig.id, found?.typeId ?? null];
    }),
    "entities.spawn.distinct_ids": scenario(({ spawn }) => {
        const a = spawn("pig", -2.5);
        const b = spawn("pig", 2.5);
        return [a.id !== b.id, world.getEntity(a.id)?.id === a.id, world.getEntity(b.id)?.id === b.id];
    }),
    "entities.spawn.item_metadata": scenario(({ drop }) => {
        const stack = new ItemStack("minecraft:apple", 3);
        stack.nameTag = "Parity apple";
        stack.setLore(["From script"]);
        const item = drop(stack);
        stack.amount = 1;
        const carried = item.getComponent("minecraft:item")?.itemStack;
        return [item.typeId, carried?.typeId ?? null, carried?.amount ?? null, carried?.nameTag ?? null,
            carried?.getLore() ?? null];
    }),
    "entities.spawn.projectile_owner": scenario(({ spawn }) => {
        const pig = spawn("pig", -3.5);
        const arrow = spawn("arrow", 3.5);
        const projectile = arrow.getComponent("minecraft:projectile");
        const initial = projectile.owner?.typeId ?? null;
        projectile.owner = pig;
        const matched = projectile.owner?.id === pig.id;
        projectile.owner = undefined;
        return [initial, matched, projectile.owner?.typeId ?? null];
    }),
    "entities.remove.validity_and_lookup": scenario(({ dim, spawn }) => {
        const pig = spawn();
        const id = pig.id;
        const before = dim.getEntities(scope).some(entity => entity.id === id);
        pig.remove();
        return [before, pig.isValid, attempt(() => world.getEntity(id)?.id === id),
            dim.getEntities(scope).some(entity => entity.id === id)];
    }),
    "entities.remove.invalid_component_handle": pigCase(pig => {
        const hp = health(pig);
        const before = hp.isValid;
        pig.remove();
        return [before, hp.isValid, attempt(() => hp.currentValue)];
    }),
    "entities.name.set_and_clear": pigCase(pig => {
        const before = pig.nameTag;
        pig.nameTag = "Équipe verte";
        const named = pig.nameTag;
        pig.nameTag = "";
        return [before, named, pig.nameTag];
    }),
    "entities.component.health_values": pigCase(pig => {
        const hp = health(pig);
        return [hp.typeId, hp.isValid, hp.currentValue, hp.defaultValue, hp.effectiveMin, hp.effectiveMax];
    }),
    "entities.component.health_alias": pigCase(pig => [
        pig.hasComponent("health"), pig.getComponent("health")?.typeId ?? null,
        pig.hasComponent("minecraft:health"), health(pig)?.typeId ?? null
    ]),
    "entities.component.health_listing": scenario(({ spawn, drop }) => {
        const pig = spawn("pig", -2.5);
        const item = drop(new ItemStack("minecraft:apple"));
        return [pig, item].map(entity => [
            entity.hasComponent("minecraft:health"),
            entity.getComponents().some(component => component.typeId === "minecraft:health"),
            entity.hasComponent("minecraft:item"),
            entity.getComponents().some(component => component.typeId === "minecraft:item")
        ]);
    }),
    "entities.component.type_family": pigCase(pig => {
        const family = pig.getComponent("minecraft:type_family");
        return [family.getTypeFamilies().sort(), family.hasTypeFamily("pig"), family.hasTypeFamily("undead")];
    }),
    "entities.component.baby_event": pigCase(pig => {
        pig.triggerEvent("minecraft:ageable_grow_up");
        const before = pig.hasComponent("minecraft:is_baby");
        pig.triggerEvent("minecraft:entity_born");
        return [before, pig.hasComponent("minecraft:is_baby"), health(pig)?.currentValue ?? null];
    }),
    "entities.teleport.location": pigCase(pig => {
        pig.teleport(pos(-6.25, 45.5));
        return vec(pig.location);
    }),
    "entities.teleport.rotation": pigCase(pig => {
        pig.teleport(pos(3.5, 42.5), { rotation: { x: 15, y: -90 } });
        return [vec(pig.location), rotation(pig), vec(pig.getViewDirection())];
    }),
    "entities.teleport.facing": pigCase(pig => {
        pig.triggerEvent("minecraft:ageable_grow_up");
        pig.teleport(pos(2.5), { facingLocation: pos(5.5) });
        return [rotation(pig), vec(pig.getViewDirection())];
    }),
    "entities.teleport.try_clear": pigCase(pig => {
        const success = pig.tryTeleport(pos(4.5, 42.5), { checkForBlocks: true });
        return [success, vec(pig.location)];
    }),
    "entities.teleport.try_blocked": scenario(({ dim, spawn, cleanup }) => {
        const pig = spawn();
        const block = dim.getBlock(pos(4, 43));
        const original = block.permutation;
        cleanup.push(() => block.setPermutation(original));
        block.setType("minecraft:stone");
        const success = pig.tryTeleport(pos(4.5), { checkForBlocks: true });
        return [success, vec(pig.location)];
    }),
    "entities.motion.impulse_and_clear": pigCase(pig => {
        const before = vec(pig.getVelocity());
        pig.applyImpulse({ x: 0.25, y: 0.125, z: -0.25 });
        const impulse = vec(pig.getVelocity());
        pig.clearVelocity();
        return [before, impulse, vec(pig.getVelocity())];
    }),
    "entities.motion.knockback": pigCase(pig => {
        pig.clearVelocity();
        pig.applyKnockback({ x: -0.375, z: 0.25 }, 0.125);
        return vec(pig.getVelocity());
    }),
    "entities.motion.teleport_drops_velocity": pigCase(pig => {
        pig.applyImpulse({ x: 0.25, y: 0.125, z: 0 });
        const before = vec(pig.getVelocity());
        pig.teleport(pos(4.5), { keepVelocity: false });
        return [before, vec(pig.getVelocity())];
    }),
    "entities.motion.teleport_keeps_velocity": pigCase(pig => {
        pig.applyImpulse({ x: 0.25, y: 0.125, z: 0 });
        const before = vec(pig.getVelocity());
        pig.teleport(pos(4.5), { keepVelocity: true });
        return [before, vec(pig.getVelocity())];
    }),
    "entities.rotation.set_view": pigCase(pig => {
        pig.setRotation({ x: -30, y: 45 });
        return [rotation(pig), vec(pig.getViewDirection())];
    }),
    "entities.property.dynamic_types": pigCase(pig => {
        const values = { flag: false, number: -1.5, text: "é", vector: { x: 1, y: -2, z: 3 } };
        for (const [key, value] of Object.entries(values)) pig.setDynamicProperty(key, value);
        return pig.getDynamicPropertyIds().sort().map(key => {
            const value = pig.getDynamicProperty(key);
            return [key, value && typeof value === "object" ? vec(value) : value ?? null];
        });
    }),
    "entities.property.dynamic_delete": pigCase(pig => {
        pig.setDynamicProperty("first", 1);
        pig.setDynamicProperty("second", 2);
        pig.setDynamicProperty("first");
        return [pig.getDynamicPropertyIds().sort(), pig.getDynamicProperty("first") ?? null,
            pig.getDynamicProperty("second") ?? null];
    }),
    "entities.property.dynamic_clear_isolation": scenario(({ spawn }) => {
        const first = spawn("pig", -2.5);
        const second = spawn("pig", 2.5);
        first.setDynamicProperty("value", 1);
        second.setDynamicProperty("value", 2);
        first.clearDynamicProperties();
        return [first.getDynamicPropertyIds().sort(), second.getDynamicProperty("value") ?? null];
    }),

    "entities.query.type": queryCase({ type: "minecraft:pig" }),
    "entities.query.exclude_types": queryCase({ excludeTypes: ["minecraft:cow", "minecraft:sheep"] }),
    "entities.query.name": queryCase({ name: "Near" }),
    "entities.query.exclude_names": queryCase({ excludeNames: ["Near"] }),
    "entities.query.family": queryCase({ families: ["animal", "cow"] }),
    "entities.query.exclude_families": queryCase({ excludeFamilies: ["pig", "sheep"] }),
    "entities.query.tags_all": queryCase({ tags: ["marked", "far"] }),
    "entities.query.exclude_tags_any": queryCase({ excludeTags: ["marked", "far"] }),
    "entities.query.combine_filters": queryCase({ type: "minecraft:pig", name: "Far", tags: ["marked"] }),
    "entities.query.closest": queryCase({ closest: 2 }, true),
    "entities.query.farthest": queryCase({ farthest: 2 }, true),
    "entities.query.distance_band": queryCase({ minDistance: 0.6, maxDistance: 1.6 }),
    "entities.query.volume": queryCase({ location: pos(-1, 43), maxDistance: 2, volume: { x: 2, y: 1, z: 1 } }),
    "entities.query.yaw_range": queryCase({ minHorizontalRotation: -20, maxHorizontalRotation: 45 }),
    "entities.query.block_location": scenario(({ dim, spawn }) => {
        const fixtures = [spawn("pig", 0.5, 43.5), spawn("pig", 2.5, 43.5), spawn("pig", 0.5, 45.5)];
        return queryLabels(dim.getEntitiesAtBlockLocation(pos(0, 43)), fixtures);
    }),

    "entities.damage.default": damageCase(3),
    "entities.damage.fractional": damageCase(1.25),
    "entities.damage.zero": damageCase(0),
    "entities.damage.negative": damageCase(-2),
    "entities.damage.fall": damageCase(3, EntityDamageCause.fall),
    "entities.damage.drowning": damageCase(3, EntityDamageCause.drowning),
    "entities.damage.fire": damageCase(3, EntityDamageCause.fire),
    "entities.damage.fire_with_resistance": damageCase(3, EntityDamageCause.fire, "fire_resistance"),
    "entities.damage.lava_with_resistance": damageCase(3, EntityDamageCause.lava, "fire_resistance"),
    "entities.damage.with_resistance": damageCase(5, EntityDamageCause.entityAttack, "resistance"),
    "entities.damage.with_absorption": damageCase(3, EntityDamageCause.entityAttack, "absorption"),
    "entities.damage.fire_immune_mob": damageCase(3, EntityDamageCause.fire, undefined, "blaze"),
    "entities.damage.smaller_repeat": repeatedDamage(1),
    "entities.damage.equal_repeat": repeatedDamage(2),
    "entities.damage.larger_repeat": repeatedDamage(4),
    "entities.damage.attacker": scenario(({ spawn }) => {
        const pig = spawn();
        const cow = spawn("cow", -3.5);
        return [pig.applyDamage(3, { cause: EntityDamageCause.entityAttack, damagingEntity: cow }),
            health(pig).currentValue, vec(pig.getVelocity())];
    }),
    "entities.damage.projectile": scenario(({ spawn }) => {
        const pig = spawn();
        const arrow = spawn("arrow", -3.5);
        const cow = spawn("cow", -5.5);
        arrow.getComponent("minecraft:projectile").owner = cow;
        const applied = pig.applyDamage(3, { damagingProjectile: arrow, damagingEntity: cow });
        return [applied, health(pig).currentValue];
    }),
    "entities.damage.attribute_set": pigCase(pig => {
        const hp = health(pig);
        return [hp.setCurrentValue(4.5), hp.currentValue];
    }),
    "entities.damage.attribute_beyond_max": pigCase(pig => {
        const hp = health(pig);
        return [attempt(() => hp.setCurrentValue(hp.effectiveMax + 1)), hp.currentValue];
    }),
    "entities.damage.attribute_reset_max": pigCase(pig => {
        const hp = health(pig);
        pig.applyDamage(4);
        const injured = hp.currentValue;
        hp.resetToMaxValue();
        return [injured, hp.currentValue, hp.effectiveMax];
    }),
    "entities.damage.attribute_reset_default": pigCase(pig => {
        const hp = health(pig);
        hp.setCurrentValue(2);
        hp.resetToDefaultValue();
        return [hp.currentValue, hp.defaultValue];
    }),
    "entities.damage.lethal": scenario(({ spawn }) => {
        // silverfish have an empty loot table
        const mob = spawn("silverfish");
        const accepted = mob.applyDamage(health(mob).currentValue);
        return [accepted, mob.isValid, attempt(() => health(mob)?.currentValue)];
    }),
    "entities.damage.kill": scenario(({ spawn }) => {
        const mob = spawn("silverfish");
        const accepted = mob.kill();
        return [accepted, mob.isValid, attempt(() => health(mob)?.currentValue)];
    }),

    "entities.effect.add_default": effectCase("speed", 100),
    "entities.effect.add_amplified": effectCase("speed", 100, { amplifier: 2 }),
    "entities.effect.add_hidden_particles": effectCase("invisibility", 60, { showParticles: false }),
    "entities.effect.add_short": effectCase("jump_boost", 1),
    "entities.effect.add_qualified": effectCase("minecraft:speed", 100, { amplifier: 1 }),
    "entities.effect.add_effect_type": pigCase(pig => {
        const type = EffectTypes.get("speed");
        if (!type) return [null];
        const added = pig.addEffect(type, 80);
        return [type.getName(), effectState(added), readEffect(pig, type)];
    }),
    "entities.effect.add_zero_duration": pigCase(pig => [
        attempt(() => effectState(pig.addEffect("speed", 0))), readEffect(pig, "speed")
    ]),
    "entities.effect.add_amplifier_out_of_range": pigCase(pig => [
        attempt(() => effectState(pig.addEffect("speed", 100, { amplifier: 256 }))), readEffect(pig, "speed")
    ]),
    "entities.effect.add_unknown": pigCase(pig => [
        attempt(() => effectState(pig.addEffect("parity:missing", 100))), pig.getEffects().length
    ]),
    "entities.effect.get_missing": pigCase(pig => [readEffect(pig, "speed"), pig.getEffects().length]),
    "entities.effect.list_multiple": pigCase(pig => {
        pig.addEffect("speed", 84, { amplifier: 1 });
        pig.addEffect("slowness", 52);
        pig.addEffect("jump_boost", 63, { amplifier: 2 });
        return pig.getEffects().map(effectState).sort((a, b) => (a[0] > b[0]) - (a[0] < b[0]));
    }),
    "entities.effect.remove_missing": pigCase(pig => [pig.removeEffect("speed"), readEffect(pig, "speed")]),
    "entities.effect.remove_twice": pigCase(pig => {
        pig.addEffect("speed", 100);
        return [pig.removeEffect("speed"), pig.removeEffect("speed"), pig.getEffects().length];
    }),
    "entities.effect.remove_keeps_other": pigCase(pig => {
        pig.addEffect("speed", 100);
        pig.addEffect("slowness", 60);
        return [pig.removeEffect("speed"), readEffect(pig, "speed"), readEffect(pig, "slowness")];
    }),
    "entities.effect.remove_via_alias": pigCase(pig => {
        pig.addEffect("speed", 100);
        return [pig.removeEffect("minecraft:speed"), readEffect(pig, "speed")];
    }),
    "entities.effect.handle_after_remove": pigCase(pig => {
        pig.addEffect("speed", 100);
        const handle = pig.getEffect("speed");
        const before = handle.isValid;
        pig.removeEffect("speed");
        return [before, handle.isValid, attempt(() => handle.duration)];
    }),
    "entities.effect.replace_equal": replaceEffect(100, 1, 100, 1),
    "entities.effect.replace_same_longer": replaceEffect(100, 1, 160, 1),
    "entities.effect.replace_same_shorter": replaceEffect(100, 1, 40, 1),
    "entities.effect.replace_stronger_shorter": replaceEffect(100, 1, 40, 2),
    "entities.effect.replace_weaker_longer": replaceEffect(100, 2, 160, 1),
    "entities.effect.isolation": scenario(({ spawn }) => {
        const a = spawn("pig", -2.5);
        const b = spawn("pig", 2.5);
        a.addEffect("speed", 100);
        return [readEffect(a, "speed"), readEffect(b, "speed")];
    }),
    "entities.effect.health_boost": pigCase(pig => {
        const hp = health(pig);
        const before = [hp.currentValue, hp.effectiveMax];
        pig.addEffect("health_boost", 100, { amplifier: 1 });
        const boosted = [hp.currentValue, hp.effectiveMax];
        pig.removeEffect("health_boost");
        return [before, boosted, [hp.currentValue, hp.effectiveMax]];
    }),
    "entities.effect.set_fire_and_extinguish": pigCase(pig => {
        const before = fireTicks(pig);
        const lit = pig.setOnFire(3, false);
        const during = fireTicks(pig);
        const extinguished = pig.extinguishFire(false);
        return [before, lit, during, extinguished, fireTicks(pig), pig.extinguishFire(false)];
    }),
    "entities.effect.set_fire_with_resistance": pigCase(pig => {
        pig.addEffect("fire_resistance", 100);
        return [pig.setOnFire(3, false), fireTicks(pig)];
    }),

    "entities.tags.empty": pigCase(pig => [pig.hasTag("parity"), pig.getTags()]),
    "entities.tags.add": pigCase(pig => [pig.addTag("parity"), pig.hasTag("parity"), pig.getTags()]),
    "entities.tags.add_duplicate": pigCase(pig => [pig.addTag("parity"), pig.addTag("parity"), pig.getTags()]),
    "entities.tags.remove_absent": pigCase(pig => [pig.removeTag("parity"), pig.getTags()]),
    "entities.tags.remove_present": pigCase(pig => {
        pig.addTag("parity");
        pig.addTag("keep");
        return [pig.removeTag("parity"), pig.hasTag("parity"), pig.getTags().sort()];
    }),
    "entities.tags.remove_readd": pigCase(pig => {
        pig.addTag("parity");
        return [pig.removeTag("parity"), pig.addTag("parity"), pig.getTags()];
    }),
    "entities.tags.case_sensitive": pigCase(pig => {
        pig.addTag("Alpha");
        pig.addTag("alpha");
        return [pig.removeTag("Alpha"), pig.hasTag("alpha"), pig.hasTag("Alpha"), pig.getTags().sort()];
    }),
    "entities.tags.punctuation_and_space": pigCase(pig => {
        const tag = "parity:group one";
        return [pig.addTag(tag), pig.hasTag(tag), pig.getTags()];
    }),
    "entities.tags.unicode": pigCase(pig => {
        const tag = "équipe";
        return [pig.addTag(tag), pig.hasTag(tag), pig.getTags()];
    }),
    "entities.tags.length_255": tagLength(255),
    "entities.tags.length_256": tagLength(256),
    "entities.tags.snapshot": pigCase(pig => {
        pig.addTag("first");
        const saved = pig.getTags();
        pig.addTag("second");
        return [saved.sort(), pig.getTags().sort()];
    }),
    "entities.tags.isolation": scenario(({ spawn }) => {
        const a = spawn("pig", -2.5);
        const b = spawn("pig", 2.5);
        a.addTag("parity");
        b.addTag("other");
        return [a.getTags().sort(), b.getTags().sort(), b.hasTag("parity")];
    }),
    "entities.tags.matches": pigCase(pig => {
        pig.addTag("marked");
        return [pig.matches({ tags: ["marked"] }), pig.matches({ tags: ["marked", "missing"] }),
            pig.matches({ excludeTags: ["marked"] })];
    }),

    "entities.scores.objective_lifecycle": scenario(({ objective }) => {
        const board = world.scoreboard;
        const obj = objective();
        const before = [obj.id, obj.displayName, obj.isValid, board.getObjective(obj.id)?.id ?? null];
        const removed = board.removeObjective(obj);
        return [before, removed, obj.isValid, board.getObjective(objectiveId) === undefined];
    }),
    "entities.scores.missing": scoreCase((obj, pig) => [
        obj.hasParticipant(pig), attempt(() => obj.getScore(pig)), obj.getParticipants().length
    ]),
    "entities.scores.set_zero": scoreCase((obj, pig) => {
        obj.setScore(pig, 0);
        return [obj.getScore(pig), obj.hasParticipant(pig), obj.getParticipants().length];
    }),
    "entities.scores.set_negative": scoreCase((obj, pig) => {
        obj.setScore(pig, -4);
        return [obj.getScore(pig), obj.hasParticipant(pig)];
    }),
    "entities.scores.overwrite": scoreCase((obj, pig) => {
        obj.setScore(pig, 6);
        const before = obj.getScore(pig);
        obj.setScore(pig, -2);
        return [before, obj.getScore(pig), obj.getScores().length];
    }),
    "entities.scores.add_missing": scoreCase((obj, pig) => {
        const added = obj.addScore(pig, 4);
        return [added, obj.getScore(pig), obj.hasParticipant(pig)];
    }),
    "entities.scores.add_signed": scoreCase((obj, pig) => {
        obj.setScore(pig, -3);
        return [obj.addScore(pig, 7), obj.addScore(pig, -6), obj.getScore(pig)];
    }),
    "entities.scores.remove_missing": scoreCase((obj, pig) => [
        obj.removeParticipant(pig), obj.hasParticipant(pig), obj.getParticipants().length
    ]),
    "entities.scores.remove_repeat": scoreCase((obj, pig) => {
        obj.setScore(pig, 9);
        return [obj.removeParticipant(pig), obj.removeParticipant(pig), obj.hasParticipant(pig),
            attempt(() => obj.getScore(pig)), obj.getScores().length];
    }),
    "entities.scores.identity_roundtrip": scoreCase((obj, pig) => {
        obj.setScore(pig, 5);
        const identity = pig.scoreboardIdentity;
        if (!identity) return [null, obj.getScore(pig)];
        const listed = obj.getParticipants()[0];
        return [identity.type, identity.isValid, identity.getEntity()?.id === pig.id,
            listed?.id === identity.id, obj.getScore(identity)];
    }),
    "entities.scores.write_via_identity": scoreCase((obj, pig) => {
        obj.setScore(pig, 3);
        const [identity] = obj.getParticipants();
        obj.setScore(identity, 8);
        return [obj.addScore(identity, -1), obj.getScore(pig), obj.hasParticipant(identity)];
    }),
    "entities.scores.list_mixed_participants": scoreCase((obj, pig) => {
        pig.nameTag = "Parity subject";
        obj.setScore(pig, -2);
        obj.setScore("Parity subject", 6);
        return obj.getScores().map(({ participant, score }) => [
            score, participant.type, participant.getEntity()?.id === pig.id
        ]).sort((a, b) => a[0] - b[0]);
    }),
    "entities.scores.same_name_distinct_entities": scenario(({ spawn, objective }) => {
        const a = spawn("pig", -2.5);
        const b = spawn("pig", 2.5);
        a.nameTag = b.nameTag = "Parity subject";
        const obj = objective();
        obj.setScore(a, 2);
        obj.setScore(b, 5);
        return [obj.getScore(a), obj.getScore(b), obj.getParticipants().length];
    }),
    "entities.scores.objective_isolation": scenario(({ spawn, objective }) => {
        const pig = spawn();
        const a = objective();
        const b = objective(secondObjectiveId);
        a.setScore(pig, 2);
        b.setScore(pig, -5);
        return [a.removeParticipant(pig), a.hasParticipant(pig), b.hasParticipant(pig), b.getScore(pig)];
    }),
    "entities.scores.query_min": scoreQuery({ objective: objectiveId, minScore: 0 }),
    "entities.scores.query_max": scoreQuery({ objective: objectiveId, maxScore: 0 }),
    "entities.scores.query_exact": scoreQuery({ objective: objectiveId, minScore: 0, maxScore: 0 }),
    "entities.scores.query_excluded_range": scoreQuery({
        objective: objectiveId, minScore: -3, maxScore: 0, exclude: true
    }),
    "entities.scores.query_two_objectives": scoreQuery(
        { objective: objectiveId, minScore: 0 }, { objective: secondObjectiveId, minScore: 4 }
    ),
    "entities.scores.matches": scoreCase((obj, pig) => {
        obj.setScore(pig, -3);
        return [pig.matches({ scoreOptions: [{ objective: obj.id, maxScore: -1 }] }),
            pig.matches({ scoreOptions: [{ objective: obj.id, minScore: 0 }] })];
    })
};
