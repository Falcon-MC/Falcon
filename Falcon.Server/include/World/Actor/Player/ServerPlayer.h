#pragma once

#include "Core/Math/AxisAlignedBB.h"

#include <cmath>

#include "World/Actor/Actor.h"
#include "World/Actor/Component/AbilitiesComponent.h"
#include "World/Actor/Component/ActorGameTypeComponent.h"
#include "World/Actor/Component/ActorItemCooldownsComponent.h"
#include "World/Actor/Component/BreathableComponent.h"
#include "World/Actor/Component/ClientInputLockComponent.h"
#include "World/Actor/Component/DynamicPropertiesComponent.h"
#include "World/Actor/Component/ExhaustionComponent.h"
#include "World/Actor/Component/FogCommandComponent.h"
#include "World/Actor/Component/InsomniaComponent.h"
#include "World/Actor/Component/ItemInUseComponent.h"
#include "World/Actor/Component/PropertyComponent.h"
#include "World/Actor/Component/SleepCounterComponent.h"
#include "World/Actor/Component/SneakingComponent.h"
#include "World/Actor/Component/SwimAmountComponent.h"
#include "World/Actor/Component/UnlockedRecipesServerComponent.h"
#include "World/Actor/Component/UserEntityIdentifierComponent.h"
#include "World/Actor/Component/WardenSpawnTrackerComponent.h"
#include "World/Actor/Movement/BlockCollisionEngine.h"
#include "World/Actor/Movement/PredictedKnockback.h"
#include "World/Actor/Movement/ServerPlayerMovementComponent.h"
#include "World/Actor/Movement/PlayerMovementValidator.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Map/MapRequestQueue.h"
#include "World/Inventory/PlayerInventory.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/NetworkIdentifier.h"
#include "Network/PacketSender.h"
#include "Protocol/Codec/ProtocolCodec.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Types/AdventureSettingData.h"
#include "Protocol/Types/SerializedSkin.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/PlayerAcknowledgements.h"
#include "Server/Debug/DebugHud.h"
#include "World/Actor/Player/PlayerBossBars.h"
#include "World/Actor/Player/PlayerDefinition.h"
#include "World/Actor/Player/PlayerRaidState.h"
#include "World/Scores/PlayerScoreboard.h"
#include "World/Actor/Player/SimulatedPlayerController.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "Protocol/Types/StartGameTypes.h"

#include <bitset>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <utility>

class ActorDamageSource;
class CameraInstructionPacket;
struct BrushEffectsCooldownComponent;
struct FallFlyTicksComponent;
struct JumpRidingScaleComponent;
struct ScanForDolphinTimerComponent;
struct Translatable;
enum class ControlScheme;
enum class MovementEffectType : int32_t;
class SharedPacket;
class ServerNetworkHandler;

struct ResourcePackOffer;
struct PendingPlayerLogin;

class ServerPlayer : public Actor {
public:
    bool canFreeze() const override {
        return true;
    }

    bool canStandOnPowderSnow() const override;

    float getArmorKnockbackResistance() const override;

    int getArmorFireProtection() const override;

    // world the player was saved in; one player data file is shared by every world
    static constexpr const char *TAG_LEVEL = "Level";

    enum class LoginState : int {
        Connecting = 0,
        NetworkSettingsSent = 1,
        EncryptionHandshake = 2,
        // the account is let in: its save, a middleware or a script may still make it wait
        Authenticated = 3,
        LoggedIn = 4,
        ResourcePacksSent = 5,
        StartGameSent = 6,
        Spawned = 7
    };

    ServerPlayer(const NetworkIdentifier &id, uint64_t runtimeId, PacketSender *sender = nullptr);

    using Actor::teleport;

    void teleport(ServerNetworkHandler &owner, const Vector3f &position,
                  MovePlayerTeleportationCause cause = MovePlayerTeleportationCause::Behavior);

    // a velocity the client applies itself (lunge); the packet carries the last received input tick: the client
    // applies it on the next input tick and replays from there, the simulation takes it on that tick, queue or not
    void applyServerMotion(ServerNetworkHandler &owner, const Vector3f &motion);

    // boosts the inputs after that client tick and tells the client; a boost of the type that lasts longer goes on
    void startMovementEffect(ServerNetworkHandler &owner, MovementEffectType type, int32_t duration, int64_t afterTick);

    bool hasMovementEffect(MovementEffectType type, int64_t inputTick) const;

    ScanForDolphinTimerComponent &getDolphinScan();

    FallFlyTicksComponent &getFallFlyTicks();

    // the server tick the glide began on: the one given, the first time it is asked during a glide
    int64_t trackGlideStart(int64_t currentTick);

    void endGlide();

    const char *getIdentifier() const override {
        return "minecraft:player";
    }

    const NetworkIdentifier &getNetworkIdentifier() const {
        return mId;
    }

    // behind a proxy the connection only has the proxy's
    std::string getAddress() const {
        return mForwardedAddress.empty() ? mId.getAddress() : mForwardedAddress;
    }

    void setForwardedAddress(const std::string &address) {
        mForwardedAddress = address;
    }

    // a gametest simulated player: no client behind it, the server writes its inputs
    bool isSimulated() const {
        return mSimulated != nullptr;
    }

    void makeSimulated() {
        mSimulated = std::make_shared<SimulatedPlayerController>();
    }

    SimulatedPlayerController *getSimulatedController() {
        return mSimulated.get();
    }

    void setResourcePackOffer(std::shared_ptr<const ResourcePackOffer> offer) {
        mResourcePackOffer = std::move(offer);
    }

    const ResourcePackOffer *getResourcePackOffer() const {
        return mResourcePackOffer.get();
    }

    LoginState getLoginState() const {
        return mLoginState;
    }

    void setLoginState(LoginState state) {
        mLoginState = state;
    }

    int64_t getLoggedInTick() const {
        return mLoggedInTick;
    }

    void setLoggedInTick(int64_t tick) {
        mLoggedInTick = tick;
    }

    bool isSessionInspected() const {
        return mSessionInspected;
    }

    // false once a resource pack chunk went out as often as one login may ask for it
    bool countPackChunkRequest(const std::string &pack, int32_t index) {
        return ++mPackChunkRequests[pack + ':' + std::to_string(index)] <= MAX_PACK_CHUNK_REQUESTS;
    }

    void setSessionInspected() {
        mSessionInspected = true;
    }

    // what the client did around its join, kept until it is reported
    struct JoinTraits {
        int64_t mInitializedTick = 0;
        int64_t mEquipmentTick = 0;
        int64_t mEmoteListTick = 0;
        // when it said it was ready: something in its main hand or a hotbar slot other than the first
        bool mHandSetWhenReady = false;
        bool mSkinHasEmotes = false;
        bool mSawJoinLoadingScreen = false;
        // loading screens started for a dimension change sent and not yet reported, and the id it carried
        uint8_t mPendingLoadingScreens = 0;
        int32_t mLoadingScreenId = 0;
        int32_t mNextLoadingScreenId = 0;
        uint8_t mUnmatchedLoadingScreens = 0;
        uint8_t mLoadingScreensWithoutId = 0;
        bool mInspected = false;
    };

    JoinTraits &getJoinTraits() {
        return mJoinTraits;
    }

    // chosen from the announced version, fixed for the session
    const std::shared_ptr<const ProtocolCodec> &getCodec() const {
        return mCodec;
    }

    void setCodec(std::shared_ptr<const ProtocolCodec> codec) {
        mCodec = std::move(codec);
    }

    bool isSpawned() const {
        return mLoginState == LoginState::Spawned;
    }

    std::string getName() const override {
        return mName;
    }

    bool isPlayer() const override {
        return true;
    }

