#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class EventDataType : int32_t {
    AchievementAwarded,
    EntityInteract,
    PortalBuilt,
    PortalUsed,
    MobKilled,
    CauldronUsed,
    PlayerDied,
    BossKilled,
    AgentCommand,
    AgentCreated,
    PatternRemoved,
    SlashCommandExecuted,
    FishBucketed,
    MobBorn,
    PetDied,
    CauldronInteract,
    ComposterInteract,
    BellUsed,
    EntityDefinitionTrigger,
    RaidUpdate,
    MovementAnomaly,
    MovementCorrected,
    ExtractHoney,
    TargetBlockHit,
    PiglinBarter,
    CopperWaxedOrUnwaxed,
    CodeBuilderAction,
    CodeBuilderScoreboard,
    StriderRiddenInLavaInOverworld,
    SneakCloseToSculkSensor,
    CarefulRestoration,
    ItemUsedEvent,
};

class EventData {
public:
    EventDataType mType = EventDataType::AchievementAwarded;

    int32_t mAchievementId = 0;

    int64_t mInteractedActorId = 0;
    int32_t mInteractionType = 0;
    int32_t mLegacyActorTypeId = 0;
    int32_t mActorVariant = 0;
    int32_t mPaletteColor = 0;

    int32_t mDimensionId = 0;
    int32_t mFromDimensionId = 0;
    int32_t mToDimensionId = 0;

    int64_t mKillerUniqueActorId = 0;
    int64_t mVictimUniqueActorId = 0;
    int32_t mInstigatorChildActorType = 0;
    int32_t mActorDamageCause = 0;
    int32_t mVillagerTradeTier = 0;
    std::string mVillagerDisplayName;

    int32_t mPotionId = 0;
    int32_t mColor = 0;
    int32_t mFillLevel = 0;

    int32_t mAttackerActorId = 0;
    int32_t mInstigatorMobVariant = 0;
    bool mDiedInRaid = false;

    int64_t mBossUniqueActorId = 0;
    int32_t mPlayerPartySize = 0;
    int32_t mBossActorType = 0;

    std::string mSlashCommandName;
    int32_t mSlashSuccessCount = 0;
    int32_t mSlashErrorCount = 0;
    std::vector<std::string> mSlashOutputMessages;
};
