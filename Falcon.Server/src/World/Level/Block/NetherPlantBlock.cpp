#include "World/Level/Block/NetherPlantBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"

FALCON_REGISTER_BLOCK(NetherPlantBlock, 325);

bool NetherPlantBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier,
                                      {"minecraft:crimson_fungus", "minecraft:warped_fungus", "minecraft:crimson_roots",
                                       "minecraft:warped_roots", "minecraft:nether_sprouts"});
}