    void setName(const std::string &name) {
        mName = name;
    }

    const std::optional<std::string> &getPluginNameTag() const {
        return mPluginNameTag;
    }

    void setPluginNameTag(std::string nameTag) {
        mPluginNameTag = std::move(nameTag);
    }

    // the text last given to the clients under the name
    const std::string &getScoreTag() const {
        return mScoreTag;
    }

    void setScoreTag(std::string scoreTag) {
        mScoreTag = std::move(scoreTag);
    }

    const std::string &getUuid() const {
        return mIdentity->mUuid;
    }

    void setUuid(const std::string &uuid) {
        mIdentity->mUuid = uuid;
    }

    const std::string &getXuid() const {
        return mIdentity->mXuid;
    }

    void setXuid(const std::string &xuid) {
        mIdentity->mXuid = xuid;
    }

    const std::string &getPlayFabId() const {
        return mIdentity->mPlayFabId;
    }

    void setPlayFabId(const std::string &playFabId) {
        mIdentity->mPlayFabId = playFabId;
    }

    const SerializedSkin &getSkin() const {
        return mSkin;
    }

    void setSkin(const SerializedSkin &skin) {
        mSkin = skin;
        mListEntryPackets.clear();
    }

    // this player's list entry as a packet, one per protocol version: encoded once, sent to every joiner
    std::shared_ptr<const SharedPacket> &getListEntryPacket(int protocolVersion) {
        for (auto &entry: mListEntryPackets) {
            if (entry.first == protocolVersion)
                return entry.second;
        }
        mListEntryPackets.emplace_back(protocolVersion, nullptr);
        return mListEntryPackets.back().second;
    }

    void clearListEntryPackets() {
        mListEntryPackets.clear();
    }

    int getBuildPlatform() const {
        return mBuildPlatform;
    }

    void setBuildPlatform(int platform) {
        mBuildPlatform = platform;
    }

    // CompatibleWithClientSideChunkGen from the login client data.
    bool isClientSideGenerationCompatible() const {
        return mClientSideGenerationCompatible;
    }

    void setClientSideGenerationCompatible(bool compatible) {
        mClientSideGenerationCompatible = compatible;
    }

    // the text filtering half of SyncedClientOptionsComponent, from the login client data
    void readSyncedClientOptions(const std::string &clientData);

    // SyncedClientOptionsComponent+24: FilterProfanity at login, then UpdateClientOptionsPacket
    bool isProfanityFilterEnabled() const {
        return mProfanityFilterEnabled;
    }

    void setProfanityFilterEnabled(bool enabled) {
        mProfanityFilterEnabled = enabled;
    }

    // SyncedClientOptionsComponent+16: TextFilteringDebugTimeoutMilliSeconds, 0 when the client sent none
    int getTextFilteringDebugTimeout() const {
        return mTextFilteringDebugTimeout;
    }

    // The share of its view the server builds for this player (ClientSideGeneration::computeServerBuildRatio).
    float getServerBuildRatio() const {
        return mServerBuildRatio;
    }

    void setServerBuildRatio(float ratio) {
        mServerBuildRatio = ratio;
    }

    // the counter empty maps number their maps with
    int32_t takeMapNameIndex() {
        return mMapNameIndex++;
    }

    MapRequestQueue &getMapRequests() {
        return mMapRequests;
    }

    const std::string &getLocale() const {
        return mLocale;
    }

    void setLocale(const std::string &locale) {
        mLocale = locale;
    }

    std::string localize(const std::string &key, const std::vector<std::string> &parameters = {}) const;

    int32_t getGameType() const {
        return mGameType->mGameType;
    }

    void setGameType(int32_t gameType) {
        mGameType->mGameType = gameType;
        _updatePortalTimers();
    }

    bool isSurvival() const {
        return getGameType() == (int32_t) GameType::Survival;
    }

    bool isCreative() const {
        return getGameType() == (int32_t) GameType::Creative;
    }

    bool isAdventure() const {
        return getGameType() == (int32_t) GameType::Adventure;
    }

    bool isSpectator() const {
        return getGameType() == (int32_t) GameType::Spectator;
    }

    int64_t getLastActiveTick() const {
        return mLastActiveTick;
    }

    void markActive(int64_t tick) {
        mLastActiveTick = tick;
    }

    // back on the server: the vehicle it left on may take a few seconds to load and to be shown
    void waitForRide() {
        mRideWaitTicks = RIDE_WAIT_TICKS;
    }

    bool isWaitingForRide() const {
        return mRideWaitTicks > 0;
    }

    void tickRideWait() {
        --mRideWaitTicks;
    }

    void stopRideWait() {
        mRideWaitTicks = 0;
    }

    // true when the look direction changed since the previous input
    bool updateInputRotation(const Vector3f &rotation) {
        const bool changed = rotation.x != mLastInputRotation.x || rotation.y != mLastInputRotation.y;
        mLastInputRotation = rotation;
        return changed;
    }

    // checkReach false: a gametest simulated player attacks at any distance, facing anywhere
    bool attackActor(ServerNetworkHandler &owner, uint64_t targetRuntimeId, bool checkReach = true);

    Vector3f getLookDirection() const;

    bool isOp() const {
        return mOpLevel != CommandPermission::Any;
    }

    void setOp(bool isOp) {
        mOpLevel = isOp ? CommandPermission::GameDirectors : CommandPermission::Any;
    }

    CommandPermission getOpLevel() const {
        return mOpLevel;
    }

    void setOpLevel(CommandPermission level) {
        mOpLevel = level;
    }

    // a spectator always flies, over the flight its previous mode left
    bool isFlying() const {
        return isSpectator() || mAbilities->mFlying;
    }

    float getScale() const {
        return mScale.value_or(1.0f);
    }

    bool hasScaleOverride() const {
        return mScale.has_value();
    }

    void setScale(float scale) {
        if (mSpatialIndexDirty != nullptr)
            *mSpatialIndexDirty = true;
        mScale = scale;
        mHasSimulatedBox = false;
    }

    float getBodyWidth() const {
        return MovementPhysics::PLAYER_WIDTH * getScale();
    }

    float getBodyHeight() const;

    // of the box itself: lower while sneaking, swimming, gliding or crawling
    float getPoseHeight() const;

    float getEyeHeight() const {
        return MovementPhysics::PLAYER_EYE_HEIGHT * getScale();
    }

    Vector3f getEyePosition() const {
        return Vector3f(getPosition().x, getPosition().y + getEyeHeight(), getPosition().z);
    }

    float getBaseOffset() const {
        return (isSleeping() ? MovementPhysics::PLAYER_SLEEPING_BASE_OFFSET : MovementPhysics::PLAYER_BASE_OFFSET)
               * getScale();
    }

    // the mayfly ability: a spectator flies without it and can't stop
    bool canToggleFlight() const {
        return !isSpectator() && mAbilities->mMayFly.value_or(isCreative());
    }

    bool hasFlightOverride() const {
        return mAbilities->mMayFly.has_value();
    }

    void setAllowFlight(std::optional<bool> value) {
        mAbilities->mMayFly = value;
    }

    // the flying speed the client and the movement simulation use; the Speed effect leaves it alone
    float getFlySpeed() const {
        return mAbilities->mFlySpeed;
    }

    void setFlySpeed(float speed) {
        mAbilities->mFlySpeed = speed;
    }

    // what the last PlayerAuthInput reported: held buttons, the movement vector and the input device
    struct InputState {
        int32_t mInputMode = 0;
        bool mJumpHeld = false;
        bool mSneakHeld = false;
        bool mJumping = false;
        float mMoveX = 0.0f;
        float mMoveY = 0.0f;
        // PlayerAuthInputData::HotbarOnlyTouch
        bool mTouchOnlyHotbar = false;
        // the client swung to attack since its last input, and a hit entity already told the scripts
        bool mAttackSwing = false;
        bool mAttackSwingReported = false;
    };

