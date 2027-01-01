#include "Scripting/Binding/ScriptBootstraps.h"

namespace {
    // native classes the game builds itself: a script calling the constructor gets the game's ReferenceError
    const char *ERRORS = R"JS(
(function (names) {
    const classes = {};
    const set = (target, key, value) =>
        Object.defineProperty(target, key, { value, writable: true, enumerable: true, configurable: true });
    for (const name of names) {
        if (name === "InvalidArgumentError") {
            const cls = class extends Error {
                constructor(funcName, argTypeName, errorType, argIndex) {
                    super();
                    Object.defineProperty(this, "index", { value: argIndex, enumerable: true });
                    Object.defineProperty(this, "type", { value: errorType, enumerable: true });
                }
            };
            Object.defineProperty(cls, "name", { value: name });
            Object.defineProperty(cls.prototype, "name", { value: name, writable: true, configurable: true });
            classes[name] = cls;
            continue;
        }
        // in the game the class itself does not extend Error, its instances do
        const cls = function () {
            throw new ReferenceError("No constructor for native error '" + name + "'.");
        };
        Object.defineProperty(cls, "name", { value: name });
        Object.defineProperty(cls, "prototype", { value: Object.create(Error.prototype, {
            constructor: { value: cls, writable: true, configurable: true } }) });
        classes[name] = cls;
    }
    const make = (name, message, fields) => {
        const cls = classes[name];
        const error = new Error();
        if (cls !== undefined)
            Object.setPrototypeOf(error, cls.prototype);
        // the game gives them in this order
        const stack = error.stack;
        delete error.stack;
        set(error, "name", cls === undefined ? "Error" : name);
        set(error, "message", message);
        Object.defineProperty(error, "stack", { value: stack, writable: true, configurable: true });
        if (fields)
            for (const key of Object.keys(fields))
                if (!Object.prototype.hasOwnProperty.call(error, key))
                    Object.defineProperty(error, key,
                                          { value: fields[key], enumerable: true, configurable: true });
        return result.seal === undefined ? error : result.seal(error);
    };
    const result = { classes, make };
    return result;
})
)JS";

    // the last step of the binding: every member as the game shows it
    const char *SHAPE = R"JS(
(function (native) {
    const FUNCTION = 1, GETSET = 3, CONSTANT = 4;
    const define = Object.defineProperty;
    const isNative = (f) => Function.prototype.toString.call(f).includes("[native code]");
    // objects filled by the server, whose values the accessors of their class read
    const filled = /(Event|Events|Error|Response|^CommandResult|^CustomCommandOrigin|^CustomComponentParameters)$/;
    const values = new WeakMap();
    const unbound = (kind, cls, key) => new ReferenceError(
        "Native " + kind + " [" + cls.name + "::" + key + "] object bound to prototype does not exist.");
    const checkCount = (least, most, count) => {
        if (count < least || (most !== 255 && count > most))
            throw new TypeError("Incorrect number of arguments to function. Expected "
                + (least === most ? least : least + "-" + most) + ", received " + count);
    };
    const named = (key, length, f) => {
        define(f, "name", { value: key, configurable: true });
        return define(f, "length", { value: length, configurable: true });
    };
    const checked = (module, cls, key, isStatic, f, least, most) => named(key, 0, function (...args) {
        if (!isStatic && !(this instanceof cls))
            throw unbound("function", cls, key);
        checkCount(least, most, args.length);
        return f.apply(this, native.convert(module, cls.name + (isStatic ? ".static " : ".") + key, args));
    });
    const kept = (self, kind, cls, key) => {
        const held = self !== null && typeof self === "object" ? values.get(self) : undefined;
        if (held === undefined)
            throw unbound(kind, cls, key);
        return held;
    };
    const constants = new Map();
    const shapes = new Map();

    const shapeMember = (module, cls, target, key, isStatic, [, kind, least, most]) => {
        const found = Object.getOwnPropertyDescriptor(target, key);
        if (found !== undefined && !found.configurable)
            return;
        const attributes = { enumerable: true, configurable: true };
        if (kind === FUNCTION) {
            let f = found?.value;
            if (found === undefined && filled.test(cls.name))
                f = named(key, 0, function (...args) {
                    const held = kept(this, "function", cls, key);
                    checkCount(least, most, args.length);
                    return held[key].apply(this, native.convert(module, cls.name + "." + key, args));
                });
            else if (typeof f !== "function")
                return;
            else if (!isNative(f))
                f = checked(module, cls, key, isStatic, f, least, most);
            define(f, "length", { value: 0, configurable: true });
            define(target, key, { value: f, writable: true, ...attributes });
        } else if (kind === CONSTANT) {
            if (found === undefined && !filled.test(cls.name))
                return;
            if (found?.get) {
                if (!constants.has(target))
                    constants.set(target, []);
                constants.get(target).push([key, found.get]);
            }
            define(target, key, { value: undefined, enumerable: true, configurable: false, writable: false });
        } else if (found?.get || found?.set) {
            const set = found.set === undefined || isNative(found.set) ? found.set
                : named(key, 1, function (value) {
                    found.set.call(this, native.convertValue(module, cls.name + "." + key, value));
                });
            define(target, key, { get: found.get, set, ...attributes });
        } else if (found === undefined && filled.test(cls.name)) {
            define(target, key, {
                get: named(key, 0, function () { return kept(this, "property getter", cls, key)[key]; }),
                set: kind !== GETSET ? undefined
                    : named(key, 1, function (value) {
                        kept(this, "property setter", cls, key)[key]
                            = native.convertValue(module, cls.name + "." + key, value);
                    }),
                ...attributes });
        }
    };

    // a class written in JavaScript takes its arguments like the others
    const checkedClass = (module, cls, least, most) => {
        const exported = new Proxy(cls, {
            construct(target, args, newTarget) {
                checkCount(least, most, args.length);
                return Reflect.construct(target, native.convert(module, cls.name + ".constructor", args),
                                         newTarget === exported ? cls : newTarget);
            },
            apply() {
                throw new TypeError("must be called with new");
            },
        });
        define(cls.prototype, "constructor", { value: exported, writable: true, configurable: true });
        return exported;
    };
    const replaced = [];

    for (const module of ["server", "ui"])
        for (const row of native.members(module)) {
            const dot = row[0].indexOf(".");
            const cls = native[module][row[0].slice(0, dot)];
            const member = row[0].slice(dot + 1);
            if (typeof cls !== "function")
                continue;
            if (member === "constructor") {
                if (!isNative(cls))
                    replaced.push([module, cls.name, checkedClass(module, cls, row[2], row[3])]);
                continue;
            }
            const isStatic = member.startsWith("static ");
            const key = isStatic ? member.slice(7) : member;
            if (!isStatic) {
                if (!shapes.has(cls.prototype))
                    shapes.set(cls.prototype, new Map());
                shapes.get(cls.prototype).set(key, row[1]);
            }
            shapeMember(module, cls, isStatic ? cls : cls.prototype, key, isStatic, row);
        }

    // the errors of @minecraft/common
    for (const [name, ...keys] of [["ArgumentOutOfBoundsError", "index", "maxValue", "minValue", "value"],
                                   ["ContainerSizeOutOfBoundsError", "maxValue"],
                                   ["InvalidArgumentError", "index", "type"],
                                   ["PropertyOutOfBoundsError", "maxValue", "minValue", "value"]]) {
        const cls = native.errors.classes[name];
        if (cls === undefined)
            continue;
        if (!shapes.has(cls.prototype))
            shapes.set(cls.prototype, new Map());
        for (const key of keys) {
            shapes.get(cls.prototype).set(key, 2);
            define(cls.prototype, key, {
                get: named(key, 0, function () { return kept(this, "property getter", cls, key)[key]; }),
                set: undefined, enumerable: true, configurable: true });
        }
    }

    const seal = (object) => {
        // without values too: an accessor then reads undefined
        let held = values.get(object);
        if (held === undefined)
            values.set(object, held = Object.create(null));
        for (const key of Object.keys(object)) {
            let kind;
            for (let p = Object.getPrototypeOf(object); p !== null && kind === undefined; p = Object.getPrototypeOf(p))
                kind = shapes.get(p)?.get(key);
            if (kind === undefined)
                continue;
            const value = object[key];
            if (kind === CONSTANT) {
                define(object, key, { value, enumerable: true, configurable: false, writable: false });
                continue;
            }
            held[key] = value;
            delete object[key];
        }
        return object;
    };

    const fixConstants = (object) => {
        for (let p = Object.getPrototypeOf(object); p !== null; p = Object.getPrototypeOf(p))
            for (const [key, get] of constants.get(p) ?? []) {
                let value;
                try {
                    value = get.call(object);
                } catch {
                    // not known yet: read when a script asks
                    define(object, key, { get: () => get.call(object), enumerable: true, configurable: false });
                    continue;
                }
                define(object, key, { value, enumerable: true, configurable: false, writable: false });
            }
    };

    const constantClasses = [];
    for (const module of ["server", "ui"])
        for (const name of Object.keys(native[module])) {
            const exported = native[module][name];
            if (typeof exported === "function") {
                define(exported, "length", { value: 0, configurable: true });
                for (let p = exported.prototype; p; p = Object.getPrototypeOf(p))
                    if (constants.has(p)) {
                        constantClasses.push(name);
                        break;
                    }
            } else if (exported !== null && typeof exported === "object") {
                fixConstants(exported);
                for (const held of [exported.afterEvents, exported.beforeEvents])
                    if (held !== undefined)
                        seal(held);
            }
        }
    native.errors.seal = seal;
    native.errors.fixConstants = fixConstants;
    return { seal, fixConstants, constantClasses, replaced };
})
)JS";

    const char *DATA = R"JS(
