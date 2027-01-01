import * as server from "@minecraft/server";

// every name the modules export, with what a script can see of it: kind, arguments, parent class, access, constant
const constant = v => v === null ? "null" : ["string", "number", "boolean"].includes(typeof v) ? JSON.stringify(v) : typeof v;
const describe = d => d.get || d.set ? (d.get ? "get" : "") + (d.set ? "set" : "")
    : typeof d.value === "function" ? `fn${d.value.length}` : constant(d.value);
const flags = d => (d.enumerable ? "e" : "") + (d.configurable ? "c" : "") + (d.writable ? "w" : "");
const nameOf = f => typeof f === "function" ? f.name : String(f);

export function surfaceOf(module) {
    const rows = {};
    for (const name of Object.keys(module).sort()) {
        const value = module[name];
        if (typeof value === "function") {
            const parent = Object.getPrototypeOf(value);
            rows[name] = `class${value.length} ${parent === Function.prototype ? "-" : nameOf(parent)} ${value.name}`;
            for (const key of Object.getOwnPropertyNames(value)) {
                if (["length", "name", "prototype"].includes(key)) continue;
                const d = Object.getOwnPropertyDescriptor(value, key);
                rows[`${name}::${key}`] = `${describe(d)} ${flags(d)}`;
            }
            for (const key of Reflect.ownKeys(value.prototype ?? {})) {
                if (key === "constructor") continue;
                const d = Object.getOwnPropertyDescriptor(value.prototype, key);
                rows[`${name}.${String(key)}`] = `${describe(d)} ${flags(d)}`;
            }
        } else if (value !== null && typeof value === "object") {
            const type = nameOf(Object.getPrototypeOf(value)?.constructor);
            rows[name] = `object ${type}`;
            if (type === "Object" || type === "undefined") {
                for (const key of Object.keys(value)) rows[`${name}=${key}`] = constant(value[key]);
            }
        } else {
            rows[name] = constant(value);
        }
    }
    return rows;
}

// one case a letter: a difference names the class, and no record gets too long
const all = surfaceOf(server);
export const surfaceCases = {};
for (const name of Object.keys(all)) {
    const key = "api." + name.slice(0, 1).toLowerCase();
    surfaceCases[key] ??= () => Object.fromEntries(
        Object.entries(all).filter(([entry]) => "api." + entry.slice(0, 1).toLowerCase() === key));
}