    // the device the client reported in its login client data, graphics mode updated by
    // UpdateClientOptionsPacket: memory tier clamped to 0-4, Fancy until told otherwise
    struct ClientDevice {
        int32_t mMemoryTier = 0;
        int32_t mMaxViewDistance = 0;
        int32_t mPlatformType = 0;
        int32_t mGraphicsMode = 1;
    };

    ClientDevice &getClientDevice() {
        return mClientDevice;
    }

    // the server camera state: the first camera instruction creates it unnamed,
    // a set names it after the preset, a clear puts it back on first person
    struct CameraState {
        bool mPresent = false;
        std::string mPreset;
    };

    const CameraState &getCameraState() const {
        return mCameraState;
    }

    void recordCamera(const CameraInstructionPacket &packet);

    using FogEntry = FogCommandComponent::Entry;

    std::vector<FogEntry> &getFogStack() {
        return mFog->mStack;
    }

    // PlayerAimAssist.settings: the last settings a script activated, empty once cleared
    struct AimAssistSettings {
        std::string mPresetId;
        bool mDistanceMode = false;
        float mViewAngleX = 0.0f;
        float mViewAngleY = 0.0f;
        float mDistance = 0.0f;
    };

    std::optional<AimAssistSettings> &getAimAssist() {
        return mAimAssist;
    }

    // LockedPlayerRelativeStrafe until set
    int32_t getControlScheme() const;

    void setControlScheme(int32_t scheme);

    // /controlscheme set: false when the player's camera does not allow it
    bool chooseControlScheme(ControlScheme scheme);

    // /controlscheme clear: the scheme the player's camera brings, false without a camera
    bool resetControlScheme();

    // after /camera set: a scheme chosen by command stays while the camera allows it, else the camera brings its own
    void followCameraControlScheme();

    // after /camera clear
    void dropCameraControlScheme();

    InputState &getInputState() {
        return mInputState;
    }

    // the script chat decorations: name prefix and suffix around the author, a prefix before the message
    struct ChatStyle {
        std::string mNamePrefix;
        std::string mNameSuffix;
        std::string mMessagePrefix;
    };

    ChatStyle &getChatStyle() {
        return mChatStyle;
    }

    const InputState &getInputState() const {
        return mInputState;
    }

    bool hasSimulatedVelocity() const {
        return mHasSimulatedVelocity;
    }

    const Vector3f &getSimulatedVelocity() const {
        return mSimulatedVelocity;
    }

    void setSimulatedVelocity(const Vector3f &velocity) {
        mSimulatedVelocity = velocity;
        mHasSimulatedVelocity = true;
    }

    void clearSimulatedVelocity() {
        mHasSimulatedVelocity = false;
    }

    bool hasSimulatedPosition() const {
        return mHasSimulatedPosition;
    }

    const Vector3f &getSimulatedPosition() const {
        return mSimulatedPosition;
    }

    void setSimulatedPosition(const Vector3f &position) {
        mSimulatedPosition = position;
        mHasSimulatedPosition = true;
        mHasSimulatedGround = false;
    }

    void clearSimulatedPosition() {
        mHasSimulatedPosition = false;
        mHasSimulatedGround = false;
    }

    bool hasSimulatedGround() const {
        return mHasSimulatedGround;
    }

    bool isSimulatedOnGround() const {
        return mSimulatedOnGround;
    }

    void setSimulatedOnGround(bool onGround) {
        mSimulatedOnGround = onGround;
        mHasSimulatedGround = true;
    }

    // the box the replay ended on: rebuilt from the feet, a box clamped against a wall at x = 1 comes back at
    // 0.99999995 and stands on the corner of the block beside it
    void setSimulatedBox(const AxisAlignedBB &box, const Vector3f &feet) {
        mSimulatedBox = box;
        mSimulatedBoxFeet = feet;
        mHasSimulatedBox = true;
    }

    bool findSimulatedBox(const Vector3f &feet, float height, AxisAlignedBB &box) const {
        if (!mHasSimulatedBox || feet.x != mSimulatedBoxFeet.x || feet.y != mSimulatedBoxFeet.y
            || feet.z != mSimulatedBoxFeet.z || std::fabs(mSimulatedBox.mMaxY - mSimulatedBox.mMinY - height) > 1.0e-4f)
            return false;
        box = mSimulatedBox;
        return true;
    }

    DepenetrationComponent &getCollisionRecovery();

    // how far it has charged the jump of its mount
    JumpRidingScaleComponent &getJumpRidingScale();

    void clearMovementSimulation() {
        mHasSimulatedBox = false;
        mMovementValidator.reset();
        mHasSimulatedVelocity = false;
        mHasSimulatedPosition = false;
        mHasSimulatedGround = false;
        mPendingKnockbacks.clear();
        mSimulatedSneaking = false;
        mSimulatedCrawling = false;
        mSimulatedSwimming = false;
        mHasSupportingBlock = false;
    }

    PlayerMovementValidator &getMovementValidator() {
        return mMovementValidator;
    }

    SwimAmountComponent &getSwimAmount() {
        return *mSwimAmount;
    }

    SneakingComponent &getSneakSpeed() {
        return *mSneaking;
    }

    bool hasSupportingBlock() const {
        return mHasSupportingBlock;
    }

    const Vector3i &getSupportingBlock() const {
        return mSupportingBlock;
    }

    void setSupportingBlock(const Vector3i &position) {
        mSupportingBlock = position;
        mHasSupportingBlock = true;
    }

    void clearSupportingBlock() {
        mHasSupportingBlock = false;
    }

    bool isSimulatedSneaking() const {
        return mSimulatedSneaking;
    }

    bool isSimulatedCrawling() const {
        return mSimulatedCrawling;
    }

    bool isSimulatedSwimming() const {
        return mSimulatedSwimming;
    }

    void setSimulatedSwimming(bool swimming) {
        mSimulatedSwimming = swimming;
    }

    void setSimulatedPose(bool sneaking, bool crawling) {
        mSimulatedSneaking = sneaking;
        mSimulatedCrawling = crawling;
    }

    int32_t getJumpDelay() const {
        return mJumpDelay;
    }

    void setJumpDelay(int32_t ticks) {
        mJumpDelay = ticks;
    }

    bool takeKnockback(int64_t inputTick, Vector3f &out) {
        auto next = mPendingKnockbacks.begin();
        while (next != mPendingKnockbacks.end() && next->mAfterTick < inputTick)
            ++next;
        if (next == mPendingKnockbacks.begin())
            return false;
        // skipped inputs can leave several pushes due together. the last velocity wins
        out = (next - 1)->mMotion;
        mPendingKnockbacks.erase(mPendingKnockbacks.begin(), next);
        return true;
    }

    // motion due on this input tick or an earlier one (applyServerMotion)
    bool takeServerMotion(int64_t inputTick, Vector3f &out) {
        if (!mHasPendingServerMotion || inputTick < mPendingServerMotionTick)
            return false;
        out = mPendingServerMotion;
        mHasPendingServerMotion = false;
        return true;
    }

    // what a push adds to: a server motion the next input has yet to take, else the replayed velocity
    Vector3f getVelocityToPush() const {
        if (!mHasSimulatedVelocity)
            return getMotion();
        return mHasPendingServerMotion ? mPendingServerMotion : mSimulatedVelocity;
    }

