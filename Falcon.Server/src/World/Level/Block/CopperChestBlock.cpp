#include "World/Level/Block/CopperChestBlock.h"

#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockNames.h"

FALCON_REGISTER_BLOCK(CopperChestBlock, 35);

bool CopperChestBlock::matches(const std::string &identifier) {
    return identifier == BlockNames::COPPER_CHEST || identifier == BlockNames::EXPOSED_COPPER_CHEST
           || identifier == BlockNames::WEATHERED_COPPER_CHEST || identifier == BlockNames::OXIDIZED_COPPER_CHEST
           || identifier == BlockNames::WAXED_COPPER_CHEST || identifier == BlockNames::WAXED_EXPOSED_COPPER_CHEST
           || identifier == BlockNames::WAXED_WEATHERED_COPPER_CHEST
           || identifier == BlockNames::WAXED_OXIDIZED_COPPER_CHEST;
}
