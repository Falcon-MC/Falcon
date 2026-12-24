#include "World/Level/Block/FlowerBedBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"

FALCON_REGISTER_BLOCK(FlowerBedBlock, 316);

bool FlowerBedBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier,
                                      {"minecraft:pink_petals", "minecraft:wildflowers", "minecraft:leaf_litter"});
}
