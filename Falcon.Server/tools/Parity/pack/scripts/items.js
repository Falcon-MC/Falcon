import { EnchantmentTypes, ItemLockMode, ItemStack, ItemTypes, world } from "@minecraft/server";

const item = (name, amount) => new ItemStack("minecraft:" + name, amount);
const stack = value => value ? [value.typeId, value.amount] : null;
const display = value => value ? [value.nameTag ?? null, value.getLore()] : null;
const flags = value => [value.keepOnDeath, value.lockMode];
const restrictions = value => [value.getCanDestroy(), value.getCanPlaceOn()];
const dynamic = value => [
    value.getDynamicPropertyIds().sort().map(key => {
        const data = value.getDynamicProperty(key);
        return [key, data && typeof data === "object" ? [data.x, data.y, data.z] : data ?? null];
    }),
    value.getDynamicPropertyTotalByteCount(),
];

function attempt(operation) {
    try {
        return [true, operation() ?? null];
    } catch (error) {
        return [false, error.name ?? "Error"];
    }
}

function named(name, amount, label) {
    const value = item(name, amount);
    value.nameTag = label;
    return value;
}

function decorated(name, amount) {
    const value = named(name, amount, "Parity");
    value.setLore(["first", "second"]);
    return value;
}

const profile = name => () => {
    const value = item(name, 255);
    return [value.amount, value.maxAmount, value.isStackable];
};

const writeAmount = (name, amount) => () => {
    const value = item(name, 2);
    const result = attempt(() => { value.amount = amount; });
    return [result, value.amount, value.maxAmount];
};

function compareStacks(first, second) {
    return [first.isStackable, second.isStackable, first.isStackableWith(second), second.isStackableWith(first)];
}

const component = (name, id, read) => () => {
    const value = item(name);
    const part = value.getComponent("minecraft:" + id);
    return [value.hasComponent("minecraft:" + id), part ? read(part, value) : null];
};

const durability = (name, read) => component(name, "durability", read);
const durabilityProfile = name => durability(name, part => [part.damage, part.maxDurability]);
const writeDamage = value => durability("iron_pickaxe", part => {
    part.damage = 3;
    const result = attempt(() => { part.damage = value(part.maxDurability); });
    return [result, part.damage, part.maxDurability];
});

const enchantable = (name, read) => component(name, "enchantable", read);
function enchantment(name, level) {
    const type = EnchantmentTypes.get("minecraft:" + name);
    if (!type) throw new Error("Missing enchantment type " + name);
    return { type, level };
}
const enchantments = part => part.getEnchantments()
    .map(entry => [entry.type.id, entry.level])
    .sort((a, b) => a[0] < b[0] ? -1 : Number(a[0] > b[0]));

const food = name => component(name, "food", part =>
    [part.nutrition, part.saturationModifier, part.canAlwaysEat, part.usingConvertsTo ?? null]);

const cooldown = name => component(name, "cooldown", part =>
    [part.cooldownCategory, part.cooldownTicks, part.isCooldownCategory(part.cooldownCategory),
        part.isCooldownCategory("parity_missing")]);

const inventory = block => block?.getComponent("minecraft:inventory")?.container;
const position = x => ({ x, y: 210, z: 20 });
const place = (dimension, x, type) => dimension.runCommand(`setblock ${x} 210 20 minecraft:${type}`);

function reset(dimension, x) {
    const block = dimension.getBlock(position(x));
    if (block?.typeId === "minecraft:air") return;
    // empty the block before replacing it to keep dropped items out of later cases
    inventory(block)?.clearAll();
    place(dimension, x, "air");
}

function withContainers(types, inspect) {
    return () => {
        const dimension = world.getDimension("overworld");
        const positions = types.length === 1 ? [-6] : [-6, 6];
        try {
            const containers = types.map((type, i) => {
                const x = positions[i];
                reset(dimension, x);
                place(dimension, x, type);
                return inventory(dimension.getBlock(position(x)));
            });
            const missing = containers.findIndex(value => !value);
            return missing < 0 ? inspect(...containers, dimension) : ["missing_inventory", types[missing]];
        } finally {
            for (const x of positions) reset(dimension, x);
        }
    };
}

