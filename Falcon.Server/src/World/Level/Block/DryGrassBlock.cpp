#include "World/Level/Block/DryGrassBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"

FALCON_REGISTER_BLOCK(DryGrassBlock, 324);

bool DryGrassBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:short_dry_grass", "minecraft:tall_dry_grass"});
}
