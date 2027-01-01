#pragma once

#include "World/Actor/Definition/DefinitionState.h"

class Actor;
class ServerNetworkHandler;

// minecraft:spell_effects: applied once, when the component becomes the active one
class SpellEffects {
public:
    // active is the actor's component now, nullptr without one
    static void tick(ServerNetworkHandler &owner, Actor &actor, DefinitionState &state, const json::Value *active);

    // whether the component gives an effect of infinite duration
    static bool hasEndless(const json::Value *component);

private:
    static void _apply(ServerNetworkHandler &owner, Actor &actor, const json::Value &component);
};