const chest = inspect => withContainers(["chest"], inspect);
const chests = inspect => withContainers(["chest", "chest"], inspect);
const at = (container, ...slots) => slots.map(slot => stack(container.getItem(slot)));

function fill(container, name) {
    const value = item(name);
    value.amount = value.maxAmount;
    for (let slot = 0; slot < container.size; slot++) container.setItem(slot, value);
}

function containerProfile(type) {
    return withContainers([type], container => {
        const before = container.emptySlotsCount;
        const last = container.size - 1;
        container.setItem(last, item("apple", 2));
        return [container.isValid, container.size, before, container.emptySlotsCount, stack(container.getItem(last))];
    });
}

function add(destination, value, ...slots) {
    const remainder = destination.addItem(value);
    return [stack(remainder), stack(value), destination.emptySlotsCount, at(destination, ...slots)];
}

function moveBetween(setup) {
    return chests((from, to) => {
        setup(from, to);
        const result = attempt(() => from.moveItem(2, 4, to));
        return [result, at(from, 2), at(to, 4)];
    });
}

function transferBetween(setup) {
    return chests((from, to) => {
        setup(from, to);
        const result = attempt(() => stack(from.transferItem(2, to)));
        return [result, at(from, 2), at(to, 0, 1, 4), to.emptySlotsCount];
    });
}

function droppedItem(value) {
    const dimension = world.getDimension("overworld");
    const entity = dimension.spawnItem(value, { x: 0.5, y: 210, z: 23.5 });
    try {
        const dropped = entity.getComponent("minecraft:item")?.itemStack;
        return [entity.typeId, stack(dropped), display(dropped)];
    } finally {
        entity.remove();
    }
}

