#pragma once

#include <cstdint>
#include <string>

#include <quickjs.h>

// what scripts read of the vanilla blocks and the server itself does not need: the names of their translations, the
// states they had before they were split or renamed, and the answers of their components
namespace ScriptVanillaBlocks {
    struct Traits {
        bool mCanContainLiquid;
        bool mDestroyedBySpread;
        bool mSpawnsOnSpread;
        bool mBlocksLiquid;
        bool mAccumulatesSnow;
    };

    // "minecraft:stone"; nullptr for a block the game does not know
    const char *localizationKey(const std::string &block);

    const char *itemLocalizationKey(const std::string &item);

    // false for a block the game does not know
    bool traitsOf(const std::string &block, Traits &traits);

    // the names of before the blocks and items were split or renamed; a name that is no old one comes back as it is,
    // all with their namespace
    std::string itemMadeFrom(const std::string &name);

    std::string itemTypeOf(const std::string &name);

    std::string blockTypeOf(const std::string &name);

    // an item that can be made and that ItemTypes does not show
    bool isHiddenItem(const std::string &item);

    // legacyStates(id): what the old states of a block follow and lead to, undefined without any
    JSValue legacyStates(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv);

    // knownStates(): { name: [values] }
    JSValue knownStates(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv);

    JSValue splitBlocks(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv);
}