    void scheduleKnockback(const Vector3f &motion) {
        mAcknowledgements.add([this, motion, teleport = mTeleportCount]() {
            if (teleport != mTeleportCount)
                return;
            // inputs received before the reply still describe movement before the hit
            const int64_t after = mMovementInputs.lastReceivedTick();
            if (!mPendingKnockbacks.empty() && mPendingKnockbacks.back().mAfterTick == after)
                mPendingKnockbacks.back().mMotion = motion;
            else
                mPendingKnockbacks.push_back({after, motion});
        });
    }

    // the push its client was just sent, shown to the others at once when its ping would hold it back
    void predictKnockback(ServerNetworkHandler &owner);

    PredictedKnockback &getPredictedKnockback() {
        return mPredictedKnockback;
    }

    // feet, where the other players see it: its position unless a push is predicted
    Vector3f getShownPosition() const {
        return mPredictedKnockback.isActive() ? mPredictedKnockback.getPosition() : getPosition();
    }

    PlayerAcknowledgements &getAcknowledgements() {
        return mAcknowledgements;
    }

    void awaitMovementChange() {
        mPendingMovementChanges++;
        mAcknowledgements.add([this]() {
            if (mPendingMovementChanges > 0)
                mPendingMovementChanges--;
        });
    }

    bool hasPendingMovementChange() const {
        return mPendingMovementChanges > 0;
    }

    // a client acks a movement change within a round trip; one holding the ack back would move unchecked until the
    // timeout: the simulation resumes after a bounded number of inputs
    bool skipsForPendingMovementChange() {
        if (!hasPendingMovementChange()) {
            mInputsWhilePending = 0;
            return false;
        }
        return ++mInputsWhilePending <= MAX_INPUTS_WHILE_PENDING;
    }

    void setFlying(bool flying) {
        if (mAbilities->mFlying == flying)
            return;

        resetFallDistance();
        mAbilities->mFlying = flying;
    }

    CommandPermission getCommandPermission() const {
        return mOpLevel;
    }

    int64_t getFirstPlayed() const {
        return mFirstPlayed;
    }

    void setFirstPlayed(int64_t firstPlayed) {
        mFirstPlayed = firstPlayed;
    }

    PlayerInventory &getInventory() {
        return mInventory;
    }

    const PlayerInventory &getInventory() const {
        return mInventory;
    }

    // the armor worn under a hit; the amount is the damage before any protection
    void wearArmor(ServerNetworkHandler &owner, float amount, const ActorDamageSource &source);

    void recordHurtBy(uint64_t runtimeId, int64_t tick) {
        mLastHurtByRuntimeId = runtimeId;
        mLastHurtByTick = tick;
    }

    void recordAttacked(uint64_t runtimeId, int64_t tick) {
        mLastAttackedRuntimeId = runtimeId;
        mLastAttackedTick = tick;
    }

    uint64_t getLastHurtByRuntimeId() const {
        return mLastHurtByRuntimeId;
    }

    int64_t getLastHurtByTick() const {
        return mLastHurtByTick;
    }

    uint64_t getLastAttackedRuntimeId() const {
        return mLastAttackedRuntimeId;
    }

    int64_t getLastAttackedTick() const {
        return mLastAttackedTick;
    }

    std::unordered_map<std::string, DynamicPropertyValue> &getDynamicProperties() {
        return mDynamicPropertiesComponent->mValues;
    }

    ActorPropertyValues &getPropertyValues() {
        return mPropertyComponent->mValues;
    }

    const ActorPropertyValues &getPropertyValues() const {
        return mPropertyComponent->mValues;
    }

    const PlayerDefinition &getDefinition() const {
        return mDefinition;
    }

    void addComponentGroup(const std::string &group);

    void removeComponentGroup(const std::string &group);

    // a component for this player alone, as MobActor::giveComponent
    bool giveComponent(const std::string &name, const std::string &text);

    bool takeComponentBack(const std::string &name);

    // the attributes a player starts with, as its definition sets them
    void initializeAttributes();

    // the components of its definition that act by themselves
    void tickDefinition(ServerNetworkHandler &owner);

    // a behavior pack's player.json replaces the vanilla properties
    static const std::vector<ActorPropertyDescription> *getPropertySchema();

    EntityProperties getNetworkProperties() const;

    // one arm swing a tick for the viewers, however many hits the client sends in it
    bool claimArmSwing(int64_t tick) {
        if (mLastArmSwingTick == tick)
            return false;
        mLastArmSwingTick = tick;
        return true;
    }

    // the viewers are told of the held item once at the end of the tick
    void markHeldItemChanged() {
        mHeldItemChanged = true;
    }

    bool takeHeldItemChanged() {
        return std::exchange(mHeldItemChanged, false);
    }

    InventoryManager &getInventoryManager() {
        return mInventoryManager;
    }

    const InventoryManager &getInventoryManager() const {
        return mInventoryManager;
    }

    PacketSender *getPacketSender() const {
        return mSender;
    }

    void setEffectsNetworkReady(bool ready) {
        mEffectsNetworkReady = ready;
    }

    PlayerRecipeUnlocks &getRecipeUnlocks() {
        return mUnlockedRecipes->mUnlocks;
    }

    const PlayerRecipeUnlocks &getRecipeUnlocks() const {
        return mUnlockedRecipes->mUnlocks;
    }

    PlayerAchievements &getAchievements() {
        return mAchievements;
    }

    PlayerBossBars &getBossBars() {
        return mBossBars;
    }

    PlayerScoreboard &getPersonalScoreboard() {
        return mPersonalScoreboard;
    }

    DebugHud &getDebugHud() {
        return mDebugHud;
    }

    PlayerRaidState &getRaidState() {
        return mRaidState;
    }

    // only the first application's position is kept, until the raid it starts
    void gainRaidOmenAt(const Vector3i &position);

    std::optional<Vector3i> takeRaidOmenPosition();

    void syncEffects();

    Tag saveNbt(const std::string &levelName) const;

    void loadNbt(const Tag &data, const PacketCodecContext &context);

    void sendMessage(const std::string &message);

    void sendTranslation(const std::string &key, const std::vector<std::string> &parameters = {});

    // in the player's language: the client translates the vanilla keys, the server the others
    void sendTranslatable(const Translatable &translatable);

    void sendTip(const std::string &message);

    void sendPopup(const std::string &message);

    void sendTitle(const std::string &title, const std::string &subtitle = "", int32_t fadeInTime = 10,
                   int32_t stayTime = 70, int32_t fadeOutTime = 20);

    void sendTitleText(const std::string &text, bool json = false);

    void sendSubtitle(const std::string &text, bool json = false);

    void sendActionBar(const std::string &text, bool json = false);

    void setTitleTimes(int32_t fadeInTime, int32_t stayTime, int32_t fadeOutTime);

    void clearTitle();

    static const int HUD_ELEMENT_COUNT = 13;

    // no elements means all of them
    void setHudVisibility(bool hidden, const std::vector<int32_t> *elements = nullptr);

    // ClientInputLocks: one bit per InputPermissionCategory value, set when locked; true when it changed
    bool setInputLocked(int32_t category, bool locked);

    bool isInputLocked(int32_t category) const {
        return category >= 0 && category < 32 && (mInputLock->mLocks & (1u << category)) != 0;
    }

    bool isHudElementHidden(int32_t element) const {
        return element >= 0 && element < HUD_ELEMENT_COUNT && mHiddenHudElements[element];
    }

    void resetTitle();

    bool hasPendingMove() const {
        return mHasPendingMove;
    }

    const Vector3f &getPendingMovePosition() const {
        return mPendingMovePosition;
    }

    const Vector3f &getPendingMoveRotation() const {
        return mPendingMoveRotation;
    }

    void queueMove(const Vector3f &position, const Vector3f &rotation) {
        mPendingMovePosition = position;
        mPendingMoveRotation = rotation;
        mHasPendingMove = true;
    }

