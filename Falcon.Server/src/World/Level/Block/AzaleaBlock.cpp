#include "World/Level/Block/AzaleaBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"

FALCON_REGISTER_BLOCK(AzaleaBlock, 326);

bool AzaleaBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier, {"minecraft:azalea", "minecraft:flowering_azalea"});
}