(function (native) {
    const token = Symbol();
    const guard = (key, name) => {
        if (key !== token)
            throw new ReferenceError("No constructor for native class '" + name + "'.");
    };
    const normalizeId = (id) => {
        const text = String(id);
        return text.includes(":") ? text : "minecraft:" + text;
    };

    const permutationCache = new Map();
    const permutationsOf = (id) => {
        if (!permutationCache.has(id)) {
            const list = native.permutations(id);
            permutationCache.set(id, list === undefined || list.length === 0 ? null : list);
        }
        return permutationCache.get(id);
    };

    // the states a block had before it was split or renamed: scripts still read and give them
    const legacyCache = new Map();
    const legacyOf = (id) => {
        if (!legacyCache.has(id))
            legacyCache.set(id, native.legacyStates(id) ?? null);
        return legacyCache.get(id);
    };
    // the states of a registered permutation are one object, shared by its copies
    const shownCache = new WeakMap();
    const shownStates = (id, states) => {
        const cached = shownCache.get(states);
        if (cached !== undefined)
            return cached;
        const legacy = legacyOf(id);
        if (legacy === null)
            return states;
        const shown = Object.assign({}, states, legacy.values);
        for (const name of Object.keys(legacy.states)) {
            const { by, map } = legacy.states[name];
            if (by !== undefined)
                shown[name] = map[states[by]];
        }
        shownCache.set(states, shown);
        return shown;
    };
    const known = native.knownStates();
    const splitBlocks = new Set(native.splitBlocks());

    // the values a state of the block takes
    const valuesOf = (id, name) => {
        const list = permutationsOf(id);
        if (!(name in list[0]))
            return known[name];
        return known[name] ?? list.map((states) => states[name]);
    };

    // gives the state a value the block takes: [block, states], the block changes with the old states of a family
    const giveState = (id, states, name, value) => {
        const old = name in states ? undefined : legacyOf(id)?.states[name];
        if (old === undefined)
            return [id, Object.assign({}, states, { [name]: value })];
        if (old.by !== undefined)
            return [id, Object.assign({}, states, { [old.by]: old.to[value] })];
        const split = old.blocks[value];
        const target = split ? "minecraft:" + split : id;
        const list = target === id ? null : permutationsOf(target);
        if (list === null)
            return [id, states];
        const carried = Object.assign({}, list[0]);
        for (const key of Object.keys(carried))
            if (key in states)
                carried[key] = states[key];
        return [target, carried];
    };

    const infoCache = new WeakMap();
    const infoOf = (id, states) => {
        let info = infoCache.get(states);
        if (info === undefined)
            infoCache.set(states, info = native.blockInfo(id, states));
        return info;
    };
    const water = (liquidType) => {
        if (liquidType !== "Water")
            throw new TypeError("Native type conversion failed.");
    };

    class BlockType {
        #id;
        constructor(key, id) {
            guard(key, "BlockType");
            this.#id = id;
            native.errors.fixConstants?.(this);
        }
        get id() {
            return this.#id;
        }
        get localizationKey() {
            return infoOf(this.#id, permutationsOf(this.#id)?.[0] ?? {}).localizationKey;
        }
    }

    class BlockPermutation {
        #type;
        #states;
        constructor(key, id, states) {
            guard(key, "BlockPermutation");
            // the registered type when there is one: permutation.type === BlockTypes.get(id)
            this.#type = allBlockTypes().get(id) || new BlockType(token, id);
            this.#states = states;
            native.errors.fixConstants?.(this);
        }

        get type() {
            return this.#type;
        }

        getAllStates() {
            return Object.assign({}, shownStates(this.#type.id, this.#states));
        }

        getState(name) {
            return shownStates(this.#type.id, this.#states)[name];
        }

        get localizationKey() {
            return infoOf(this.#type.id, this.#states).localizationKey;
        }

        getTags() {
            return infoOf(this.#type.id, this.#states).tags.slice();
        }

        hasTag(tag) {
            return infoOf(this.#type.id, this.#states).tags.includes(String(tag));
        }

        canContainLiquid(liquidType) {
            water(liquidType);
            return infoOf(this.#type.id, this.#states).canContainLiquid;
        }

        canBeDestroyedByLiquidSpread(liquidType) {
            water(liquidType);
            return infoOf(this.#type.id, this.#states).destroyedBySpread;
        }

        liquidSpreadCausesSpawn(liquidType) {
            water(liquidType);
            return infoOf(this.#type.id, this.#states).spawnsOnSpread;
        }

        isLiquidBlocking(liquidType) {
            water(liquidType);
            return infoOf(this.#type.id, this.#states).liquidBlocking;
        }

        getItemStack(amount) {
            return native.permutationItem(this.#type.id, this.#states, amount === undefined ? 1 : amount);
        }

        withState(name, value) {
            const id = this.#type.id;
            const current = shownStates(id, this.#states)[name];
            let values = current === undefined ? [] : valuesOf(id, name);
            if (!values.includes(value)) {
                // a wrong number is refused, anything else gives the first value
                if (current === undefined || (typeof current === "number" && typeof value === "number"))
                    throw new Error("Failed to set property '" + name + "' on block '" + id + "'.");
                value = values[0];
            }
            return permutationOf(...giveState(id, this.#states, name, value));
        }

        matches(id, states) {
            if (normalizeId(id) !== this.#type.id)
                return false;
            if (states) {
                const shown = shownStates(this.#type.id, this.#states);
                for (const key of Object.keys(states)) {
                    if (isDropped(this.#type.id, key, states[key], shown))
                        continue;
                    if (shown[key] !== states[key])
                        return false;
                }
            }
            return true;
        }

        static resolve(id, states) {
            let blockId = native.blockType(id);
            const list = permutationsOf(blockId);
            const names = states ? Object.keys(states) : [];
            const refused = () => new Error("Failed to resolve block \"" + id + "\"" + (names.length === 0 ? "."
                : " with properties: " + JSON.stringify(states) + "\n"));
            if (list === null)
                throw refused();

            const shown = shownStates(blockId, list[0]);
            let wanted = list[0];
            for (const key of names) {
                if (isDropped(blockId, key, states[key], shown))
                    continue;
                if (!(key in shown))
                    throw refused();
                let value = states[key];
                if (typeof shown[key] === "boolean" && typeof value === "number")
                    value = value !== 0;
                if (valuesOf(blockId, key).includes(value))
                    [blockId, wanted] = giveState(blockId, wanted, key, value);
            }
            return permutationOf(blockId, wanted);
        }
    }

    // blocks of before the splits let go of a state no block ever had
    const isDropped = (id, name, value, shown) =>
        splitBlocks.has(id) && !(name in shown) && !(known[name] ?? []).includes(value)
        && !(typeof value === "number" && name in known && typeof known[name][0] !== "string");

    // the registered permutation with these states, the first one when there is none
    const permutationOf = (id, wanted) => {
        const list = permutationsOf(id);
        const found = list.find((candidate) => {
            for (const key of Object.keys(wanted))
                if (candidate[key] !== wanted[key])
                    return false;
            return true;
        });
        return new BlockPermutation(token, id, found ?? list[0]);
    };

    let blockTypes = null;
    const allBlockTypes = () => {
        if (blockTypes === null) {
            blockTypes = new Map();
            for (const name of native.blockNames())
                blockTypes.set(name, new BlockType(token, name));
        }
        return blockTypes;
    };

    class BlockTypes {
        constructor(key) {
            guard(key, "BlockTypes");
        }
        static get(id) {
            return allBlockTypes().get(native.blockType(id));
        }
        static getAll() {
            return Array.from(allBlockTypes().values());
        }
    }

    const compareStateValues = (left, right) => {
        if (typeof left === typeof right && typeof left !== "string")
            return Number(left) - Number(right);
        return 0;
    };

    class BlockStateType {
        #id;
        #validValues;
        constructor(key, id, validValues) {
            guard(key, "BlockStateType");
            this.#id = id;
            this.#validValues = validValues;
            native.errors.fixConstants?.(this);
        }
        get id() {
            return this.#id;
        }
        get validValues() {
            return this.#validValues.slice();
        }
    }

    let blockStates = null;
    const allBlockStates = () => {
        if (blockStates === null) {
            const values = new Map(Object.entries(known));
            for (const name of native.blockNames()) {
                if (name.startsWith("minecraft:"))
                    continue;
                for (const states of permutationsOf(name) || []) {
                    for (const key of Object.keys(states)) {
                        if (!values.has(key))
                            values.set(key, []);
                        const taken = values.get(key);
                        if (!taken.includes(states[key]))
                            taken.push(states[key]);
                    }
                }
            }
            blockStates = new Map();
            for (const [key, taken] of values)
                blockStates.set(key, new BlockStateType(token, key,
                    key in known ? taken : taken.slice().sort(compareStateValues)));
        }
        return blockStates;
    };

    class BlockStates {
        constructor(key) {
            guard(key, "BlockStates");
        }
        static get(name) {
            return allBlockStates().get(String(name));
        }
        static getAll() {
            return Array.from(allBlockStates().values());
        }
    }

    class ItemType {
        #id;
        constructor(key, id) {
            guard(key, "ItemType");
            this.#id = id;
            native.errors.fixConstants?.(this);
        }
        get id() {
            return this.#id;
        }
        get localizationKey() {
            return native.itemLocalizationKey(this.#id);
        }
    }
    if (!native.has("ItemType.localizationKey"))
        delete ItemType.prototype.localizationKey;

    let itemTypes = null;
    const allItemTypes = () => {
        if (itemTypes === null) {
            itemTypes = new Map();
            for (const name of native.itemTypeNames())
                itemTypes.set(name, new ItemType(token, name));
        }
        return itemTypes;
    };

    class ItemTypes {
        constructor(key) {
            guard(key, "ItemTypes");
        }
        static get(id) {
            return allItemTypes().get(native.itemType(id));
        }
        static getAll() {
            return Array.from(allItemTypes().values());
        }
    }

    // a job runs its generator on a tick budget, the way the game shares the frame between jobs
    const installJobs = (system) => {
        const JOB_BUDGET_MS = 5;
        const jobs = new Map();
        let nextJobId = 1;

        const finish = (jobId) => {
            const runId = jobs.get(jobId);
            if (runId !== undefined) {
                system.clearRun(runId);
                jobs.delete(jobId);
            }
        };

        Object.defineProperty(Object.getPrototypeOf(system), "runJob", {
            configurable: true, writable: true,
            value: (generator) => {
                const jobId = nextJobId++;
                const runId = system.runInterval(() => {
                    const deadline = Date.now() + JOB_BUDGET_MS;
                    try {
                        do {
                            if (generator.next().done) {
                                finish(jobId);
                                return;
                            }
                        } while (Date.now() < deadline);
                    } catch (error) {
                        finish(jobId);
                        throw error;
                    }
                }, 1);
                jobs.set(jobId, runId);
                return jobId;
            }
        });
        Object.defineProperty(Object.getPrototypeOf(system), "clearJob", {
            configurable: true, writable: true, value: finish });
    };

    return { BlockPermutation, BlockType, BlockTypes, BlockStateType, BlockStates, ItemType, ItemTypes, installJobs };
})
)JS";

    const char *VOLUMES = R"JS(
(function (native) {
    const token = Symbol();
    const guard = (key, name) => {
        if (key !== token)
            throw new ReferenceError("No constructor for native class '" + name + "'.");
    };
    const vector = (value) => {
        if (value === null || typeof value !== "object")
            throw new TypeError("Native type conversion failed.");
        const x = Number(value.x), y = Number(value.y), z = Number(value.z);
        if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z))
            throw new TypeError("Native type conversion failed.");
        return { z: Math.floor(z), y: Math.floor(y), x: Math.floor(x) };
    };

    class BlockLocationIterator {
        #next;
        constructor(key, next) {
            guard(key, "BlockLocationIterator");
            this.#next = next;
        }
        [Symbol.iterator]() {
            return this;
        }
        next() {
            const value = this.#next();
            return value === undefined ? { done: true, value: undefined } : { done: false, value };
        }
    }

    // the subclasses fill these in: the methods themselves belong to BlockVolumeBase, as the typings declare
    const MIN = Symbol(), MAX = Symbol(), INSIDE = Symbol(), MOVE = Symbol(), ITERATE = Symbol(), CAPACITY = Symbol(), EACH = Symbol();

    class BlockVolumeBase {
        constructor(key) {
            guard(key, "BlockVolumeBase");
        }
        getBlockLocationIterator() {
            return this[ITERATE]();
        }
        getCapacity() {
            if (this[CAPACITY] !== undefined)
                return this[CAPACITY]();
            const span = this.getSpan();
            return span.x * span.y * span.z;
        }
        getMax() {
            return this[MAX]();
        }
        getMin() {
            return this[MIN]();
        }
        isInside(location) {
            return this[INSIDE](location);
        }
        translate(delta) {
            this[MOVE](delta);
        }
        getSpan() {
            const min = this.getMin(), max = this.getMax();
            return { z: max.z - min.z + 1, y: max.y - min.y + 1, x: max.x - min.x + 1 };
        }
        // the volume's own bounds, refused while it holds no location
        getBoundingBox() {
            if (this[CAPACITY] !== undefined && this[CAPACITY]() === 0)
                throw native.error("Error", "Cannot get bounding box of empty block volume.");
            const min = this[MIN](), max = this[MAX]();
            return { min: { z: min.z, y: min.y, x: min.x }, max: { z: max.z, y: max.y, x: max.x } };
        }
        // a bounded min-heap over (key, x, y, z) as floats; a location replaces
        // the least kept one only on a strictly larger key, then all come out from the largest
        #nearest(count, location, sign) {
            const n = Math.max(0, count);
            if (n === 0)
                throw native.error("ArgumentOutOfBoundsError",
                    "Unsupported or out of bounds value passed to function argument [0]: count, Value: 0, "
                    + "Argument bounds: [1, 4294967295.00]", { minValue: 1, maxValue: 4294967295, value: 0 });
            const at = { x: Math.fround(Number(location.x)), y: Math.fround(Number(location.y)),
                         z: Math.fround(Number(location.z)) };
            const f = Math.fround;
            const less = (a, b) => a[0] !== b[0] ? a[0] < b[0] : a[1] !== b[1] ? a[1] < b[1]
                : a[2] !== b[2] ? a[2] < b[2] : a[3] < b[3];
            const kept = [];
            this[EACH]((p) => {
                const dx = f(p.x - at.x), dy = f(p.y - at.y), dz = f(p.z - at.z);
                const d = f(f(dz * dz) + f(f(dy * dy) + f(dx * dx)));
                const entry = [sign < 0 ? -d : d, p.x, p.y, p.z];
                if (kept.length < n) {
                    kept.push(entry);
                    return;
                }
                let least = 0;
                for (let i = 1; i < kept.length; ++i)
                    if (less(kept[i], kept[least]))
                        least = i;
                if (entry[0] > kept[least][0])
                    kept[least] = entry;
            });
            return kept.sort((a, b) => (less(a, b) ? 1 : less(b, a) ? -1 : 0)).map((e) => ({ z: e[3], y: e[2], x: e[1] }));
        }
        [EACH](visit) {
            for (const location of this.getBlockLocationIterator())
                visit(location);
        }
        getClosest(count, location) {
            return this.#nearest(count, location, -1);
        }
        getFarthest(count, location) {
            return this.#nearest(count, location, 1);
        }
    }

    class BlockVolume extends BlockVolumeBase {
        #from;
        #to;
        constructor(from, to) {
            super(token);
            this.#from = vector(from);
            this.#to = vector(to);
        }
        get from() {
            return this.#from;
        }
        set from(value) {
            this.#from = vector(value);
        }
        get to() {
            return this.#to;
        }
        set to(value) {
            this.#to = vector(value);
        }
        [MIN]() {
            const a = vector(this.from), b = vector(this.to);
            return { x: Math.min(a.x, b.x), y: Math.min(a.y, b.y), z: Math.min(a.z, b.z) };
        }
        [MAX]() {
            const a = vector(this.from), b = vector(this.to);
            return { x: Math.max(a.x, b.x), y: Math.max(a.y, b.y), z: Math.max(a.z, b.z) };
        }
        [INSIDE](location) {
            const at = vector(location), min = this.getMin(), max = this.getMax();
            return at.x >= min.x && at.x <= max.x && at.y >= min.y && at.y <= max.y && at.z >= min.z && at.z <= max.z;
        }
        [MOVE](delta) {
            const d = vector(delta), a = vector(this.from), b = vector(this.to);
            this.from = { z: a.z + d.z, y: a.y + d.y, x: a.x + d.x };
            this.to = { z: b.z + d.z, y: b.y + d.y, x: b.x + d.x };
        }
        doesLocationTouchFaces(pos) {
            const at = vector(pos), min = this.getMin(), max = this.getMax();
            return this.isInside(at) && (at.x === min.x || at.x === max.x || at.y === min.y || at.y === max.y
                || at.z === min.z || at.z === max.z);
        }
        // within one block of this volume, apart on one axis at most; from inside, on a face
        doesVolumeTouchFaces(other) {
            const lo = this.getMin(), hi = this.getMax(), mn = other.getMin(), mx = other.getMax();
            let apart = 0, inside = true, onFace = false;
            for (const k of ["x", "y", "z"]) {
                if (mx[k] < lo[k] - 1 || mn[k] > hi[k] + 1)
                    return false;
                if (mx[k] < lo[k] || mn[k] > hi[k])
                    ++apart;
                if (mn[k] < lo[k] || mx[k] > hi[k])
                    inside = false;
                if (mn[k] === lo[k] || mx[k] === hi[k])
                    onFace = true;
            }
            return inside ? onFace : apart <= 1;
        }
        // other inside this one is Contains
        intersects(other) {
            const a = this.getMin(), b = this.getMax(), c = other.getMin(), d = other.getMax();
            if (c.x > b.x || d.x < a.x || c.y > b.y || d.y < a.y || c.z > b.z || d.z < a.z)
                return 0;
            if (c.x >= a.x && d.x <= b.x && c.y >= a.y && d.y <= b.y && c.z >= a.z && d.z <= b.z)
                return 1;
            return 2;
        }
        // forEach runs x, then z, then y innermost
        [EACH](visit) {
            const min = this.getMin(), max = this.getMax();
            for (let x = min.x; x <= max.x; ++x)
                for (let z = min.z; z <= max.z; ++z)
                    for (let y = min.y; y <= max.y; ++y)
                        visit({ x, y, z });
        }
        // x, then z, then y outermost
        [ITERATE]() {
            const min = this.getMin(), max = this.getMax();
            let x = min.x, y = min.y, z = min.z;
            return new BlockLocationIterator(token, () => {
                if (y > max.y)
                    return undefined;
                const value = { x, y, z };
                if (++x > max.x) {
                    x = min.x;
                    if (++z > max.z) {
                        z = min.z;
                        ++y;
                    }
                }
                return value;
            });
        }
    }

    const keyOf = (v) => v.x + "," + v.y + "," + v.z;

    class ListBlockVolume extends BlockVolumeBase {
        #locations = new Map();
        constructor(locations) {
            super(token);
            this.add(locations);
        }
        add(locations) {
            for (const location of locations) {
                const v = vector(location);
                this.#locations.set(keyOf(v), v);
            }
        }
        remove(locations) {
            for (const location of locations)
                this.#locations.delete(keyOf(vector(location)));
        }
        [CAPACITY]() {
            return this.#locations.size;
        }
        [MIN]() {
            const all = Array.from(this.#locations.values());
            if (all.length === 0)
                return { z: 0, y: 0, x: 0 };
            return { x: Math.min(...all.map((v) => v.x)), y: Math.min(...all.map((v) => v.y)),
                     z: Math.min(...all.map((v) => v.z)) };
        }
        [MAX]() {
            const all = Array.from(this.#locations.values());
            if (all.length === 0)
                return { z: 0, y: 0, x: 0 };
            return { x: Math.max(...all.map((v) => v.x)), y: Math.max(...all.map((v) => v.y)),
                     z: Math.max(...all.map((v) => v.z)) };
        }
        [INSIDE](location) {
            return this.#locations.has(keyOf(vector(location)));
        }
        [MOVE](delta) {
            const d = vector(delta);
            const moved = new Map();
            for (const v of this.#locations.values()) {
                const next = { z: v.z + d.z, y: v.y + d.y, x: v.x + d.x };
                moved.set(keyOf(next), next);
            }
            this.#locations = moved;
        }
        [ITERATE]() {
            const values = Array.from(this.#locations.values()).map((v) => ({ z: v.z, y: v.y, x: v.x }));
            let index = 0;
            return new BlockLocationIterator(token, () => (index < values.length ? values[index++] : undefined));
        }
    }

    for (const cls of [BlockVolumeBase, BlockVolume, ListBlockVolume, BlockLocationIterator]) {
        for (const key of Object.getOwnPropertyNames(cls.prototype)) {
            if (key !== "constructor" && !native.has(cls.name + "." + key))
                delete cls.prototype[key];
        }
    }
    return { BlockVolumeBase, BlockVolume, ListBlockVolume, BlockLocationIterator };
})
)JS";

    const char *UI = R"JS(
(function (native) {
    const ft = (v) => (v !== null && typeof v === "object") ? (v.rawtext ? v : { rawtext: [v] }) : String(v);
    const token = Symbol();
    const sealed = (name) => {
        throw new ReferenceError("No constructor for native class '" + name + "'.");
    };
    const field = (target, key, value) => Object.defineProperty(target, key, { value, enumerable: true, configurable: true });
    const REJECT_MESSAGES = {
        ServerShutdown: "Server is shutting down.",
        PlayerQuit: "Player quit before responding.",
        MalformedResponse: "Response from the client was malformed.",
    };
    const reject = (reason) => native.errors.make("FormRejectError", REJECT_MESSAGES[reason], { reason });

    class FormResponse {
        constructor(key, canceled, reason) {
            if (key !== token) sealed(new.target === undefined ? "FormResponse" : new.target.name);
            // 1.0.0 responses carry neither
            if (native.has("FormResponse.canceled")) field(this, "canceled", canceled);
            if (reason !== undefined && native.has("FormResponse.cancelationReason")) field(this, "cancelationReason", reason);
            native.errors.seal?.(this);
        }
    }
    class ActionFormResponse extends FormResponse {
        constructor(key, canceled, reason, selection) {
            super(key, canceled, reason);
            if (selection !== undefined) field(this, "selection", selection);
            native.errors.seal?.(this);
        }
    }
    class MessageFormResponse extends FormResponse {
        constructor(key, canceled, reason, selection) {
            super(key, canceled, reason);
            if (selection !== undefined) field(this, "selection", selection);
            native.errors.seal?.(this);
        }
    }
    class ModalFormResponse extends FormResponse {
        constructor(key, canceled, reason, formValues) {
            super(key, canceled, reason);
            if (formValues !== undefined) field(this, "formValues", formValues);
            native.errors.seal?.(this);
        }
    }

    // UserClosed and UserBusy cancel; a player leaving or the server stopping rejects
    const settle = async (player, data, Response, read) => {
        const r = await native.showForm(player, JSON.stringify(data));
        if (r.status === "UserClosed" || r.status === "UserBusy")
            return new Response(token, true, r.status);
        if (r.status !== "Answered")
            throw reject(r.status);
        const value = read(r.value);
        if (value === undefined)
            throw reject("MalformedResponse");
        return new Response(token, false, undefined, value);
    };

    // 26.60 action forms list buttons and text in one elements array
    class ActionFormData {
        #data = { type: "form", title: "", content: "", elements: [] };
        title(text) {
            this.#data.title = ft(text);
            return this;
        }
        body(text) {
            this.#data.content = ft(text);
            return this;
        }
        button(text, icon) {
            const entry = { type: "button", text: ft(text) };
            if (icon !== undefined) entry.image = { type: "path", data: String(icon) };
            this.#data.elements.push(entry);
            return this;
        }
        header(text) {
            this.#data.elements.push({ type: "header", text: ft(text) });
            return this;
        }
        label(text) {
            this.#data.elements.push({ type: "label", text: ft(text) });
            return this;
        }
        divider() {
            this.#data.elements.push({ type: "divider", text: "" });
            return this;
        }
        show(player) {
            // any integer, taken as the client sends it
            return settle(player, this.#data, ActionFormResponse, (v) => Number.isInteger(v) ? v : undefined);
        }
    }

    class MessageFormData {
        #data = { type: "modal", title: "", content: "", button1: "", button2: "" };
        title(text) {
            this.#data.title = ft(text);
            return this;
        }
        body(text) {
            this.#data.content = ft(text);
            return this;
        }
        button1(text) {
            this.#data.button1 = ft(text);
            return this;
        }
        button2(text) {
            this.#data.button2 = ft(text);
            return this;
        }
        show(player) {
            return settle(player, this.#data, MessageFormResponse, (v) => {
                if (typeof v === "boolean") return v ? 0 : 1;
                return v === 0 || v === 1 ? v : undefined;
            });
        }
    }

    // an options interface takes only an object; undefined and null mean none
    const optionBag = (value) => {
        if (value === undefined || value === null) return {};
        if (typeof value === "object" || typeof value === "function") return value;
        throw new TypeError("Native optional type conversion failed.");
    };
    // 1.x: positional defaults; 2.0.0 moved them into options and added label
    const legacy = !native.has("ModalFormData.label");
    const tooltip = (entry, source) => {
        if (source.tooltip !== undefined) entry.tooltip = ft(source.tooltip);
        return entry;
    };

    class ModalFormData {
        #data = { type: "custom_form", title: "", content: [] };
        title(text) {
            this.#data.title = ft(text);
            return this;
        }
        textField(label, placeholder, textFieldOptions) {
            // 1.x takes the default text itself, a raw message included
            const o = legacy ? { defaultValue: textFieldOptions } : optionBag(textFieldOptions);
            const def = o.defaultValue === undefined ? "" : (typeof o.defaultValue === "object" ? ft(o.defaultValue) : String(o.defaultValue));
            this.#data.content.push(tooltip({ type: "input", text: ft(label), placeholder: placeholder === undefined ? "" : ft(placeholder), default: def }, o));
            return this;
        }
        toggle(label, toggleOptions) {
            const o = legacy ? { defaultValue: toggleOptions } : optionBag(toggleOptions);
            this.#data.content.push(tooltip({ type: "toggle", text: ft(label), default: o.defaultValue === true }, o));
            return this;
        }
        slider(label, min, max, sliderOptions, defaultValue) {
            const o = legacy ? { valueStep: sliderOptions, defaultValue } : optionBag(sliderOptions);
            const step = o.valueStep === undefined ? 1 : Number(o.valueStep);
            const def = o.defaultValue === undefined ? Number(min) : Number(o.defaultValue);
            this.#data.content.push(tooltip({ type: "slider", text: ft(label), min: Number(min), max: Number(max), step, default: def }, o));
            return this;
        }
        dropdown(label, items, dropdownOptions) {
            const o = legacy ? { defaultValueIndex: dropdownOptions } : optionBag(dropdownOptions);
            const def = o.defaultValueIndex === undefined ? 0 : Number(o.defaultValueIndex);
            this.#data.content.push(tooltip({ type: "dropdown", text: ft(label), options: items.map(ft), default: def }, o));
            return this;
        }
        label(text) {
            this.#data.content.push({ type: "label", text: ft(text) });
            return this;
        }
        header(text) {
            this.#data.content.push({ type: "header", text: ft(text) });
            return this;
        }
        divider() {
            this.#data.content.push({ type: "divider", text: "" });
            return this;
        }
        submitButton(text) {
            this.#data.submit = ft(text);
            return this;
        }
        show(player) {
            // each value is a bool, a number kept as a float, a string or null; anything else rejects the response
            return settle(player, this.#data, ModalFormResponse, (v) => {
                if (!Array.isArray(v)) return undefined;
                const values = [];
                for (const x of v) {
                    if (x === null) values.push(undefined);
                    else if (typeof x === "number") values.push(Math.fround(x));
                    else if (typeof x === "boolean" || typeof x === "string") values.push(x);
                    else return undefined;
                }
                return values;
            });
        }
    }

    // DDUI: the screen binds to custom_form_data_{id} or message_box_data_{id} in the minecraft store
    const conversion = () => new TypeError("Native type conversion failed.");
    const invalidPlayer = (player, member) => {
        const fields = { type: "minecraft:player" };
        try {
            fields.id = player.id;
        } catch (error) {
            fields.id = "";
        }
        return native.errors.make("InvalidEntityError",
            "Failed to call function '" + member + "' due to Entity being invalid (has the Entity been removed?).", fields);
    };
    const visibility = (formId, reason) => native.errors.make("FormVisibilityError", reason === "AlreadyShowing"
        ? "'" + formId + "' is already showing." : "'" + formId + "' cannot be closed because it is not showing.",
    { formId, reason });

    const observed = new WeakMap();
    const isObservable = (value, cls) => value instanceof cls && observed.has(value);
    // a client write skips the form it came from: the client already shows it
    const publish = (observable, data, source) => {
        const state = observed.get(observable);
        state.data = data;
        for (const callback of state.callbacks.slice()) {
            try {
                callback(data);
            } catch (error) {
                native.reportObservableError(error);
            }
        }
        // a copy: a resync re-registers its owner while this loop runs
        for (const owner of [...state.owners])
            if (owner !== source) owner();
    };
    const makeObservable = (name, check) => {
        const cls = class {
            constructor(data, options) {
                if (!check(data)) throw conversion();
                const writable = optionBag(options).clientWritable === true;
                observed.set(this, { data, writable, callbacks: [], owners: new Set() });
            }
            getData() {
                return observed.get(this).data;
            }
            setData(data) {
                if (!check(data)) throw conversion();
                publish(this, data, undefined);
            }
            subscribe(callback) {
                if (typeof callback !== "function") throw conversion();
                observed.get(this).callbacks.push(callback);
                return callback;
            }
            unsubscribe(callback) {
                const callbacks = observed.get(this).callbacks;
                const index = callbacks.indexOf(callback);
                if (index < 0) return false;
                callbacks.splice(index, 1);
                return true;
            }
        };
        Object.defineProperty(cls, "name", { value: name });
        return cls;
    };
    const isRawMessage = (value) => value !== null && typeof value === "object" && !Array.isArray(value);
    const ObservableBoolean = makeObservable("ObservableBoolean", (v) => typeof v === "boolean");
    const ObservableNumber = makeObservable("ObservableNumber", (v) => typeof v === "number");
    const ObservableUIRawMessage = makeObservable("ObservableUIRawMessage", isRawMessage);
    const ObservableStringBase = makeObservable("ObservableString", (v) => typeof v === "string");
    class ObservableString extends ObservableStringBase {
        // DDUITextFiltering.cpp: the text as it is now, filtered for that player
        getFilteredText(player) {
            const filtered = native.filterText(player, observed.get(this).data);
            if (filtered === undefined) throw invalidPlayer(player, "getFilteredText");
            return filtered;
        }
    }

    // the values a builder reads, and the observables it watches while the form shows
    class Reader {
        constructor() {
            this.watched = new Set();
        }
        read(value) {
            this.watched.add(value);
            return observed.get(value).data;
        }
        text(value) {
            if (isObservable(value, ObservableString) || isObservable(value, ObservableUIRawMessage))
                return this.read(value);
            if (typeof value === "string" || isRawMessage(value)) return value;
            throw conversion();
        }
        flag(value, fallback) {
            if (value === undefined) return fallback;
            if (isObservable(value, ObservableBoolean)) return this.read(value);
            if (typeof value === "boolean") return value;
            throw conversion();
        }
        number(value) {
            if (isObservable(value, ObservableNumber)) return this.read(value);
            if (typeof value === "number") return value;
            throw conversion();
        }
        string(value) {
            if (isObservable(value, ObservableString)) return this.read(value);
            if (typeof value === "string") return value;
            throw conversion();
        }
    }
    // a nested options bag (ButtonData.options) is read as given
    const optionsOf = (options) => (options === undefined || options === null) ? {} : options;
    // lists are objects keyed by decimal index with a length, as the game writes the layout
    const list = (entries) => {
        const out = { length: BigInt(entries.length) };
        entries.forEach((entry, index) => {
            out[String(index)] = entry;
        });
        return out;
    };
    const optional = (entry, key, value) => {
        if (value !== undefined) entry[key] = value;
        return entry;
    };
    const imageOf = (reader, entry, details) => {
        if (details === undefined) return entry;
        optional(entry, "image_src", reader.string(details.imageSrc));
        return optional(entry, "image_pack_id", reader.string(details.imagePackId));
    };
    const tooltipOf = (reader, entry, tooltip) => tooltip === undefined ? entry : optional(entry, "tooltip", reader.text(tooltip));
    const descriptionOf = (reader, entry, description) =>
        description === undefined ? entry : optional(entry, "description", reader.text(description));
    // a button in the layout or a row
    const layoutButton = (reader, label, options) => {
        const o = optionsOf(options);
        const entry = { button_visible: true, label: reader.text(label), onClick: 0, visible: reader.flag(o.visible, true),
            disabled: reader.flag(o.disabled, false) };
        tooltipOf(reader, entry, o.tooltip);
        return imageOf(reader, entry, o.imageDetails);
    };
    const writableObservable = (value, cls, name) => {
        if (!isObservable(value, cls)) throw conversion();
        if (!observed.get(value).writable)
            throw native.errors.make("InvalidObservableError", "Expect '" + name + "' observable to be client writable.");
    };

    const CLOSE_REASONS = {
        ProgrammaticClose: "ServerClosed",
        ProgrammaticCloseAll: "ServerClosed",
        ClientCanceled: "ClientClosed",
        UserBusy: "UserBusy",
    };

    // the show, close and visibility rules both screens share
    class Screen {
        #player;
        #screenId;
        #propertyPrefix;
        #build;
        #id = 0;
        #showing = false;
        #handlers = new Map();
        #watched = new Set();
        #resync = () => this.#push();
        constructor(player, screenId, propertyPrefix, build) {
            this.#player = player;
            this.#screenId = screenId;
            this.#propertyPrefix = propertyPrefix;
            this.#build = build;
        }
        guard() {
            if (this.#showing)
                throw native.errors.make("InvalidFormModificationError",
                    "'" + this.#screenId + "' cannot be modified because it is already showing.", { formId: this.#screenId });
        }
        showing() {
            return this.#showing;
        }
        #render() {
            const reader = new Reader();
            const handlers = new Map();
            const writable = [];
            const value = this.#build(reader, (path, handler) => {
                writable.push(path);
                handlers.set(path, handler);
            });
            for (const observable of this.#watched)
                observed.get(observable).owners.delete(this.#resync);
            this.#watched = reader.watched;
            for (const observable of this.#watched)
                observed.get(observable).owners.add(this.#resync);
            this.#handlers = handlers;
            return { value, writable };
        }
        #push() {
            if (!this.#showing) return;
            const rendered = this.#render();
            native.updateScreen(this.#player, this.#id, rendered.value, rendered.writable);
        }
        #release() {
            this.#showing = false;
            for (const observable of this.#watched)
                observed.get(observable).owners.delete(this.#resync);
            this.#watched = new Set();
        }
        // settle maps the native outcome: reason for a close, or undefined after a rejection
        show(settle) {
            if (!native.isPlayer(this.#player)) throw invalidPlayer(this.#player, "show");
            if (this.#showing) throw visibility(this.#screenId, "AlreadyShowing");
            const rendered = this.#render();
            this.#showing = true;
            return new Promise((resolve, reject) => {
                const onWrite = (path, value) => {
                    const handler = this.#handlers.get(path);
                    if (handler !== undefined) handler(value, this.#resync);
                };
                const onClose = (outcome) => {
                    this.#release();
                    if (outcome === "InvalidForm")
                        reject(native.errors.make("InvalidFormError", "'" + this.#screenId + "' is not valid and could not be shown.",
                            { formId: this.#screenId }));
                    else if (outcome === "PlayerLeft")
                        reject(native.errors.make("PlayerLeftError", "'" + this.#screenId + "' was rejected because the player left.",
                            { formId: this.#screenId }));
                    else
                        resolve(settle(CLOSE_REASONS[outcome]));
                };
                this.#id = native.showScreen(this.#player, this.#screenId, this.#propertyPrefix, rendered.value,
                    rendered.writable, onWrite, onClose);
                if (this.#id === 0) onClose("PlayerLeft");
            });
        }
        close() {
            if (!native.isPlayer(this.#player)) throw invalidPlayer(this.#player, "close");
            if (!this.#showing) throw visibility(this.#screenId, "NotShowing");
            native.closeScreen(this.#player, this.#id);
        }
    }
    const action = (callback) => (value, source) => callback();
    const binding = (observable) => (value, source) => publish(observable, value, source);

    class CustomForm {
        #screen;
        #title;
        #elements = [];
        #closeButton = false;
        #topCloseButton;
        constructor(player, title, options) {
            if (!native.isPlayer(player)) throw invalidPlayer(player, "constructor");
            if (typeof title !== "string" && !isRawMessage(title)) throw conversion();
            this.#topCloseButton = optionBag(options).topCloseButtonVisible;
            this.#title = title;
            this.#screen = new Screen(player, "minecraft:custom_form", "custom_form_data_", (reader, writable) => {
                const layout = this.#elements.map((build, index) => build(reader, "layout[" + index + "]", writable));
                writable("closeButton.onClick", () => {});
                // 26.70 forms name their style; the corner close button shows unless the options hide it
                return {
                    title: reader.text(this.#title),
                    style_id: "modalForm",
                    top_close_button_visible: reader.flag(this.#topCloseButton, true),
                    layout: list(layout),
                    closeButton: { button_visible: true, label: "Close", onClick: 0, visible: this.#closeButton },
                };
            });
        }
        #add(build) {
            this.#elements.push(build);
            return this;
        }
        button(label, onClick, options) {
            this.#screen.guard();
            if (typeof onClick !== "function") throw conversion();
            optionBag(options);
            return this.#add((reader, path, writable) => {
                writable(path + ".onClick", action(onClick));
                return layoutButton(reader, label, options);
            });
        }
        close() {
            this.#screen.close();
        }
        closeButton() {
            this.#screen.guard();
            this.#closeButton = true;
            return this;
        }
        divider(options) {
            this.#screen.guard();
            const o = optionBag(options);
            return this.#add((reader) => ({ divider_visible: true, visible: reader.flag(o.visible, true) }));
        }
        dropdown(label, value, items, options) {
            this.#screen.guard();
            writableObservable(value, ObservableNumber, "dropdown value");
            if (!Array.isArray(items)) throw conversion();
            const o = optionBag(options);
            return this.#add((reader, path, writable) => {
                writable(path + ".value", binding(value));
                const entry = { dropdown_visible: true, label: reader.text(label), value: reader.read(value),
                    items: list(items.map((item) => descriptionOf(reader,
                        { label: reader.text(item.label), value: Number(item.value) }, item.description))),
                    visible: reader.flag(o.visible, true), disabled: reader.flag(o.disabled, false) };
                descriptionOf(reader, entry, o.description);
                return tooltipOf(reader, entry, o.tooltip);
            });
        }
        header(text, options) {
            this.#screen.guard();
            const o = optionBag(options);
            return this.#add((reader) =>
                tooltipOf(reader, { header_visible: true, text: reader.text(text), visible: reader.flag(o.visible, true) }, o.tooltip));
        }
        image(src, pack, options) {
            this.#screen.guard();
            const o = optionBag(options);
            if (o.onClick !== undefined && typeof o.onClick !== "function") throw conversion();
            return this.#add((reader, path, writable) => {
                const entry = { image_visible: true, image_src: reader.string(src), image_pack: reader.string(pack),
                    image_clickable: o.onClick !== undefined, image_onClick: 0, visible: reader.flag(o.visible, true) };
                if (o.onClick !== undefined) writable(path + ".image_onClick", action(o.onClick));
                if (o.width !== undefined) entry.image_width = reader.number(o.width);
                return o.tooltip === undefined ? entry : optional(entry, "image_tooltip", reader.text(o.tooltip));
            });
        }
        isShowing() {
            return this.#screen.showing();
        }
        label(text, options) {
            this.#screen.guard();
            const o = optionBag(options);
            return this.#add((reader) =>
                tooltipOf(reader, { label_visible: true, text: reader.text(text), visible: reader.flag(o.visible, true) }, o.tooltip));
        }
        multiButtonRow(buttons, options) {
            this.#screen.guard();
            if (!Array.isArray(buttons)) throw conversion();
            for (const button of buttons)
                if (button === null || typeof button !== "object" || typeof button.onClick !== "function") throw conversion();
            const o = optionBag(options);
            return this.#add((reader, path, writable) => {
                const row = buttons.map((button, index) => {
                    writable(path + ".layout[" + index + "].onClick", action(button.onClick));
                    return layoutButton(reader, button.label, button.options);
                });
                return { row_visible: true, visible: reader.flag(o.visible, true), layout: list(row) };
            });
        }
        show() {
            return this.#screen.show((reason) => reason);
        }
        slider(label, value, min, max, options) {
            this.#screen.guard();
            writableObservable(value, ObservableNumber, "slider value");
            const o = optionBag(options);
            return this.#add((reader, path, writable) => {
                writable(path + ".value", binding(value));
                const entry = { slider_visible: true, label: reader.text(label), value: reader.read(value),
                    minValue: reader.number(min), maxValue: reader.number(max), visible: reader.flag(o.visible, true),
                    disabled: reader.flag(o.disabled, false) };
                if (o.step !== undefined) entry.step = reader.number(o.step);
                if (o.fixedFormatDigits !== undefined) entry.fixedFormatDigits = reader.number(o.fixedFormatDigits);
                descriptionOf(reader, entry, o.description);
                return tooltipOf(reader, entry, o.tooltip);
            });
        }
        spacer(options) {
            this.#screen.guard();
            const o = optionBag(options);
            return this.#add((reader) => ({ spacer_visible: true, visible: reader.flag(o.visible, true) }));
        }
        textField(label, text, options) {
            this.#screen.guard();
            writableObservable(text, ObservableString, "text");
            const o = optionBag(options);
            return this.#add((reader, path, writable) => {
                writable(path + ".text", binding(text));
                const entry = { textfield_visible: true, label: reader.text(label), text: reader.read(text),
                    visible: reader.flag(o.visible, true), disabled: reader.flag(o.disabled, false) };
                descriptionOf(reader, entry, o.description);
                return tooltipOf(reader, entry, o.tooltip);
            });
        }
        toggle(label, toggled, options) {
            this.#screen.guard();
            writableObservable(toggled, ObservableBoolean, "toggled value");
            const o = optionBag(options);
            return this.#add((reader, path, writable) => {
                writable(path + ".toggled", binding(toggled));
                const entry = { toggle_visible: true, label: reader.text(label), toggled: reader.read(toggled),
                    visible: reader.flag(o.visible, true), disabled: reader.flag(o.disabled, false) };
                descriptionOf(reader, entry, o.description);
                return tooltipOf(reader, entry, o.tooltip);
            });
        }
    }

    class MessageBox {
        #screen;
        #title;
        #body = "";
        #horizontal;
        #buttons = [undefined, undefined, undefined];
        #selection;
        constructor(player, title, options) {
            if (!native.isPlayer(player)) throw invalidPlayer(player, "constructor");
            if (typeof title !== "string" && !isRawMessage(title)) throw conversion();
            this.#title = title;
            this.#horizontal = optionBag(options).showHorizontalButtons === true;
            this.#screen = new Screen(player, "minecraft:message_box", "message_box_data_", (reader, writable) => {
                const value = { title: reader.text(this.#title), body: reader.text(this.#body),
                    is_vertical: !this.#horizontal, is_horizontal: this.#horizontal };
                this.#buttons.forEach((button, index) => {
                    const key = "button" + (index + 1);
                    writable(key + ".onClick", () => {
                        this.#selection = index;
                    });
                    // label, onClick and visible, then the optional tooltip and image
                    const entry = { label: button === undefined ? "" : reader.text(button.label), onClick: 0,
                        visible: button !== undefined };
                    if (button !== undefined) {
                        tooltipOf(reader, entry, button.tooltip);
                        imageOf(reader, entry, button.imageDetails);
                    }
                    value[key] = entry;
                });
                return value;
            });
        }
        body(text, options) {
            this.#screen.guard();
            if (typeof text !== "string" && !isRawMessage(text) && !isObservable(text, ObservableString)
                && !isObservable(text, ObservableUIRawMessage)) throw conversion();
            this.#body = text;
            return this;
        }
        #button(index, label, options) {
            this.#screen.guard();
            const o = optionBag(options);
            this.#buttons[index] = { label, tooltip: o.tooltip, imageDetails: o.imageDetails };
            return this;
        }
        button1(label, tooltip) {
            return this.#button(0, label, { tooltip });
        }
        button1WithOptions(label, options) {
            return this.#button(0, label, options);
        }
        button2(label, tooltip) {
            return this.#button(1, label, { tooltip });
        }
        button2WithOptions(label, options) {
            return this.#button(1, label, options);
        }
        button3WithOptions(label, options) {
            return this.#button(2, label, options);
        }
        close() {
            this.#screen.close();
        }
        isShowing() {
            return this.#screen.showing();
        }
        show() {
            this.#selection = undefined;
            return this.#screen.show((closeReason) => {
                const result = { closeReason };
                if (this.#selection !== undefined) result.selection = this.#selection;
                return result;
            });
        }
    }

    class UIManager {
        constructor(key) {
            if (key !== token) sealed("UIManager");
        }
        closeAllForms(player) {
            native.closeAllForms(player);
        }
    }
    const uiManager = new UIManager(token);

    return { ActionFormData, MessageFormData, ModalFormData, FormResponse, ActionFormResponse, MessageFormResponse,
        ModalFormResponse, UIManager, uiManager, CustomForm, MessageBox, ObservableBoolean, ObservableNumber,
        ObservableString, ObservableUIRawMessage };
})
)JS";

    // GraphicsOverrideParameterType order; ranges from the definitions, checked by the game's setters
    const char *GRAPHICS = R"JS(
(function (native) {
    const token = Symbol();
    const UNSUPPORTED = "Invalid value passed. Value did not match one of the supported values.";
    const invalid = () => native.errors.make("InvalidArgumentError", UNSUPPORTED);
    const conversion = () => new TypeError("Native type conversion failed.");
    const isNumber = (value) => typeof value === "number" && Number.isFinite(value);
    const inRange = (value, range) => range === undefined || (value >= range[0] && value <= range[1]);
    const color = (value) => {
        if (value === null || typeof value !== "object" || !isNumber(value.red) || !isNumber(value.green)
            || !isNumber(value.blue))
            return undefined;
        return [value.red, value.green, value.blue];
    };
    // a single value goes out as one keyframe at time 0; a number fills all three components
    const keyframes = (value, kind, range) => {
        const single = kind === "rgb" ? color(value) : (isNumber(value) ? [value, value, value] : undefined);
        let frames;
        if (single !== undefined) {
            frames = [[0, single]];
        } else {
            if (value === null || typeof value !== "object" || Array.isArray(value))
                throw conversion();
            frames = [];
            for (const key of Object.keys(value)) {
                const time = Number(key);
                const entry = kind === "rgb" ? color(value[key])
                    : (isNumber(value[key]) ? [value[key], value[key], value[key]] : undefined);
                if (!Number.isFinite(time) || entry === undefined)
                    throw conversion();
                if (time < 0 || time > 1)
                    throw invalid();
                frames.push([time, entry]);
            }
        }
        for (const frame of frames) {
            if (kind === "rgb" ? frame[1].some((c) => c < 0 || c > 1) : !inRange(frame[1][0], range))
                throw invalid();
        }
        return frames;
    };
    const SPECS = {
        BiomeAtmospherics: [
            ["SkyZenithColor", 0, "rgb"], ["SkyHorizonColor", 1, "rgb"], ["HorizonBlendMin", 2, "frames", [0, 1]],
            ["HorizonBlendMax", 3, "frames", [0, 1]], ["HorizonBlendStart", 4, "frames", [0, 1]],
            ["HorizonBlendMieStart", 5, "frames", [0, 1.2]], ["RayleighStrength", 6, "frames", [0, 11]],
            ["SunMieStrength", 7, "frames", [0, 60]], ["MoonMieStrength", 8, "frames", [0, 60]],
            ["SunGlareShape", 9, "frames", [0, 50]]],
        BiomeWater: [
            ["Chlorophyll", 10, "number", [0, 10]], ["CDOM", 11, "number", [0, 15]],
            ["SuspendedSediment", 12, "number", [0, 300]], ["WavesDepth", 13, "number", [0, 10]],
            ["WavesFrequency", 14, "number", [0, 10]], ["WavesFrequencyScaling", 15, "number", [0, 2]],
            ["WavesSpeed", 16, "number", [0.01, 10]], ["WavesSpeedScaling", 17, "number", [0, 2]],
            ["WavesShape", 18, "number", [1, 10]], ["WavesOctaves", 19, "number", [1, 10]],
            ["WavesMix", 20, "number", [0, 1]], ["WavesPull", 21, "number", [-1, 1]],
            ["WavesDirectionIncrement", 22, "number", [0, 360]]],
        BiomeColorGrading: [
            ["MidtonesContrast", 23, "vector", [0, 4]], ["HighlightsContrast", 24, "vector", [0, 4]],
            ["ShadowsContrast", 25, "vector", [0, 4]], ["HighlightsGain", 26, "vector", [0, 10]],
            ["HighlightsGamma", 27, "vector", [0, 4]], ["HighlightsOffset", 28, "vector", [-1, 1]],
            ["HighlightsSaturation", 29, "vector", [0, 10]], ["MidtonesGain", 30, "vector", [0, 10]],
            ["MidtonesGamma", 31, "vector", [0, 4]], ["MidtonesOffset", 32, "vector", [-1, 1]],
            ["MidtonesSaturation", 33, "vector", [0, 10]], ["ShadowsGain", 34, "vector", [0, 10]],
            ["ShadowsGamma", 35, "vector", [0, 4]], ["ShadowsOffset", 36, "vector", [-1, 1]],
            ["ShadowsSaturation", 37, "vector", [0, 10]], ["HighlightsMin", 38, "number", [1, 20]],
            ["ShadowsMax", 39, "number", [0, 1]], ["Temperature", 40, "number", [1000, 15000]]],
        BiomeLighting: [
            ["SunColor", 41, "rgb"], ["SunIlluminance", 42, "frames"], ["MoonColor", 43, "rgb"],
            ["MoonIlluminance", 44, "frames"], ["FlashColor", 45, "rgb"], ["FlashIlluminance", 46, "frames"],
            ["AmbientColor", 47, "rgb"], ["AmbientIlluminance", 48, "frames"],
            ["EmissiveDesaturation", 49, "number"], ["SkyIntensity", 50, "frames"],
            ["OrbitalOffsetDegrees", 51, "frames"]],
    };
    // biome and optional player of each object: the game keeps them on the native side
    const owners = new WeakMap();
    const send = (self, parameter, reset, mode, data) => {
        const owner = owners.get(self);
        native.send(owner.biome, owner.player, parameter, reset, mode, data);
    };
    const classes = {};
    for (const name of Object.keys(SPECS)) {
        const cls = class {
            constructor(key, biome, player) {
                if (key !== token)
                    throw new ReferenceError("No constructor for native class '" + name + "'.");
                owners.set(this, { biome, player });
            }
        };
        Object.defineProperty(cls, "name", { value: name });
        for (const [suffix, parameter, kind, range] of SPECS[name]) {
            Object.defineProperty(cls.prototype, "set" + suffix, { writable: true, configurable: true,
                value: function (value) {
                    if (arguments.length < 1)
                        throw conversion();
                    if (kind === "frames" || kind === "rgb")
                        return send(this, parameter, false, 0, keyframes(value, kind, range));
                    if (kind === "number") {
                        if (!isNumber(value))
                            throw conversion();
                        if (!inRange(value, range))
                            throw invalid();
                        return send(this, parameter, false, 1, [value]);
                    }
                    if (value === null || typeof value !== "object" || !isNumber(value.x) || !isNumber(value.y)
                        || !isNumber(value.z))
                        throw conversion();
                    if (![value.x, value.y, value.z].every((c) => inRange(c, range)))
                        throw invalid();
                    return send(this, parameter, false, 2, [value.x, value.y, value.z]);
                } });
            Object.defineProperty(cls.prototype, "reset" + suffix, { writable: true, configurable: true,
                value: function () {
                    return send(this, parameter, true, 0, []);
                } });
        }
        classes[name] = cls;
    }
    const make = (name, biome, player) => {
        if (!native.isBiome(biome))
            throw conversion();
        if (player !== undefined && !native.isPlayer(player))
            throw conversion();
        return new classes[name](token, biome, player);
    };
    return {
        BiomeAtmospherics: classes.BiomeAtmospherics,
        BiomeColorGrading: classes.BiomeColorGrading,
        BiomeLighting: classes.BiomeLighting,
        BiomeWater: classes.BiomeWater,
        getBiomeAtmospherics: (biome) => make("BiomeAtmospherics", biome),
        getBiomeColorGrading: (biome) => make("BiomeColorGrading", biome),
        getBiomeLighting: (biome) => make("BiomeLighting", biome),
        getBiomeWater: (biome) => make("BiomeWater", biome),
        getPlayerAtmospherics: (biome, player) => make("BiomeAtmospherics", biome, player),
        getPlayerColorGrading: (biome, player) => make("BiomeColorGrading", biome, player),
        getPlayerLighting: (biome, player) => make("BiomeLighting", biome, player),
        getPlayerWater: (biome, player) => make("BiomeWater", biome, player),
    };
})
)JS";
}

namespace {
    const char *LOOT = R"JS(
(function (native) {
    const token = Symbol();
    const conversion = () => new TypeError("Native type conversion failed.");
    const fields = new WeakMap();
    const define = (name, parent, keys) => {
        const cls = parent ? class extends parent {}
            : class {
                constructor(key, data) {
                    if (key !== token)
                        throw new ReferenceError("No constructor for native class '" + new.target.name + "'.");
                    fields.set(this, data);
                }
            };
        Object.defineProperty(cls, "name", { value: name });
        for (const key of keys)
            Object.defineProperty(cls.prototype, key, { configurable: true, get() { return fields.get(this)[key]; } });
        return cls;
    };
    const number = (value, fallback) => (typeof value === "number" && Number.isFinite(value) ? value : fallback);
    // a number, a [min, max] pair or a {min, max} object, as the table files write ranges
    const range = (value, fallback) => {
        if (typeof value === "number")
            return { min: value, max: value };
        if (Array.isArray(value))
            return { min: number(value[0], 0), max: number(value[1], number(value[0], 0)) };
        if (value !== null && typeof value === "object")
            return { min: number(value.min, 0), max: number(value.max, number(value.min, 0)) };
        return { min: fallback, max: fallback };
    };
    const strings = (value) => (Array.isArray(value) ? value.map(String) : []);
    const unprefixed = (name) => String(name || "").replace(/^minecraft:/, "");
    // "loot_tables/chests/x.json" as scripts name it: "chests/x"
    const tablePath = (name) => String(name || "").replace(/^loot_tables\//, "").replace(/\.json$/, "");

    const classes = {};
    const add = (name, parent, keys) => (classes[name] = define(name, parent, keys));
    const LootItemCondition = add("LootItemCondition", null, []);
    const LootItemFunction = add("LootItemFunction", null, ["conditions"]);
    const LootPoolEntry = add("LootPoolEntry", null, ["quality", "subTable", "weight"]);
    const LootItem = add("LootItem", LootPoolEntry, ["conditions", "functions", "name"]);
    const LootTableReference = add("LootTableReference", LootPoolEntry, ["path"]);
    const LootTableEntry = add("LootTableEntry", LootPoolEntry, ["lootTable"]);
    const EmptyLootItem = add("EmptyLootItem", LootPoolEntry, []);
    const LootPool = add("LootPool", null, ["bonusRolls", "conditions", "entries", "rolls", "tiers"]);
    const LootPoolTiers = add("LootPoolTiers", null, ["bonusChance", "bonusRolls", "initialRange"]);
    const LootTable = add("LootTable", null, ["path", "pools"]);
    const EnchantInfo = add("EnchantInfo", null, ["enchantment", "range"]);

    const enchantInfo = (entry) => new EnchantInfo(token, {
        enchantment: String(entry.id ?? entry.enchantment ?? ""), range: range(entry.level ?? entry.levels, 1) });
    const difficultyChances = (json) => {
        const fallback = number(json.default_chance, 0);
        return ["peaceful", "easy", "normal", "hard"].map((key) => number(json[key], fallback));
    };
    // condition files name, class, fields
    const CONDITIONS = {
        random_chance: ["RandomChanceCondition", (j) => ({ chance: number(j.chance, 0) })],
        random_chance_with_looting: ["RandomChanceWithLootingCondition",
            (j) => ({ chance: number(j.chance, 0), lootingMultiplier: number(j.looting_multiplier, 0) })],
        random_difficulty_chance: ["RandomDifficultyChanceCondition", (j) => ({ chances: difficultyChances(j) })],
        random_regional_difficulty_chance: ["RandomRegionalDifficultyChanceCondition",
            (j) => ({ maxChance: number(j.max_chance, 0) })],
        killed_by_player: ["KilledByPlayerCondition", () => ({})],
        killed_by_player_or_pets: ["KilledByPlayerOrPetsCondition", () => ({})],
        is_baby: ["IsBabyCondition", () => ({})],
        killed_by_entity: ["KilledByEntityCondition", (j) => ({ entityType: String(j.entity_type ?? "") })],
        entity_killed: ["EntityKilledCondition", (j) => ({ entityType: String(j.entity_type ?? "") })],
        damaged_by_entity: ["DamagedByEntityCondition", (j) => ({ entityType: String(j.entity_type ?? "") })],
        passenger_of_entity: ["PassengerOfEntityCondition", (j) => ({ entityType: String(j.entity_type ?? "") })],
        has_mark_variant: ["EntityHasMarkVariantCondition", (j) => ({ value: number(j.value, 0) })],
        has_variant: ["EntityHasVariantCondition", (j) => ({ value: number(j.value, 0) })],
        match_tool: ["MatchToolCondition", (j) => ({
            count: range(j.count, 0), durability: range(j.durability, 0),
            enchantments: Array.isArray(j.enchantments) ? j.enchantments.map(enchantInfo) : [],
            itemName: String(j.item ?? ""), itemTagsAll: strings(j["minecraft:match_tool_filter_all"]),
            itemTagsAny: strings(j["minecraft:match_tool_filter_any"]),
            itemTagsNone: strings(j["minecraft:match_tool_filter_none"]) })],
    };
    // the ItemColor names the files use and the ones scripts read back (the table at aBlack)
    const COLOR_KEYS = ["black", "red", "green", "brown", "blue", "purple", "cyan", "silver", "gray", "pink", "lime",
        "yellow", "light_blue", "magenta", "orange", "white"];
    const COLOR_NAMES = ["black", "red", "green", "brown", "blue", "purple", "cyan", "silver", "gray", "pink", "lime",
        "yellow", "lightBlue", "magenta", "orange", "white"];
    // the banner pattern registry by name
    const BANNER_PATTERNS = new Set(["base", "border", "bricks", "circle", "creeper", "skull", "cross", "curly_border",
        "diagonal_up_left", "diagonal_up_right", "diagonal_left", "diagonal_right", "flower", "gradient", "gradient_up",
        "half_horizontal", "half_horizontal_bottom", "half_vertical", "half_vertical_right", "illager", "mojang",
        "rhombus", "small_stripes", "square_bottom_left", "square_bottom_right", "square_top_left", "square_top_right",
        "straight_cross", "stripe_bottom", "stripe_center", "stripe_downleft", "stripe_downright", "stripe_left",
        "stripe_middle", "stripe_right", "stripe_top", "triangle_bottom", "triangle_top", "triangles_bottom",
        "triangles_top", "piglin", "globe", "flow", "guster"]);
    // a name in any case or an index 0 to 15; anything else keeps the fallback
    const itemColor = (value, fallback) => {
        if (typeof value === "string") {
            const index = COLOR_KEYS.indexOf(value.toLowerCase());
            return index < 0 ? fallback : index;
        }
        if (typeof value === "number" && Number.isFinite(value)) {
            const index = Math.trunc(value);
            return index >= 0 && index <= 15 ? index : fallback;
        }
        return fallback;
    };
    const BannerPattern = add("BannerPattern", null, ["color", "pattern"]);
    // white by default; patterns only on a plain banner, unknown names skipped, six at most
    const bannerDetails = (j) => {
        const type = number(j.type, 0);
        const patterns = [];
        const one = (entry) => {
            if (entry === null || typeof entry !== "object" || !BANNER_PATTERNS.has(entry.pattern))
                return;
            patterns.push(new BannerPattern(token,
                { color: COLOR_NAMES[itemColor(entry.color, 15)], pattern: entry.pattern }));
        };
        if (type === 0 && Array.isArray(j.patterns)) {
            for (const entry of j.patterns) {
                if (patterns.length > 5)
                    break;
                one(entry);
            }
        } else if (type === 0) {
            one(j.patterns);
        }
        return { type, baseColor: COLOR_NAMES[itemColor(j.base_color, 15)], patterns };
    };
    const FUNCTIONS = {
        set_count: ["SetItemCountFunction", (j) => ({ count: range(j.count, 1) })],
        set_damage: ["SetItemDamageFunction", (j) => ({ damage: range(j.damage, 1) })],
        set_data: ["SetItemDataFunction", (j) => ({ data: range(j.data, 0) })],
        looting_enchant: ["LootingEnchantFunction", (j) => ({ count: range(j.count, 0) })],
        explosion_decay: ["ExplosionDecayFunction", () => ({})],
        enchant_random_gear: ["EnchantRandomEquipmentFunction", (j) => ({ chance: number(j.chance, 0) })],
        enchant_randomly: ["EnchantRandomlyFunction", (j) => ({ treasure: j.treasure === true })],
        enchant_with_levels: ["EnchantWithLevelsFunction",
            (j) => ({ levels: range(j.levels, 0), treasure: j.treasure === true })],
        set_potion: ["SetPotionFunction", (j) => ({ id: String(j.id ?? "") })],
        exploration_map: ["ExplorationMapFunction", (j) => ({ destination: String(j.destination ?? "") })],
        specific_enchants: ["SpecificEnchantFunction",
            (j) => ({ enchantments: Array.isArray(j.enchants) ? j.enchants.map(enchantInfo) : [] })],
        furnace_smelt: ["SmeltItemFunction", () => ({})],
        set_data_from_color_index: ["SetDataFromColorIndexFunction", () => ({})],
        set_armor_trim: ["SetArmorTrimFunction",
            (j) => ({ material: String(j.material ?? ""), pattern: String(j.pattern ?? "") })],
        set_ominous_bottle_amplifier: ["SetOminousBottleFunction", (j) => ({ amplifier: range(j.amplifier, 0) })],
        random_aux_value: ["RandomAuxValueFunction", (j) => ({ values: range(j.values, 0) })],
        random_block_state: ["RandomBlockStateFunction",
            (j) => ({ blockState: String(j.block_state ?? ""), values: range(j.values, 0) })],
        random_dye: ["RandomDyeFunction", () => ({})],
        set_banner_details: ["SetBannerDetailsFunction", (j) => bannerDetails(j)],
        set_stew_effect: ["SetStewEffectFunction", (j) => ({
            effects: Array.isArray(j.effects) ? j.effects.map((e) => number(e !== null && typeof e === "object" ? e.id : e, 0)) : [] })],
        set_book_contents: ["SetBookContentsFunction",
            (j) => ({ author: String(j.author ?? ""), pages: strings(j.pages), title: String(j.title ?? "") })],
        set_lore: ["SetItemLoreFunction", (j) => ({ lore: strings(j.lore) })],
        set_name: ["SetItemNameFunction", (j) => ({ name: String(j.name ?? "") })],
        set_actor_id: ["SetSpawnEggFunction", (j) => ({ id: String(j.id ?? "") })],
        fill_container: ["FillContainerFunction", (j) => ({ lootTable: String(j.loot_table ?? "") })],
        // a dynamic_properties or entity_storage that is not a bool reads as false
        carry_over_block_entity_data: ["CarryOverBlockEntityDataFunction",
            (j) => ({ dynamicProperties: j.dynamic_properties === true, entityStorage: j.entity_storage === true })],
    };
    for (const spec of Object.values(CONDITIONS))
        add(spec[0], LootItemCondition, Object.keys(spec[1]({})));
    for (const spec of Object.values(FUNCTIONS))
        add(spec[0], LootItemFunction, Object.keys(spec[1]({})));

    const condition = (json) => {
        const spec = CONDITIONS[unprefixed(json && json.condition)];
        return spec ? new classes[spec[0]](token, spec[1](json)) : new LootItemCondition(token, {});
    };
    const conditions = (list) => (Array.isArray(list) ? list.map(condition) : []);
    // a function class the module version lacks reads as the base class
    const lootFunction = (json) => {
        const found = FUNCTIONS[unprefixed(json && json.function)];
        const spec = found && native.has(found[0]) ? found : undefined;
        const data = spec ? spec[1](json) : {};
        data.conditions = conditions(json && json.conditions);
        return new (spec ? classes[spec[0]] : LootItemFunction)(token, data);
    };
    const entry = (json) => {
        const base = { quality: number(json.quality, 0), weight: number(json.weight, 1), subTable: undefined };
        if (Array.isArray(json.pools))
            base.subTable = new LootTableEntry(token, Object.assign({}, base, { lootTable: table("", json) }));
        switch (json.type) {
            case "item":
                return new LootItem(token, Object.assign(base, { conditions: conditions(json.conditions),
                    functions: Array.isArray(json.functions) ? json.functions.map(lootFunction) : [],
                    name: native.ItemTypes ? native.ItemTypes.get(String(json.name ?? "")) : undefined }));
            case "loot_table":
                return new LootTableReference(token, Object.assign(base, { path: tablePath(json.name) }));
            default:
                return new EmptyLootItem(token, base);
        }
    };
    const pool = (json) => new LootPool(token, {
        bonusRolls: range(json.bonus_rolls, 0), conditions: conditions(json.conditions),
        entries: Array.isArray(json.entries) ? json.entries.map(entry) : [], rolls: range(json.rolls, 1),
        tiers: json.tiers !== null && typeof json.tiers === "object" ? new LootPoolTiers(token, {
            bonusChance: number(json.tiers.bonus_chance, 0), bonusRolls: number(json.tiers.bonus_rolls, 0),
            initialRange: number(json.tiers.initial_range, 1) }) : undefined });
    const table = (path, json) => new LootTable(token, {
        path, pools: Array.isArray(json.pools) ? json.pools.map(pool) : [] });

    const tool = (value) => {
        if (value !== undefined && !native.isItemStack(value))
            throw conversion();
        return value;
    };
    const LootTableManager = add("LootTableManager", null, []);
    Object.assign(LootTableManager.prototype, {
        getLootTable(path) {
            if (typeof path !== "string")
                throw conversion();
            const json = native.definition(path);
            return json === undefined ? undefined : table(tablePath(path), json);
        },
        generateLootFromTable(lootTable, item) {
            if (!(lootTable instanceof LootTable))
                throw conversion();
            return native.fromTable(lootTable.path, tool(item));
        },
        generateLootFromBlock(block, item) {
            return native.fromBlock(block, tool(item));
        },
        generateLootFromBlockPermutation(permutation, item) {
            return native.fromPermutation(permutation, tool(item));
        },
        generateLootFromBlockType(blockType, item) {
            if (blockType === null || typeof blockType !== "object" || typeof blockType.id !== "string")
                throw conversion();
            return native.fromBlockType(blockType.id, tool(item));
        },
        generateLootFromEntity(entity, item) {
            return native.fromEntity(entity, tool(item));
        },
        generateLootFromEntityType(entityType, item) {
            return native.fromEntityType(entityType, tool(item));
        },
    });
    for (const key of Object.keys(LootTableManager.prototype))
        Object.defineProperty(LootTableManager.prototype, key, { enumerable: false });
    // members the pack's module version lacks: the beta adds some to stable classes
    for (const [name, cls] of Object.entries(classes)) {
        if (!native.has(name))
            continue;
        for (const key of Object.getOwnPropertyNames(cls.prototype)) {
            if (key !== "constructor" && !native.has(name + "." + key))
                delete cls.prototype[key];
        }
    }
    classes.manager = new LootTableManager(token, {});
    return classes;
})
)JS";
}

namespace ScriptBootstraps {
    const char *errors() {
        return ERRORS;
    }

    const char *shape() {
        return SHAPE;
    }

    const char *data() {
        return DATA;
    }

    const char *ui() {
        return UI;
    }

    const char *graphics() {
        return GRAPHICS;
    }

    const char *volumes() {
        return VOLUMES;
    }

    const char *loot() {
        return LOOT;
    }
}