    void clearPendingMove() {
        mHasPendingMove = false;
    }

    int64_t getItemUseStartTick() const {
        return mItemInUse->mStartTick;
    }

    void setItemUseStartTick(int64_t tick) {
        mItemInUse->mStartTick = tick;
        mItemInUse->mStartTime = std::chrono::steady_clock::now();
    }

    std::chrono::steady_clock::duration getItemUseTime() const {
        return std::chrono::steady_clock::now() - mItemInUse->mStartTime;
    }

    // the slot, hand and item a use started with
    void setItemUseSource(int slot, const ItemStack &item, bool offhand, int32_t durationTicks) {
        mItemInUse->mSlot = slot;
        mItemInUse->mItem = item;
        mItemInUse->mOffhand = offhand;
        mItemInUse->mDurationTicks = durationTicks;
    }

    int32_t getItemUseDuration() const {
        return mItemInUse->mDurationTicks;
    }

    bool isItemUseOffhand() const {
        return mItemInUse->mOffhand;
    }

    // a use the client started itself, before the server heard of it
    bool isItemUseClientStarted() const {
        return mItemInUse->mClientStarted;
    }

    void setItemUseClientStarted(bool started) {
        mItemInUse->mClientStarted = started;
    }

    int getItemUseSlot() const {
        return mItemInUse->mSlot;
    }

    const ItemStack &getItemUseItem() const {
        return mItemInUse->mItem;
    }

    const ExhaustionComponent &getExhaustionCosts() const {
        return *mExhaustionCosts;
    }

    ChunkStreamState &getChunkStreamState() {
        return mChunkStreamState;
    }

    bool isWatchingEndCredits() const;

    void setWatchingEndCredits(bool watching);

    bool hasSeenEndCredits() const {
        return mSeenEndCredits;
    }

    void markEndCreditsSeen() {
        mSeenEndCredits = true;
    }

    bool isAwaitingDimensionAck() const {
        return mAwaitingDimensionAck;
    }

    void setAwaitingDimensionAck(bool awaiting) {
        if (awaiting) {
            mMovementInputs.clearPending();
            clearMovementSimulation();
        }
        mAwaitingDimensionAck = awaiting;
    }

    void consumeOneHeldItem();

    BrushEffectsCooldownComponent &getBrushCooldown();

    bool isSleeping() const;

    // ticks since the player last slept: past three days, phantoms may spawn above it
    int32_t getTimeSinceRest() const {
        return mInsomnia->mTicks;
    }

    void setTimeSinceRest(int32_t ticks) {
        mInsomnia->mTicks = ticks;
    }

    // one tick more awake; back to 1 asleep or with doinsomnia off; a spectator's stays as it is
    void tickInsomnia(bool doInsomnia) {
        if (isSpectator())
            return;
        mInsomnia->mTicks = doInsomnia && !isSleeping() ? mInsomnia->mTicks + 1 : 1;
    }

    const Vector3i &getSleepingPosition() const {
        return mSleepingPosition;
    }

    void setSleeping(const Vector3i &position);

    void clearSleeping();

    // actor data 133, the position before lying down
    const Vector3f &getBedEnterPosition() const {
        return mBedEnterPosition;
    }

    void setBedEnterPosition(const Vector3f &position) {
        mBedEnterPosition = position;
    }

    // whether another container the player clicked is worth looking for: a refusal costs hundreds of rays, and no one
    // clicks this many in a tick, even after a burst
    bool mayLookForContainer(int64_t tick) {
        if (mContainerLookTick != tick) {
            mContainerLookTick = tick;
            mContainerLooks = 0;
        }
        return ++mContainerLooks <= MAX_CONTAINER_LOOKS_PER_TICK;
    }

    // no lying down before this tick of the server
    int64_t getNextSleepTick() const {
        return mNextSleepTick;
    }

    void setNextSleepTick(int64_t tick) {
        mNextSleepTick = tick;
    }

    void resetSleepCounter() {
        mSleepCounter->mTicks = 0;
    }

    void tickSleepCounter() {
        if (mSleepCounter->mTicks < DEEP_SLEEP_TICKS)
            mSleepCounter->mTicks++;
    }

    bool isSleepingLongEnough() const {
        return isSleeping() && mSleepCounter->mTicks >= DEEP_SLEEP_TICKS;
    }

    bool hasSpawnPoint() const {
        return mHasSpawnPoint;
    }

    const Vector3i &getSpawnPoint() const {
        return mSpawnPoint;
    }

    // a bed only counts in the world it was placed in
    const std::string &getSpawnWorld() const {
        return mSpawnWorld;
    }

    // where the player stood when the spawn point was set (SpawnX/Y/Z): an anchor respawns around it
    const Vector3i &getSpawnStandPosition() const {
        return mSpawnStandPosition;
    }

    DimensionType getSpawnDimension() const {
        return mSpawnDimension;
    }

    // false for a spawn set by command: no bed or anchor has to hold it
    bool hasSpawnBlock() const {
        return mHasSpawnBlock;
    }

    void setSpawnPoint(const Vector3i &position, const Vector3i &standPosition, DimensionType dimension,
                       const std::string &world) {
        mHasSpawnPoint = true;
        mHasSpawnBlock = true;
        mSpawnPoint = position;
        mSpawnStandPosition = standPosition;
        mSpawnDimension = dimension;
        mSpawnWorld = world;
    }

    // /spawnpoint keeps the position and dimension, clears the block
    void setSpawnPosition(const Vector3i &standPosition, DimensionType dimension, const std::string &world) {
        setSpawnPoint(standPosition, standPosition, dimension, world);
        mHasSpawnBlock = false;
    }

    // floor x and z, ceil of the feet
    Vector3i getSpawnStandPositionHere() const;

    void clearSpawnPoint() {
        mHasSpawnPoint = false;
    }

    int32_t getTicksSinceInAir() const {
        return mTicksSinceInAir;
    }

    void tickGroundTracking() {
        if (isOnGround())
            mTicksSinceInAir++;
        else
            mTicksSinceInAir = 0;
    }

    void startSpinAttack(ServerNetworkHandler &owner);

    void tickSpinAttack(ServerNetworkHandler &owner);

    bool isArmorHidden() const {
        return mArmorHidden;
    }

    void setArmorHidden(bool hidden) {
        mArmorHidden = hidden;
    }

    // 0 when the hidden armor is not shown after a hit
    int64_t getArmorRevealEndTick() const {
        return mArmorRevealEndTick;
    }

    void setArmorRevealEndTick(int64_t tick) {
        mArmorRevealEndTick = tick;
    }

    bool isAwaitingConsumableRelease() const {
        return mAwaitingConsumableRelease;
    }

    void setAwaitingConsumableRelease() {
        mAwaitingConsumableRelease = true;
    }

    void clearAwaitingConsumableRelease() {
        mAwaitingConsumableRelease = false;
    }

    // the flags the player's own client holds: the last ones sent to it, with what it changed itself since
    const ActorFlags &getClientFlags() const {
        return mClientFlags;
    }

    // the width and height last sent to the player's own client, which never works them out itself
    const std::pair<float, float> &getClientBodySize() const {
        return mClientBodySize;
    }

    void setClientBodySize(float width, float height) {
        mClientBodySize = {width, height};
    }

    void setClientFlags(const ActorFlags &flags) {
        mClientFlags = flags;
    }

    void setClientFlag(ActorFlag flag, bool value) {
        mClientFlags.set(flag, value);
    }

    bool hasItemCooldown(const ItemStack &item, int64_t currentTick) const;

    int getItemCooldownRemaining(const ItemStack &item, int64_t currentTick) const;

    void startItemCooldown(const ItemStack &item, int64_t currentTick, int ticks = 0);