export const itemCases = {
    "items.stack.default": () => {
        const value = item("apple");
        return [stack(value), value.type.id];
    },
    "items.stack.item_type": () => {
        const type = ItemTypes.get("minecraft:iron_ingot");
        return type ? [type.id, stack(new ItemStack(type, 4))] : ["missing_type"];
    },
    "items.stack.matches": () => {
        const value = item("stone");
        return [value.matches("minecraft:stone"), value.matches("stone"), value.matches("minecraft:dirt")];
    },
    "items.stack.unknown_identifier": () => attempt(() => stack(new ItemStack("parity:missing"))),
    "items.stack.constructor_zero": () => attempt(() => stack(item("apple", 0))),
    "items.stack.constructor_256": () => attempt(() => stack(item("apple", 256))),
    "items.stack.limit_block": profile("stone"),
    "items.stack.limit_pearl": profile("ender_pearl"),
    "items.stack.limit_empty_bucket": profile("bucket"),
    "items.stack.limit_filled_bucket": profile("water_bucket"),
    "items.stack.limit_honey": profile("honey_bottle"),
    "items.stack.limit_tool": profile("diamond_sword"),
    "items.stack.write_at_limit": writeAmount("egg", 16),
    "items.stack.write_over_limit": writeAmount("egg", 17),
    "items.stack.write_255": writeAmount("diamond_sword", 255),
    "items.stack.write_zero": writeAmount("apple", 0),
    "items.stack.write_negative": writeAmount("apple", -1),
    "items.stack.write_256": writeAmount("apple", 256),
    "items.stack.compatible_different_amount": () => compareStacks(item("snowball", 2), item("snowball", 7)),
    "items.stack.incompatible_type": () => compareStacks(item("apple"), item("golden_apple")),
    "items.stack.nonstackable_same_type": () => compareStacks(item("diamond_sword"), item("diamond_sword")),
    "items.stack.compatible_equal_names": () =>
        compareStacks(named("apple", 1, "Named"), named("apple", 2, "Named")),
    "items.stack.incompatible_name": () => compareStacks(item("apple"), named("apple", 1, "Named")),
    "items.stack.incompatible_lore_order": () => {
        const first = decorated("apple", 1);
        const second = first.clone();
        second.setLore(["second", "first"]);
        return compareStacks(first, second);
    },

    "items.metadata.defaults": () => {
        const value = item("diamond_sword");
        return [display(value), flags(value), restrictions(value), dynamic(value)];
    },
    "items.metadata.unicode_name": () => [display(named("apple", 1, "Épée ⚔")), display(item("apple"))],
    "items.metadata.empty_name": () => {
        const value = named("apple", 1, "Before");
        value.nameTag = "";
        return [display(value), value.isStackableWith(item("apple"))];
    },
    "items.metadata.undefined_name": () => {
        const value = named("apple", 1, "Before");
        value.nameTag = undefined;
        return [display(value), value.isStackableWith(item("apple"))];
    },
    "items.metadata.name_255": () => {
        const value = named("apple", 1, "Before");
        const result = attempt(() => { value.nameTag = "x".repeat(255); });
        return [result, value.nameTag?.length ?? 0];
    },
    "items.metadata.name_256": () => {
        const value = named("apple", 1, "Before");
        const result = attempt(() => { value.nameTag = "x".repeat(256); });
        return [result, value.nameTag?.length ?? 0];
    },
    "items.metadata.lore_array_copy": () => {
        const value = item("apple");
        const lines = ["§aColor", "", "third"];
        value.setLore(lines);
        lines[0] = "changed";
        const read = value.getLore();
        read.push("extra");
        return [read, value.getLore()];
    },
    "items.metadata.lore_clear": () => {
        const value = decorated("apple", 1);
        value.setLore([]);
        const first = display(value);
        value.setLore(["restored"]);
        value.setLore();
        return [first, display(value)];
    },
    "items.metadata.lock_mode_transitions": () => {
        const value = item("apple");
        return [ItemLockMode.slot, ItemLockMode.inventory, ItemLockMode.none].map(mode => {
            value.lockMode = mode;
            return value.lockMode;
        });
    },
    "items.metadata.keep_on_death_clone": () => {
        const value = item("apple");
        value.keepOnDeath = true;
        const copy = value.clone();
        copy.keepOnDeath = false;
        return [flags(value), flags(copy)];
    },
    "items.metadata.can_destroy": () => {
        const value = item("iron_pickaxe");
        value.setCanDestroy(["minecraft:stone", "minecraft:obsidian"]);
        const before = restrictions(value);
        value.setCanDestroy();
        return [before, restrictions(value)];
    },
    "items.metadata.can_place_on": () => {
        const value = item("stone");
        value.setCanPlaceOn(["minecraft:dirt", "minecraft:grass_block"]);
        const before = restrictions(value);
        value.setCanPlaceOn([]);
        return [before, restrictions(value)];
    },
    "items.metadata.clone_display_and_amount": () => {
        const value = decorated("apple", 5);
        const copy = value.clone();
        const before = [stack(copy), display(copy)];
        copy.amount = 2;
        copy.nameTag = "Copy";
        copy.setLore(["replaced"]);
        return [before, [stack(value), display(value)], [stack(copy), display(copy)]];
    },
    "items.metadata.clone_adventure_lists": () => {
        const value = item("stone");
        value.setCanDestroy(["minecraft:stone"]);
        value.setCanPlaceOn(["minecraft:dirt"]);
        const copy = value.clone();
        const before = restrictions(copy);
        copy.setCanDestroy();
        copy.setCanPlaceOn(["minecraft:grass_block"]);
        return [before, restrictions(value), restrictions(copy)];
    },
    "items.dynamic.value_types": () => {
        const value = item("diamond_sword");
        value.setDynamicProperty("active", false);
        value.setDynamicProperty("rating", -2.5);
        value.setDynamicProperty("title", "café");
        value.setDynamicProperty("offset", { x: 1.5, y: -2, z: 3 });
        return dynamic(value);
    },
    "items.dynamic.replace_type": () => {
        const value = item("diamond_sword");
        value.setDynamicProperty("sample", 4);
        const before = dynamic(value);
        value.setDynamicProperty("sample", "four");
        return [before, dynamic(value)];
    },
    "items.dynamic.remove_single_key": () => {
        const value = item("diamond_sword");
        value.setDynamicProperty("drop", 4);
        value.setDynamicProperty("keep", true);
        value.setDynamicProperty("drop", undefined);
        return [value.getDynamicProperty("drop") ?? null, dynamic(value)];
    },
    "items.dynamic.clone_and_clear": () => {
        const value = item("diamond_sword");
        value.setDynamicProperty("sample", "original");
        const copy = value.clone();
        const before = dynamic(copy);
        copy.clearDynamicProperties();
        return [before, dynamic(value), dynamic(copy)];
    },
    "items.dynamic.stackable_item": () => {
        const value = item("apple", 2);
        const result = attempt(() => value.setDynamicProperty("sample", 1));
        return [result, value.getDynamicProperty("sample") ?? null, stack(value), value.isStackable];
    },

    "items.component.enumeration": () =>
        ["apple", "iron_pickaxe", "ender_pearl", "stone"]
            .map(name => item(name).getComponents().map(part => part.typeId).sort()),
    "items.component.missing": component("stone", "durability", part => part.maxDurability),
    "items.component.food_meal": food("baked_potato"),
    "items.component.food_always_edible": food("golden_apple"),
    "items.component.food_remainder": food("honey_bottle"),
    "items.component.compostable": component("wheat_seeds", "compostable", part => part.compostingChance),
    "items.component.cooldown_pearl": cooldown("ender_pearl"),
    "items.component.cooldown_chorus": cooldown("chorus_fruit"),
    "items.durability.wood_tool": durabilityProfile("wooden_sword"),
    "items.durability.netherite_tool": durabilityProfile("netherite_pickaxe"),
    "items.durability.armor": durabilityProfile("iron_helmet"),
    "items.durability.shield": durabilityProfile("shield"),
    "items.durability.damage_negative": writeDamage(() => -1),
    "items.durability.damage_at_max": writeDamage(max => max),
    "items.durability.damage_over_max": writeDamage(max => max + 1),
    "items.durability.clone_isolation": durability("shears", (part, value) => {
        part.damage = 6;
        const cloned = value.clone();
        const copy = cloned.getComponent("minecraft:durability");
        const before = copy.damage;
        copy.damage = 2;
        return [before, part.damage, copy.damage, cloned.typeId];
    }),
    "items.durability.unbreaking_chance": durability("leather_boots", part => {
        const bounds = attempt(() => {
            const range = part.getDamageChanceRange();
            return [range.min, range.max];
        });
        return [bounds, [0, 1, 3].map(level => attempt(() => part.getDamageChance(level)))];
    }),
    "items.enchantment.add_and_lookup": enchantable("diamond_sword", part => {
        const sharpness = enchantment("sharpness", 3);
        const canAdd = part.canAddEnchantment(sharpness);
        part.addEnchantment(sharpness);
        return [canAdd, part.hasEnchantment(sharpness.type), part.getEnchantment(sharpness.type)?.level ?? null,
            enchantments(part)];
    }),
    "items.enchantment.wrong_item": enchantable("diamond_sword", part => {
        const boots = enchantment("feather_falling", 1);
        return [attempt(() => part.canAddEnchantment(boots)), attempt(() => part.addEnchantment(boots)),
            enchantments(part)];
    }),
    "items.enchantment.conflicting_types": enchantable("trident", part => {
        part.addEnchantment(enchantment("loyalty", 2));
        const riptide = enchantment("riptide", 1);
        return [attempt(() => part.canAddEnchantment(riptide)), attempt(() => part.addEnchantment(riptide)),
            enchantments(part)];
    }),
    "items.enchantment.level_over_max": enchantable("diamond_sword", part => {
        const type = enchantment("sharpness", 1).type;
        const over = { type, level: type.maxLevel + 1 };
        return [type.maxLevel, attempt(() => part.canAddEnchantment(over)),
            attempt(() => part.addEnchantment(over)), enchantments(part)];
    }),
    "items.enchantment.replace_level": enchantable("diamond_sword", part => {
        part.addEnchantment(enchantment("sharpness", 1));
        const replacement = enchantment("sharpness", 4);
        return [attempt(() => part.canAddEnchantment(replacement)),
            attempt(() => part.addEnchantment(replacement)), enchantments(part)];
    }),
    "items.enchantment.remove_and_clear": enchantable("iron_pickaxe", part => {
        const efficiency = enchantment("efficiency", 2);
        part.addEnchantments([efficiency, enchantment("unbreaking", 1), enchantment("mending", 1)]);
        const before = enchantments(part);
        part.removeEnchantment(efficiency.type);
        const after = enchantments(part);
        part.removeAllEnchantments();
        return [before, after, enchantments(part)];
    }),
    "items.enchantment.clone_isolation": enchantable("iron_pickaxe", (part, value) => {
        const efficiency = enchantment("efficiency", 2);
        part.addEnchantment(efficiency);
        const cloned = value.clone();
        const copy = cloned.getComponent("minecraft:enchantable");
        const before = enchantments(copy);
        copy.removeEnchantment(efficiency.type);
        return [before, enchantments(part), enchantments(copy), cloned.typeId];
    }),

    "items.container.chest_size": containerProfile("chest"),
    "items.container.barrel_size": containerProfile("barrel"),
    "items.container.hopper_size": containerProfile("hopper"),
    "items.container.dispenser_size": containerProfile("dispenser"),
    "items.container.dropper_size": containerProfile("dropper"),
    "items.container.furnace_size": containerProfile("furnace"),
    "items.container.get_negative_slot": chest(c => attempt(() => stack(c.getItem(-1)))),
    "items.container.get_slot_past_end": chest(c => attempt(() => c.getSlot(c.size).isValid)),
    "items.container.set_slot_past_end": chest(c => {
        const result = attempt(() => c.setItem(c.size, item("apple")));
        return [result, c.emptySlotsCount];
    }),
    "items.container.replace_stack": chest(c => {
        c.setItem(0, decorated("apple", 5));
        c.setItem(0, item("stone", 2));
        return [at(c, 0), display(c.getItem(0)), c.emptySlotsCount];
    }),
    "items.container.set_item_copy": chest(c => {
        const value = decorated("apple", 5);
        c.setItem(3, value);
        value.amount = 2;
        value.nameTag = "Outside";
        return [stack(value), at(c, 3), display(c.getItem(3))];
    }),
    "items.container.get_item_copy": chest(c => {
        c.setItem(3, decorated("apple", 5));
        const copy = c.getItem(3);
        copy.amount = 2;
        copy.setLore(["Changed"]);
        return [stack(copy), display(copy), at(c, 3), display(c.getItem(3))];
    }),
    "items.container.clear_one": chest(c => {
        c.setItem(0, item("apple", 2));
        c.setItem(1, item("stone", 3));
        c.setItem(0);
        return [at(c, 0, 1), c.emptySlotsCount];
    }),
    "items.container.clear_all": chest(c => {
        const last = c.size - 1;
        c.setItem(0, item("apple"));
        c.setItem(last, item("stone", 6));
        const before = c.emptySlotsCount;
        c.clearAll();
        c.clearAll();
        return [before, c.emptySlotsCount, at(c, 0, last)];
    }),
    "items.container.set_oversized_stack": chest(c => {
        const value = item("ender_pearl");
        value.amount = 65;
        c.setItem(0, value);
        return [stack(value), at(c, 0, 1)];
    }),
    "items.container.invalid_after_removal": chest((c, dimension) => {
        const slot = c.getSlot(0);
        const before = [c.isValid, slot.isValid];
        reset(dimension, -6);
        return [before, c.isValid, slot.isValid, attempt(() => c.size), attempt(() => slot.hasItem())];
    }),

    "items.slot.empty_reference": chest(c => {
        const slot = c.getSlot(0);
        return [slot.isValid, slot.hasItem(), stack(slot.getItem()), attempt(() => slot.amount)];
    }),
    "items.slot.reference_tracks_replacement": chest(c => {
        const slot = c.getSlot(1);
        const before = slot.hasItem();
        c.setItem(1, item("apple", 3));
        const first = [slot.type.id, slot.typeId, slot.amount, slot.maxAmount, slot.isStackable];
        c.setItem(1, item("diamond_sword"));
        return [before, first, slot.typeId, slot.amount, slot.maxAmount, slot.isStackable];
    }),
    "items.slot.set_and_clear": chest(c => {
        const slot = c.getSlot(0);
        slot.setItem(item("snowball", 4));
        const before = at(c, 0);
        slot.setItem(undefined);
        return [before, slot.hasItem(), at(c, 0)];
    }),
    "items.slot.amount_over_stack_limit": chest(c => {
        const slot = c.getSlot(0);
        slot.setItem(item("ender_pearl", 3));
        const result = attempt(() => { slot.amount = 20; });
        return [result, slot.amount, at(c, 0)];
    }),
    "items.slot.amount_zero": chest(c => {
        const slot = c.getSlot(0);
        slot.setItem(item("apple", 3));
        const result = attempt(() => { slot.amount = 0; });
        return [result, slot.hasItem(), at(c, 0)];
    }),
    "items.slot.display_write_through": chest(c => {
        c.setItem(2, decorated("apple", 5));
        const slot = c.getSlot(2);
        slot.nameTag = "Slot";
        slot.setLore(["written in slot"]);
        return [display(slot), display(c.getItem(2))];
    }),
    "items.slot.item_snapshot": chest(c => {
        c.setItem(2, decorated("apple", 5));
        const slot = c.getSlot(2);
        const copy = slot.getItem();
        copy.nameTag = "Snapshot";
        slot.amount = 2;
        return [[stack(copy), display(copy)], [at(c, 2), display(slot)]];
    }),
    "items.slot.lock_and_keep": chest(c => {
        const slot = c.getSlot(2);
        slot.setItem(item("apple"));
        slot.lockMode = ItemLockMode.slot;
        slot.keepOnDeath = true;
        return [flags(slot), flags(c.getItem(2))];
    }),
    "items.slot.adventure_lists": chest(c => {
        const slot = c.getSlot(2);
        slot.setItem(item("stone"));
        slot.setCanDestroy(["minecraft:stone"]);
        slot.setCanPlaceOn(["minecraft:dirt"]);
        const before = restrictions(c.getItem(2));
        slot.setCanDestroy();
        return [before, restrictions(c.getItem(2))];
    }),
    "items.slot.dynamic_write_through": chest(c => {
        const slot = c.getSlot(2);
        slot.setItem(item("diamond_sword"));
        slot.setDynamicProperty("sample", { x: 1, y: 2, z: 3 });
        const before = dynamic(c.getItem(2));
        slot.clearDynamicProperties();
        return [before, dynamic(slot), dynamic(c.getItem(2))];
    }),

    "items.add.first_free_slot": chest(c => {
        c.setItem(0, item("stone"));
        c.setItem(2, item("stone"));
        return add(c, item("apple", 3), 0, 1, 2, 3);
    }),
    "items.add.merge_before_free_slot": chest(c => {
        c.setItem(4, item("apple", 3));
        return add(c, item("apple", 4), 0, 4);
    }),
    "items.add.merge_multiple_slots": chest(c => {
        c.setItem(1, item("snowball", 15));
        c.setItem(4, item("snowball", 14));
        return add(c, item("snowball", 4), 0, 1, 4);
    }),
    "items.add.refuse_different_lore": chest(c => {
        c.setItem(0, decorated("apple", 5));
        const incoming = named("apple", 3, "Parity");
        const result = add(c, incoming, 0, 1);
        return [result, display(c.getItem(0)), display(c.getItem(1))];
    }),
    "items.add.full_without_merge": withContainers(["hopper"], c => {
        fill(c, "stone");
        const value = decorated("apple", 5);
        const remainder = c.addItem(value);
        return [stack(remainder), display(remainder), stack(value), c.emptySlotsCount, at(c, 0, 4)];
    }),
    "items.add.full_partial_merge": withContainers(["hopper"], c => {
        fill(c, "stone");
        c.setItem(4, item("ender_pearl", 15));
        return add(c, item("ender_pearl", 4), 0, 4);
    }),
    "items.add.nonstackable": chest(c => {
        c.setItem(0, item("diamond_sword"));
        return add(c, item("diamond_sword"), 0, 1);
    }),

    "items.move.empty_destination": moveBetween(from => from.setItem(2, item("apple", 5))),
    "items.move.empty_source": moveBetween((from, to) => to.setItem(4, item("apple", 5))),
    "items.move.incompatible_destination": moveBetween((from, to) => {
        from.setItem(2, item("apple", 5));
        to.setItem(4, item("stone", 3));
    }),
    "items.move.partial_merge": moveBetween((from, to) => {
        from.setItem(2, item("ender_pearl", 5));
        to.setItem(4, item("ender_pearl", 14));
    }),
    "items.move.full_merge": moveBetween((from, to) => {
        from.setItem(2, item("apple", 5));
        to.setItem(4, item("apple", 3));
    }),
    "items.move.same_type_different_metadata": chests((from, to) => {
        from.setItem(2, decorated("apple", 5));
        to.setItem(4, item("apple", 3));
        const result = attempt(() => from.moveItem(2, 4, to));
        return [result, at(from, 2), display(from.getItem(2)), at(to, 4), display(to.getItem(4))];
    }),
    "items.move.destination_out_of_bounds": chests((from, to) => {
        from.setItem(2, item("apple", 5));
        const result = attempt(() => from.moveItem(2, to.size, to));
        return [result, at(from, 2), to.emptySlotsCount];
    }),
    "items.move.within_container": chest(c => {
        c.setItem(3, item("stone", 5));
        const result = attempt(() => c.moveItem(3, 10, c));
        return [result, at(c, 3, 10)];
    }),

    "items.swap.different_containers": withContainers(["barrel", "dropper"], (from, to) => {
        from.setItem(2, decorated("apple", 5));
        to.setItem(4, item("stone", 3));
        const result = attempt(() => from.swapItems(2, 4, to));
        return [result, at(from, 2), at(to, 4), display(to.getItem(4))];
    }),
    "items.swap.empty_slot": chests((from, to) => {
        to.setItem(4, item("stone", 3));
        const result = attempt(() => from.swapItems(2, 4, to));
        return [result, at(from, 2), at(to, 4)];
    }),
    "items.swap.within_container": chest(c => {
        c.setItem(0, item("apple", 5));
        c.setItem(1, item("apple", 3));
        const result = attempt(() => c.swapItems(0, 1, c));
        return [result, at(c, 0, 1)];
    }),
    "items.swap.out_of_bounds": chests((from, to) => {
        from.setItem(2, item("apple", 5));
        to.setItem(4, item("stone", 3));
        const result = attempt(() => from.swapItems(-1, 4, to));
        return [result, at(from, 2), at(to, 4)];
    }),

    "items.transfer.empty_destination": transferBetween(from => from.setItem(2, item("apple", 5))),
    "items.transfer.empty_source": transferBetween((from, to) => to.setItem(4, item("apple", 3))),
    "items.transfer.merge_and_spill": transferBetween((from, to) => {
        from.setItem(2, item("ender_pearl", 5));
        to.setItem(4, item("ender_pearl", 14));
    }),
    "items.transfer.full_destination": transferBetween((from, to) => {
        from.setItem(2, item("apple", 5));
        fill(to, "stone");
    }),
    "items.transfer.rejected_metadata": withContainers(["chest", "hopper"], (from, to) => {
        from.setItem(2, decorated("apple", 5));
        fill(to, "stone");
        const result = attempt(() => {
            const remainder = from.transferItem(2, to);
            return [stack(remainder), display(remainder)];
        });
        return [result, at(from, 2), display(from.getItem(2)), to.emptySlotsCount];
    }),
    "items.transfer.partial_into_full": transferBetween((from, to) => {
        from.setItem(2, item("ender_pearl", 5));
        fill(to, "stone");
        to.setItem(4, item("ender_pearl", 14));
    }),
    "items.transfer.metadata_roundtrip": chests((from, to) => {
        const value = decorated("diamond_sword");
        value.getComponent("minecraft:durability").damage = 7;
        from.setItem(2, value);
        const result = attempt(() => stack(from.transferItem(2, to)));
        const after = to.getItem(0);
        return [result, at(from, 2), stack(after), display(after),
            after?.getComponent("minecraft:durability")?.damage ?? null];
    }),

    "items.drop.plain_stack": () => droppedItem(item("snowball", 6)),
    "items.drop.display_metadata": () => droppedItem(decorated("apple", 3)),
};
