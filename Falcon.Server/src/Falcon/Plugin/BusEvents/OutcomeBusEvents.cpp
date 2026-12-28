#include "Falcon/Plugin/PluginBusEvents.h"

#include "Core/Event/EventBus.h"
#include "Falcon/Plugin/PluginManager.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <string>

// what happened, after every cancellable listener: nothing here can be cancelled or changed
void PluginBusEvents::hookOutcome(PluginManager &plugins, EventBus &bus) {
    AfterEvents &after = bus.after();

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_BLOCK_BREAK_AFTER), after.mPlayerBreakBlock,
                    [&plugins](PlayerBreakBlockAfterEvent &source) {
                        ItemStack itemBefore = source.mItemBeforeBreak;
                        ItemStack itemAfter = source.mItemAfterBreak;
                        PluginEvent event;
                        event.mType = FALCON_EVENT_BLOCK_BREAK_AFTER;
                        event.mPlayer = &source.mPlayer;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mBlockName = source.mBrokenBlockIdentifier;
                        event.mItem = &itemBefore;
                        event.mResult = &itemAfter;
                        event.mResultReadOnly = true;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_BLOCK_PLACE_AFTER), after.mPlayerPlaceBlock,
                    [&plugins](PlayerPlaceBlockAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_BLOCK_PLACE_AFTER;
                        event.mPlayer = &source.mPlayer;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mBlockName = source.mBlockIdentifier;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_CHAT_AFTER), after.mChatSend,
                    [&plugins](PlayerChatAfterEvent &source) {
                        std::string message = source.mMessage;
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_CHAT_AFTER;
                        event.mPlayer = &source.mSender;
                        event.mMessage = &message;
                        event.mState = source.mTargets != nullptr;
                        event.mChatChannel = source.mChannel;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_SPAWN), after.mPlayerSpawn,
                    [&plugins](PlayerSpawnAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_SPAWN;
                        event.mPlayer = &source.mPlayer;
                        event.mState = source.mInitialSpawn;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_JOIN_AFTER), after.mPlayerJoin,
                    [&plugins](PlayerJoinAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_JOIN_AFTER;
                        event.mPlayer = &source.mPlayer;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_LEAVE_AFTER), after.mPlayerLeave,
                    [&plugins](PlayerLeaveAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_LEAVE_AFTER;
                        event.mPlayer = source.mPlayer;
                        event.mCause = source.mPlayerName;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_GAME_MODE_CHANGE_AFTER), after.mPlayerGameModeChange,
                    [&plugins](PlayerGameModeChangeAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_GAME_MODE_CHANGE_AFTER;
                        event.mPlayer = &source.mPlayer;
                        event.mGameMode = source.mToGameMode;
                        event.mPreviousGameMode = source.mFromGameMode;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_ENTITY_HURT_AFTER), after.mEntityHurt,
                    [&plugins](EntityHurtAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_ENTITY_HURT_AFTER;
                        event.mPlayer = &source.mHurtEntity;
                        event.mEntity = &source.mHurtEntity;
                        event.mAmount = source.mDamage;
                        event.mCause = source.mCause;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_ENTITY_DIE_AFTER), after.mEntityDie,
                    [&plugins](EntityDieAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_ENTITY_DIE_AFTER;
                        event.mPlayer = &source.mDeadEntity;
                        event.mEntity = &source.mDeadEntity;
                        event.mCause = source.mCause;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_ITEM_USE_AFTER), after.mItemUse,
                    [&plugins](ItemUseAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_ITEM_USE_AFTER;
                        event.mPlayer = &source.mPlayer;
                        event.mBlockName = source.mItemIdentifier;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_ITEM_START_USE), after.mItemStartUse,
                    [&plugins](ItemStartUseAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_ITEM_START_USE;
                        event.mPlayer = &source.mSource;
                        event.mBlockName = source.mItemIdentifier;
                        event.mAmount = source.mUseDuration;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_ITEM_COMPLETE_USE), after.mItemCompleteUse,
                    [&plugins](ItemCompleteUseAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_ITEM_COMPLETE_USE;
                        event.mPlayer = &source.mSource;
                        event.mBlockName = source.mItemIdentifier;
                        event.mAmount = source.mUseDuration;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_ENTITY_EFFECT_ADD_AFTER), after.mEffectAdd,
                    [&plugins](EffectAddAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_ENTITY_EFFECT_ADD_AFTER;
                        event.mPlayer = &source.mEntity;
                        event.mEntity = &source.mEntity;
                        event.mHasEffect = true;
                        event.mEffect.type = (FalconEffectType) source.mEffectId;
                        event.mEffect.duration = source.mInfinite ? FALCON_EFFECT_INFINITE : source.mDurationTicks;
                        event.mEffect.amplifier = source.mAmplifier;
                        event.mEffect.showParticles = source.mParticles ? 1 : 0;
                        event.mEffect.ambient = source.mAmbient ? 1 : 0;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_HOTBAR_SLOT_CHANGE),
                    after.mPlayerHotbarSelectedSlotChange,
                    [&plugins](PlayerHotbarSelectedSlotChangeAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_HOTBAR_SLOT_CHANGE;
                        event.mPlayer = &source.mPlayer;
                        event.mAmount = source.mNewSlotSelected;
                        event.mPreviousAmount = source.mPreviousSlotSelected;
                        event.mBlockName = source.mItemIdentifier;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_ENTITY_ITEM_PICKUP_AFTER), after.mEntityItemPickup,
                    [&plugins](EntityItemPickupAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_ENTITY_ITEM_PICKUP_AFTER;
                        event.mPlayer = &source.mEntity;
                        event.mEntity = &source.mEntity;
                        event.mBlockName = source.mItemIdentifier;
                        event.mAmount = source.mCount;
                        plugins.dispatch(event);
                    });

    PlayerAfterSignals &player = bus.after();
    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_START_BREAKING_BLOCK), player.mPlayerStartBreakingBlock,
                    [&plugins](PlayerBreakingBlockAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_START_BREAKING_BLOCK;
                        event.mPlayer = &source.mPlayer;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mBlockFace = (uint32_t) source.mFace;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_PLAYER_CANCEL_BREAKING_BLOCK), player.mPlayerCancelBreakingBlock,
                    [&plugins](PlayerBreakingBlockAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_PLAYER_CANCEL_BREAKING_BLOCK;
                        event.mPlayer = &source.mPlayer;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mBlockFace = (uint32_t) source.mFace;
                        event.mAmount = source.mProgress;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_ENTITY_HIT_ENTITY), player.mPlayerHitEntity,
                    [&plugins](PlayerHitEntityAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_ENTITY_HIT_ENTITY;
                        event.mPlayer = &source.mPlayer;
                        event.mEntity = &source.mPlayer;
                        event.mTarget = &source.mTarget;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_ENTITY_HIT_BLOCK), player.mPlayerHitBlock,
                    [&plugins](PlayerHitBlockAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_ENTITY_HIT_BLOCK;
                        event.mPlayer = &source.mPlayer;
                        event.mEntity = &source.mPlayer;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mBlockFace = (uint32_t) source.mFace;
                        event.mBlockName = source.mBlock.mName;
                        plugins.dispatch(event);
                    });

    BlockAfterSignals &block = bus.after();
    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_BUTTON_PUSH), block.mButtonPush,
                    [&plugins](ButtonPushAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_BUTTON_PUSH;
                        event.mLevel = &source.mLevel;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mEntity = source.mSource;
                        event.mPlayer = dynamic_cast<ServerPlayer *>(source.mSource);
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_LEVER_ACTION), block.mLeverAction,
                    [&plugins](LeverActionAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_LEVER_ACTION;
                        event.mLevel = &source.mLevel;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mState = source.mPowered;
                        event.mPlayer = &source.mPlayer;
                        event.mEntity = &source.mPlayer;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_TRIPWIRE_TRIP), block.mTripWireTrip,
                    [&plugins](TripWireTripAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_TRIPWIRE_TRIP;
                        event.mLevel = &source.mLevel;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mState = source.mPowered;
                        plugins.dispatch(event);
                    });

    plugins.hookBus(plugins.hasSubscribers(FALCON_EVENT_TARGET_BLOCK_HIT), block.mTargetBlockHit,
                    [&plugins](TargetBlockHitAfterEvent &source) {
                        PluginEvent event;
                        event.mType = FALCON_EVENT_TARGET_BLOCK_HIT;
                        event.mLevel = &source.mLevel;
                        event.mBlockPosition = source.mBlockPosition;
                        event.mPosition = source.mHit;
                        event.mAmount = source.mPower;
                        event.mPreviousAmount = source.mPreviousPower;
                        event.mEntity = source.mSource;
                        plugins.dispatch(event);
                    });
}
