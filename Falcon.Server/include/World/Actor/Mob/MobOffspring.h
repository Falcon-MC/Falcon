#pragma once

#include <string>

class MobActor;
class ServerNetworkHandler;

namespace json {
    struct Value;
}

// the baby of two parents, as minecraft:offspring and minecraft:genetics of its mother make it
class MobOffspring {
public:
    // offspring_pairs, then the baby_type of the mate in older definitions, then the mother's own kind
    static std::string babyTypeOf(const MobActor &mother, const MobActor &father);

    // nullptr when the spawn was refused
    static MobActor *create(ServerNetworkHandler &owner, MobActor &mother, MobActor &father,
                            const std::string &babyType);

    // the birth events of the genes; a mob without parents rolls them first
    static void expressGenes(ServerNetworkHandler &owner, MobActor &mob);

private:
    static void _inheritBeforeBirth(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                    const MobActor &father);

    static void _inheritAfterBirth(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                   const MobActor &father);

    static void _inheritProperties(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                   const MobActor &father);

    static void _inheritVariants(MobActor &baby, const MobActor &mother, const MobActor &father);

    static void _inheritStrength(MobActor &baby, const MobActor &mother, const MobActor &father);

    static void _blendAttributes(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                 const MobActor &father);

    static void _rollGenes(MobActor &mob, const json::Value &genetics, const MobActor *mother,
                           const MobActor *father);
};
