#include "World/Level/Block/RedstoneOreBlock.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Level.h"

FALCON_REGISTER_BLOCK(RedstoneOreBlock, 500);

RedstoneOreBlock::RedstoneOreBlock(const Block &block)
    : Block(block), mLit(BlockIdentifier::equalsAny(block.getIdentifier(), {BlockNames::LIT_REDSTONE_ORE,
                                                                            BlockNames::LIT_DEEPSLATE_REDSTONE_ORE})),
      mDeepslate(BlockIdentifier::equalsAny(block.getIdentifier(), {BlockNames::DEEPSLATE_REDSTONE_ORE,
                                                                    BlockNames::LIT_DEEPSLATE_REDSTONE_ORE})) {}

bool RedstoneOreBlock::matches(const std::string &identifier) {
    return BlockIdentifier::equalsAny(identifier,
                                      {BlockNames::REDSTONE_ORE, BlockNames::LIT_REDSTONE_ORE,
                                       BlockNames::DEEPSLATE_REDSTONE_ORE, BlockNames::LIT_DEEPSLATE_REDSTONE_ORE});
}

bool RedstoneOreBlock::onTouch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                               const BlockState &state) const {
    (void) state;
    _light(owner.getLevelFor(player), position);
    return true;
}

// the hit goes on: the block starts breaking, lit
bool RedstoneOreBlock::onPunch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                               const BlockState &state) const {
    (void) state;
    if (!player.isSpectator())
        _light(owner.getLevelFor(player), position);
    return false;
}

void RedstoneOreBlock::onStepOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                                const BlockState &state) const {
    (void) state;
    if (dynamic_cast<const ItemActor *>(&actor) == nullptr && !actor.getFlags().get(ActorFlag::Sneaking))
        _light(owner.getLevelFor(actor), position);
}

void RedstoneOreBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state) const {
    (void) owner;
    (void) state;
    level.setBlockState(position.x, position.y, position.z,
                        BlockState(mDeepslate ? BlockNames::DEEPSLATE_REDSTONE_ORE : BlockNames::REDSTONE_ORE));
}

void RedstoneOreBlock::_light(Level &level, const Vector3i &position) const {
    if (!mLit)
        level.setBlockState(position.x, position.y, position.z,
                            BlockState(mDeepslate ? BlockNames::LIT_DEEPSLATE_REDSTONE_ORE
                                                  : BlockNames::LIT_REDSTONE_ORE));
}