    // a category without a namespace is a minecraft one
    int getCooldownRemaining(const std::string &category, int64_t currentTick) const;

    void startCooldown(const std::string &category, int64_t currentTick, int ticks);

    void tickItemCooldowns(int64_t currentTick);

    void saveItemCooldowns(Tag &data, int64_t currentTick) const;

    void loadItemCooldowns(const Tag &data, int64_t currentTick);

    void syncItemCooldowns(int64_t currentTick);

    // a catalyst takes what this death drops, unless the inventory is kept or nothing would drop
    int32_t takeDeathExperience(ServerNetworkHandler &owner) override;

    bool isDeathExperienceTaken() const {
        return mDeathExperienceTaken;
    }

    // a respawned player can feed a catalyst again
    void clearSculkCatalystState();

    WardenSpawnTracker &getWardenSpawnTracker() {
        return mWardenTracker->mTracker;
    }

    bool hasLastRightClick() const {
        return mHasLastRightClick;
    }

    const Vector3i &getLastRightClickBlockPosition() const {
        return mLastRightClickBlockPosition;
    }

    int32_t getLastRightClickFace() const {
        return mLastRightClickFace;
    }

    const Vector3f &getLastRightClickPlayerPosition() const {
        return mLastRightClickPlayerPosition;
    }

    const Vector3f &getLastRightClickPosition() const {
        return mLastRightClickPosition;
    }

    uint64_t getLastRightClickTimeMicros() const {
        return mLastRightClickTimeMicros;
    }

    bool canRetryHeldPlacement() const {
        return mCanRetryHeldPlacement;
    }

    void allowHeldPlacementRetry() {
        mCanRetryHeldPlacement = true;
    }

    void recordRightClick(const Vector3i &blockPosition, int32_t face, const Vector3f &playerPosition,
                          const Vector3f &clickPosition, uint64_t timeMicros, bool duplicate) {
        mHasLastRightClick = true;
        if (!duplicate)
            mCanRetryHeldPlacement = false;
        mLastRightClickBlockPosition = blockPosition;
        mLastRightClickFace = face;
        mLastRightClickPlayerPosition = playerPosition;
        mLastRightClickPosition = clickPosition;
        mLastRightClickTimeMicros = timeMicros;
    }

    static constexpr int MAX_AIR_SUPPLY = 400;

    static constexpr std::chrono::milliseconds POST_TELEPORT_GRACE{1000};

    void markTeleported() {
        mMovementInputs.clearPending();
        clearMovementSimulation();
        mPredictedKnockback.cancel();
        mLastTeleport = std::chrono::steady_clock::now();
        awaitMovementChange();
        const uint64_t teleport = ++mTeleportCount;
        _setAwaitingTeleport(true);
        mSettlingAfterTeleport = true;
        mAcknowledgements.add([this, teleport]() {
            if (mTeleportCount == teleport)
                _setAwaitingTeleport(false);
        });
    }

    // inputs sent before the client took the teleport still carry the old position: they must not move the player
    // back; bounded by the grace in case the ack never comes
    bool isAwaitingTeleport() const;

    // the client holds still after a teleport, gravity included, until it has built the chunk it landed in;
    // replaying that wait as a fall corrects a client that can't move and kicks it as a disabler. Until it first
    // moves, inputs at the teleport position aren't replayed; bounded so standing there can't last
    static constexpr std::chrono::milliseconds TELEPORT_SETTLE_LIMIT{10000};

    bool isSettlingAfterTeleport() const {
        return mSettlingAfterTeleport && std::chrono::steady_clock::now() - mLastTeleport < TELEPORT_SETTLE_LIMIT;
    }

    void finishTeleportSettle() {
        mSettlingAfterTeleport = false;
    }

    bool changedSkinWithin(int seconds) const {
        return mHasChangedSkin && std::chrono::steady_clock::now() - mLastSkinChange < std::chrono::seconds(seconds);
    }

    void markSkinChanged() {
        mHasChangedSkin = true;
        mLastSkinChange = std::chrono::steady_clock::now();
    }

    // movement costs no food for a second after a teleport
    bool wasRecentlyTeleported() const {
        return std::chrono::steady_clock::now() - mLastTeleport < POST_TELEPORT_GRACE;
    }

    int getAirSupply() const {
        return mBreathable->mAirSupply;
    }

    void setAirSupply(int airSupply) {
        mBreathable->mAirSupply = airSupply;
    }

    void resetAirSupply() {
        mBreathable->mAirSupply = MAX_AIR_SUPPLY;
    }

    int getTurtleHelmetTicks() const {
        return mTurtleHelmetTicks;
    }

    void setTurtleHelmetTicks(int ticks) {
        mTurtleHelmetTicks = ticks;
    }

    bool isBreakingBlock() const {
        return mIsBreakingBlock;
    }

    const Vector3i &getBreakingBlockPosition() const {
        return mBreakingBlockPosition;
    }

    int32_t getBreakingFace() const {
        return mBreakingFace;
    }

    void setBreakingFace(int32_t face) {
        mBreakingFace = face;
    }

    bool hasLastBlockAttacked() const {
        return mHasLastBlockAttacked;
    }

    const Vector3i &getLastBlockAttacked() const {
        return mLastBlockAttacked;
    }

    void setLastBlockAttacked(const Vector3i &position) {
        mHasLastBlockAttacked = true;
        mLastBlockAttacked = position;
    }

    void clearLastBlockAttacked() {
        mHasLastBlockAttacked = false;
    }

    double getBreakProgress() const {
        return mBreakProgress;
    }

    bool hasCompletedBreakProgress() const {
        // thirty additions of 1/30 land just below one
        return mBreakProgress >= 1.0 - 1e-12;
    }

    double getBreakSpeed() const {
        return mBreakSpeed;
    }

    int64_t getBreakStartTick() const {
        return mBreakStartTick;
    }

    void addBreakProgress(double amount) {
        mBreakProgress += amount;
    }

    void setBreakSpeed(double speed) {
        mBreakSpeed = speed;
    }

    void startBreakingBlock(const Vector3i &position, int32_t face, double speed, int64_t startTick = 0) {
        mIsBreakingBlock = true;
        mBreakingBlockPosition = position;
        mBreakingFace = face;
        mBreakSpeed = speed;
        mBreakProgress = 0.0;
        mBreakingFxTicker = 0;
        mBreakStartTick = startTick;
    }

    void stopBreakingBlock() {
        mIsBreakingBlock = false;
        mBreakSpeed = 0.0;
        mBreakProgress = 0.0;
        mBreakStartTick = 0;
    }

    int getBreakingFxTicker() {
        return mBreakingFxTicker++;
    }

    ServerPlayerMovementComponent &getMovementInputs() {
        return mMovementInputs;
    }

    const ServerPlayerMovementComponent &getMovementInputs() const {
        return mMovementInputs;
    }

    bool hasSeenNonZeroClientTick() const {
        return mSawNonZeroClientTick;
    }

    void markNonZeroClientTickSeen() {
        mSawNonZeroClientTick = true;
    }

    const std::unordered_set<int64_t> &getSentChunks() const {
        return mSentChunks;
    }

    void rememberSentChunk(int64_t column) {
        if (mSentChunks.insert(column).second)
            mItemViewChunksDirty = true;
        mShownBlocks.forgetColumn(column);
    }

    bool forgetSentChunk(int64_t column) {
        if (mSentChunks.erase(column) == 0)
            return false;
        mItemViewChunksDirty = true;
        return true;
    }

    std::unordered_set<int64_t>::const_iterator forgetSentChunk(std::unordered_set<int64_t>::const_iterator column) {
        mItemViewChunksDirty = true;
        mShownBlocks.forgetColumn(*column);
        return mSentChunks.erase(column);
    }

