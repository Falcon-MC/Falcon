#include "Scripting/Binding/ScriptVanillaBlocks.h"

#include "Scripting/Binding/ScriptNatives.h"

#include <cstring>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace {
    struct VanillaBlockEntry {
        const char *mName;
        const char *mLocalizationKey;
        // liquids: 8 contained, 4 destroyed, 2 drops, 1 blocked; 16 holds snow; 64 never seen in the world
        uint8_t mTraits;
        int16_t mLegacyStates;
        const char *mLegacyValues;
    };

    struct VanillaStateEntry {
        const char *mName;
        const char *mValues;
    };

    struct VanillaNameEntry {
        const char *mName;
        const char *mLocalizationKey;
    };

    struct VanillaAliasEntry {
        const char *mName;
        const char *mItem;
        const char *mItemType;
        const char *mBlockType;
    };

#include "ScriptVanillaBlocks.inc"

    const char *const NAMESPACE = "minecraft:";

    const VanillaBlockEntry *find(const std::string &identifier) {
        static const std::unordered_map<std::string_view, const VanillaBlockEntry *> index = [] {
            std::unordered_map<std::string_view, const VanillaBlockEntry *> built;
            for (const VanillaBlockEntry &entry: VANILLA_BLOCKS)
                built.emplace(entry.mName, &entry);
            return built;
        }();
        if (identifier.compare(0, std::strlen(NAMESPACE), NAMESPACE) != 0)
            return nullptr;
        const auto found = index.find(std::string_view(identifier).substr(std::strlen(NAMESPACE)));
        return found == index.end() ? nullptr : found->second;
    }

    std::string aliasOf(const std::string &name, const char *VanillaAliasEntry::*member) {
        static const std::unordered_map<std::string_view, const VanillaAliasEntry *> index = [] {
            std::unordered_map<std::string_view, const VanillaAliasEntry *> built;
            for (const VanillaAliasEntry &entry: VANILLA_ALIASES)
                built.emplace(entry.mName, &entry);
            return built;
        }();
        const std::string full = name.find(':') == std::string::npos ? NAMESPACE + name : name;
        if (full.compare(0, std::strlen(NAMESPACE), NAMESPACE) != 0)
            return full;
        const auto found = index.find(std::string_view(full).substr(std::strlen(NAMESPACE)));
        const char *alias = found == index.end() ? nullptr : found->second->*member;
        return alias == nullptr ? full : std::string(NAMESPACE) + alias;
    }

    JSValue parse(JSContext *ctx, const char *text) {
        return JS_ParseJSON(ctx, text, std::strlen(text), "<blocks>");
    }
}

const char *ScriptVanillaBlocks::localizationKey(const std::string &block) {
    const VanillaBlockEntry *entry = find(block);
    return entry == nullptr ? nullptr : entry->mLocalizationKey;
}

const char *ScriptVanillaBlocks::itemLocalizationKey(const std::string &item) {
    static const std::unordered_map<std::string_view, const char *> index = [] {
        std::unordered_map<std::string_view, const char *> built;
        for (const VanillaNameEntry &entry: VANILLA_ITEM_KEYS)
            built.emplace(entry.mName, entry.mLocalizationKey);
        for (const VanillaNameEntry &entry: HIDDEN_ITEMS)
            built.emplace(entry.mName, entry.mLocalizationKey);
        return built;
    }();
    if (item.compare(0, std::strlen(NAMESPACE), NAMESPACE) != 0)
        return nullptr;
    const auto found = index.find(std::string_view(item).substr(std::strlen(NAMESPACE)));
    return found == index.end() ? nullptr : found->second;
}

std::string ScriptVanillaBlocks::itemMadeFrom(const std::string &name) {
    return aliasOf(name, &VanillaAliasEntry::mItem);
}

std::string ScriptVanillaBlocks::itemTypeOf(const std::string &name) {
    return aliasOf(name, &VanillaAliasEntry::mItemType);
}

std::string ScriptVanillaBlocks::blockTypeOf(const std::string &name) {
    return aliasOf(name, &VanillaAliasEntry::mBlockType);
}

bool ScriptVanillaBlocks::isHiddenItem(const std::string &item) {
    static const std::unordered_set<std::string_view> index = [] {
        std::unordered_set<std::string_view> built;
        for (const VanillaNameEntry &entry: HIDDEN_ITEMS)
            built.emplace(entry.mName);
        // old names kept in the item registry for the clients
        for (const VanillaAliasEntry &entry: VANILLA_ALIASES)
            built.emplace(entry.mName);
        for (const char *name: {"air", "balloon", "camera", "ice_bomb", "spawn_egg", "unknown"})
            built.emplace(name);
        return built;
    }();
    return item.compare(0, std::strlen(NAMESPACE), NAMESPACE) == 0
           && index.count(std::string_view(item).substr(std::strlen(NAMESPACE))) != 0;
}

bool ScriptVanillaBlocks::traitsOf(const std::string &block, Traits &traits) {
    const VanillaBlockEntry *entry = find(block);
    if (entry == nullptr || (entry->mTraits & 64) != 0)
        return false;
    traits = {(entry->mTraits & 8) != 0, (entry->mTraits & 4) != 0, (entry->mTraits & 2) != 0,
              (entry->mTraits & 1) != 0, (entry->mTraits & 16) != 0};
    return true;
}

JSValue ScriptVanillaBlocks::legacyStates(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    const VanillaBlockEntry *entry = argc < 1 ? nullptr : find(ScriptValues::toString(ctx, argv[0]));
    if (entry == nullptr || entry->mLegacyStates < 0)
        return JS_UNDEFINED;
    JSValue legacy = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, legacy, "states", parse(ctx, LEGACY_STATES[entry->mLegacyStates]));
    JS_SetPropertyStr(ctx, legacy, "values", parse(ctx, entry->mLegacyValues == nullptr ? "{}" : entry->mLegacyValues));
    return legacy;
}

JSValue ScriptVanillaBlocks::knownStates(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    JSValue states = JS_NewObject(ctx);
    for (const VanillaStateEntry &entry: VANILLA_STATES)
        JS_SetPropertyStr(ctx, states, entry.mName, parse(ctx, entry.mValues));
    return states;
}

JSValue ScriptVanillaBlocks::splitBlocks(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    JSValue blocks = JS_NewArray(ctx);
    uint32_t index = 0;
    for (const char *name: SPLIT_BLOCKS)
        JS_SetPropertyUint32(ctx, blocks, index++, ScriptValues::string(ctx, std::string(NAMESPACE) + name));
    return blocks;
}