    // what plugins showed this client in place of the world's blocks: its own movement collides with these
    ShownBlocks &getShownBlocks() {
        return mShownBlocks;
    }

    const ShownBlocks &getShownBlocks() const {
        return mShownBlocks;
    }

    std::unordered_set<uint64_t> &getVisibleActors() {
        return mVisibleActors;
    }

    // the other players this client has spawned
    bool hidesPlayer(const ServerPlayer &target) const {
        return !mHiddenPlayers.empty() && mHiddenPlayers.contains(target.getUuid());
    }

    void setPlayerHidden(const ServerPlayer &target, bool hidden) {
        if (hidden)
            mHiddenPlayers.insert(target.getUuid());
        else
            mHiddenPlayers.erase(target.getUuid());
    }

    std::unordered_set<uint64_t> &getVisiblePlayers() {
        return mVisiblePlayers;
    }

    const std::vector<ServerPlayer *> &getViewers() const {
        return mViewers;
    }

    void addViewer(ServerPlayer *viewer) {
        if (viewer == nullptr || viewer == this)
            return;
        if (std::find(mViewers.begin(), mViewers.end(), viewer) == mViewers.end())
            mViewers.push_back(viewer);
    }

    void removeViewer(const ServerPlayer *viewer) {
        for (size_t i = 0; i < mViewers.size(); ++i) {
            if (mViewers[i] == viewer) {
                mViewers[i] = mViewers.back();
                mViewers.pop_back();
                return;
            }
        }
    }

    void clearViewers() {
        mViewers.clear();
    }

    bool hasMovedSinceBroadcast() const {
        const Vector3f pos = getShownPosition();
        const Vector3f rot = getRotation();
        const float dx = pos.x - mBroadcastPosition.x;
        const float dy = pos.y - mBroadcastPosition.y;
        const float dz = pos.z - mBroadcastPosition.z;
        if (dx * dx + dy * dy + dz * dz > 1.0e-6f)
            return true;
        const float drx = rot.x - mBroadcastRotation.x;
        const float dry = rot.y - mBroadcastRotation.y;
        const float drz = rot.z - mBroadcastRotation.z;
        return drx * drx + dry * dry + drz * drz > 0.0625f;
    }

    void markMoveBroadcast() {
        mBroadcastPosition = getShownPosition();
        mBroadcastRotation = getRotation();
    }

    size_t getSentChunkCount() const {
        return mSentChunkCount;
    }

    void addSentChunkCount(size_t count) {
        mSentChunkCount += count;
    }

    // the first spawn status is sent: the client leaves its loading screen
    bool mayEnterWorld() const {
        return mMayEnterWorld;
    }

    void allowEntry() {
        mMayEnterWorld = true;
    }

    bool hasSpawnChunksReady() const {
        return mSpawnChunksReady;
    }

    void setSpawnChunksReady(bool ready) {
        mSpawnChunksReady = ready;
    }

    bool hasChunkPosition() const {
        return mHasChunkPosition;
    }

    int32_t getLastChunkX() const {
        return mLastChunkX;
    }

    int32_t getLastChunkZ() const {
        return mLastChunkZ;
    }

    void setLastChunkPosition(int32_t chunkX, int32_t chunkZ) {
        mLastChunkX = chunkX;
        mLastChunkZ = chunkZ;
        mHasChunkPosition = true;
    }

    void resetChunkStreaming() {
        mSentChunks.clear();
        mShownBlocks.clear();
        mItemView.mValid = false;
        mSentChunkCount = 0;
        mSpawnChunksReady = false;
        mHasChunkPosition = false;
    }

    // up long enough to stop a hit
    bool isBlockingWithShield() const;

    void tickShield(ServerNetworkHandler &owner);

    // the arm swings: the shield goes down for as long
    void lowerShieldForSwing() {
        mSwingTicks = SWING_TICKS;
    }

    // damage before the difficulty; false when the hit goes through, a piercing bolt after wearing the shield
    bool blockWithShield(ServerNetworkHandler &owner, float damage, const ActorDamageSource &source);

protected:
    void _copyComponentsTo(entt::handle destination) const override;

    void _bindComponents() noexcept override;

private:
    void _followDefinitionScale();

    float _applyAttackerModifiers(float damage) const;

    bool _isCriticalHit() const;

    bool _isFacing(ServerNetworkHandler &owner, const Vector3f &targetFeet, float width, float height) const;

    // whether this player can hit the victim from here, where its own client was showing it
    bool _canReach(ServerNetworkHandler &owner, const ServerPlayer &victim) const;

    // the plugin attack before event; true when it cancelled the attack
    bool _attackCancelled(ServerNetworkHandler &owner, Actor &target);

    void _reportAttackSwing(ServerNetworkHandler &owner);

    size_t _hitSpinTargets(ServerNetworkHandler &owner);

    void _emitHitEntity(ServerNetworkHandler &owner, Actor &target);

    bool _attackProjectile(ServerNetworkHandler &owner, ServerActor &target, bool checkReach);

    void _setAwaitingTeleport(bool awaiting);

    // the offhand's first, null without one
    const ItemStack *_findShield() const;

    bool _shouldRaiseShield(int64_t currentTick) const;

    // true when it wore
    bool _damageShield(ServerNetworkHandler &owner, float damage);

    static const int MAX_PACK_CHUNK_REQUESTS = 3;

    NetworkIdentifier mId;
    std::string mForwardedAddress;
    friend class LoginHandler;
    std::shared_ptr<PendingPlayerLogin> mPendingLogin;
    LoginState mLoginState;
    std::unordered_map<std::string, int> mPackChunkRequests;
    std::shared_ptr<const ResourcePackOffer> mResourcePackOffer;
    std::shared_ptr<const ProtocolCodec> mCodec;
    std::string mName;
    std::optional<std::string> mPluginNameTag;
    std::string mScoreTag;
    UserEntityIdentifierComponent *mIdentity = nullptr;
    DynamicPropertiesComponent *mDynamicPropertiesComponent;
    PropertyComponent *mPropertyComponent;
    int64_t mLastArmSwingTick = -1000;
    bool mHeldItemChanged = false;
    int mBuildPlatform = -1;
    bool mClientSideGenerationCompatible = false;
    bool mProfanityFilterEnabled = true;
    int mTextFilteringDebugTimeout = 0;
    float mServerBuildRatio = 1.0f;
    int32_t mMapNameIndex = 0;
    MapRequestQueue mMapRequests;
    std::string mLocale;
    ItemInUseComponent *mItemInUse = nullptr;
    ExhaustionComponent *mExhaustionCosts = nullptr;
    int32_t mSpinAttackTicks = 0;
    ChunkStreamState mChunkStreamState;
    bool mAwaitingDimensionAck = false;
    bool mSeenEndCredits = false;
    static constexpr int16_t DEEP_SLEEP_TICKS = 100;
    static constexpr int MAX_CONTAINER_LOOKS_PER_TICK = 20;

    InsomniaComponent *mInsomnia = nullptr;
    SleepCounterComponent *mSleepCounter = nullptr;
    Vector3i mSleepingPosition;
    Vector3f mBedEnterPosition;
    int64_t mNextSleepTick = 0;
    int64_t mContainerLookTick = -1;
    int mContainerLooks = 0;
    bool mHasSpawnPoint = false;
    bool mHasSpawnBlock = false;
    Vector3i mSpawnPoint;
    Vector3i mSpawnStandPosition;
    DimensionType mSpawnDimension = DimensionType::Overworld;
    std::string mSpawnWorld;
    int32_t mTicksSinceInAir = 0;
    bool mAwaitingConsumableRelease = false;
    ActorFlags mClientFlags;
    std::pair<float, float> mClientBodySize{0.0f, 0.0f};
    bool mArmorHidden = false;
    int64_t mArmorRevealEndTick = 0;
    bool mHasLastRightClick = false;
    bool mCanRetryHeldPlacement = false;
    Vector3i mLastRightClickBlockPosition;
    int32_t mLastRightClickFace = 0;
    Vector3f mLastRightClickPlayerPosition;
    Vector3f mLastRightClickPosition;
    uint64_t mLastRightClickTimeMicros = 0;
    BreathableComponent *mBreathable = nullptr;
    int mTurtleHelmetTicks = 0;
    std::chrono::steady_clock::time_point mLastTeleport{};
    std::chrono::steady_clock::time_point mLastSkinChange{};
    bool mHasChangedSkin = false;
    bool mHasPendingMove = false;
    Vector3f mPendingMovePosition;
    Vector3f mPendingMoveRotation;
    bool mIsBreakingBlock = false;
    Vector3i mBreakingBlockPosition;
    int32_t mBreakingFace = 0;
    double mBreakProgress = 0.0;
    double mBreakSpeed = 0.0;
    int64_t mBreakStartTick = 0;
    int mBreakingFxTicker = 0;
    bool mHasLastBlockAttacked = false;
    Vector3i mLastBlockAttacked;
    ServerPlayerMovementComponent mMovementInputs;
    PlayerMovementValidator mMovementValidator;
    bool mSawNonZeroClientTick = false;
    std::unordered_set<int64_t> mSentChunks;
    ShownBlocks mShownBlocks;
    std::unordered_set<uint64_t> mVisibleActors;
    friend class ItemActorHandler;
    struct ItemView {
        static constexpr int32_t RADIUS = 4;
        static constexpr int32_t WIDTH = 2 * RADIUS + 1;

        uint32_t mWorld = 0;
        DimensionType mDimension = DimensionType::Overworld;
        int32_t mChunkX = 0;
        int32_t mChunkZ = 0;
        std::bitset<WIDTH * WIDTH> mSentColumns;
        bool mValid = false;

        bool operator==(const ItemView &) const = default;
    };
    ItemView mItemView;
    bool mItemViewChunksDirty = true;
    std::unordered_set<uint64_t> mVisiblePlayers;
    // reverse of mVisiblePlayers: viewers that currently have this player spawned
    std::vector<ServerPlayer *> mViewers;
    std::unordered_set<std::string> mHiddenPlayers;
    struct ActorViewState {
        uint32_t mWorld = 0;
        DimensionType mDimension = DimensionType::Overworld;
        int32_t mChunkX = 0;
        int32_t mChunkZ = 0;
        uint64_t mIndexSerial = 0;
        size_t mVisibleCount = 0;
        uint32_t mSentChunkCount = 0;
        bool mValid = false;
    };
    ActorViewState mActorView;
    friend class ServerNetworkHandler;
    Vector3f mBroadcastPosition;
    Vector3f mBroadcastRotation;
    size_t mSentChunkCount = 0;
    bool mSpawnChunksReady = false;
    bool mMayEnterWorld = false;
    int32_t mLastChunkX = 0;
    int32_t mLastChunkZ = 0;
    bool mHasChunkPosition = false;
    SerializedSkin mSkin;
    std::vector<std::pair<int, std::shared_ptr<const SharedPacket>>> mListEntryPackets;
    void _sendControlScheme(ControlScheme scheme);

    // a creative player crosses at once
    void _updatePortalTimers() {
        _setPortalTimers(PORTAL_COOLDOWN_TICKS, isCreative() ? 0 : PORTAL_WAIT_TICKS);
    }

    static constexpr int32_t PORTAL_COOLDOWN_TICKS = 10;
    static constexpr int32_t PORTAL_WAIT_TICKS = 80;
    ActorGameTypeComponent *mGameType = nullptr;
    int64_t mLastActiveTick = 0;
    static constexpr int32_t RIDE_WAIT_TICKS = 100;
    int32_t mRideWaitTicks = 0;
    int64_t mLoggedInTick = 0;
    bool mSessionInspected = false;
    JoinTraits mJoinTraits;
    Vector3f mLastInputRotation;
    int64_t mFirstPlayed = 0;
    CommandPermission mOpLevel = CommandPermission::Any;
    AbilitiesComponent *mAbilities = nullptr;
    std::optional<float> mScale;
    InputState mInputState;
    ClientDevice mClientDevice;
    CameraState mCameraState;
    FogCommandComponent *mFog = nullptr;
    std::optional<AimAssistSettings> mAimAssist;
    ChatStyle mChatStyle;
    bool mHasSimulatedVelocity = false;
    Vector3f mSimulatedVelocity;
    bool mHasSimulatedPosition = false;
    Vector3f mSimulatedPosition;
    AxisAlignedBB mSimulatedBox;
    Vector3f mSimulatedBoxFeet;
    bool mHasSimulatedBox = false;
    bool mHasSimulatedGround = false;
    bool mSimulatedOnGround = false;
    int32_t mJumpDelay = 0;
    bool mSimulatedSneaking = false;
    bool mSimulatedCrawling = false;
    bool mSimulatedSwimming = false;
    SwimAmountComponent *mSwimAmount = nullptr;
    SneakingComponent *mSneaking = nullptr;
    bool mHasSupportingBlock = false;
    Vector3i mSupportingBlock;
    PlayerAcknowledgements mAcknowledgements;
    PredictedKnockback mPredictedKnockback;
    std::shared_ptr<SimulatedPlayerController> mSimulated;
    int32_t mPendingMovementChanges = 0;
    static constexpr int32_t MAX_INPUTS_WHILE_PENDING = 20;
    bool mSettlingAfterTeleport = false;
    uint64_t mTeleportCount = 0;
    int32_t mInputsWhilePending = 0;
    struct PendingKnockback {
        int64_t mAfterTick;
        Vector3f mMotion;
    };
    std::vector<PendingKnockback> mPendingKnockbacks;
    bool mHasPendingServerMotion = false;
    Vector3f mPendingServerMotion;
    int64_t mPendingServerMotionTick = 0;
    // shared by the entity's component: references to it survive a world change
    PlayerInventory &mInventory;
    uint64_t mLastHurtByRuntimeId = 0;
    int64_t mLastHurtByTick = 0;
    uint64_t mLastAttackedRuntimeId = 0;
    int64_t mLastAttackedTick = 0;
    InventoryManager mInventoryManager;
    PacketSender *mSender;
    bool mEffectsNetworkReady = false;
    PlayerDefinition mDefinition;
    // false until the spawn event of a player with no save
    bool mDefinitionStarted = false;
    // the scale last taken from the definition: a plugin's own stays until that one changes
    float mDefinitionScale = 1.0f;
    // the base maximum the definition gave last: another one was chosen by a plugin, and is saved
    float mDefinitionMaxHealth = 20.0f;
    PlayerRaidState mRaidState;
    PlayerBossBars mBossBars;
    PlayerScoreboard mPersonalScoreboard;
    PlayerAchievements mAchievements;
    UnlockedRecipesServerComponent *mUnlockedRecipes = nullptr;
    bool mHiddenHudElements[HUD_ELEMENT_COUNT] = {};
    ClientInputLockComponent *mInputLock = nullptr;
    DebugHud mDebugHud;
    ActorItemCooldownsComponent *mCooldowns = nullptr;
    static constexpr int32_t SWING_TICKS = 6;
    int32_t mSwingTicks = 0;
    // since the shield went up
    int32_t mShieldTicks = 0;
    WardenSpawnTrackerComponent *mWardenTracker = nullptr;
    bool mDeathExperienceTaken = false;
};
