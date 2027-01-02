#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/GamePacketLimiter.h"
#include "Network/PacketRateLimiter.h"
#include "Network/PacketSender.h"
#include "Network/PingedCompatibleServer.h"
#include "Network/RakPeerHelper.h"
#include "Protocol/NetworkPacketHandler.h"
#include "Protocol/Types/AdventureSettingData.h"
#include "Protocol/Types/DataStoreTypes.h"
#include "Protocol/Types/DisconnectReason.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/ServerPerformanceWarning.h"
#include "World/Actor/Definition/KnockbackRules.h"
#include "World/Actor/Misc/TntBlastTime.h"
#include "World/Level/Dimension/Dimension.h"

#include <entt/entity/fwd.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class Actor;
class ActorDamageSource;
class AllowList;
class BanList;
class BehaviorPackManager;
class BiomeRegistry;
class Block;
class BlockDefinitionRegistry;
class BlockState;
class ChunkEncodeAhead;
class ChunkPacketCache;
class ClientProbeTracker;
class Command;
class CommandBlockUpdatePacket;
class CommandMap;
class CommandOrigin;
class CommandOriginData;
class CommandOutputMessage;
class CraftingDataPacket;
class CraftingEventPacket;
class EntityDataMap;
class EventBus;
class FallingBlock;
class FunctionManager;
class Item;
class ItemActor;
class ItemDefinitionRegistry;
class ItemNetworkIdMap;
class ItemStack;
class ItemUseTransaction;
class Level;
class LoginPacket;
class CommandLists;
class MessageChannels;
class MobActor;
class MuteList;
class NaturalSpawner;
class NetherNetInstance;
class OpList;
class PacketCodecContext;
class PacketMiddlewares;
class PlayerDataProvider;
class PlayerMovementRegistry;
class PluginManager;
class PrimedTntActor;
class Profiler;
class PropertiesSettings;
class RecipeUnlockIndex;
class ResourcePackManager;
class Scoreboard;
class ScriptEngine;
class SerializedSkin;
class ServerActor;
class ServerPlayer;
class SaveJournal;
class SaveTransaction;
class SharedPacket;
class StructureBlockUpdatePacket;
class StructureTemplateDataRequestPacket;
class VirtualContainer;
class World;
class WorldManager;
struct ActorRegistryLifetime;
struct BehaviorPack;
struct BlockClipHit;
struct CreativeItemData;
struct CreativeItemGroup;
struct DynamicPropertyValue;
struct MobEffectInstance;
struct PlayerDeathBeforeEvent;
struct ScoreboardIdentity;
struct Translatable;
enum class DamageResult;
enum class Difficulty : int;
enum class EntityEventType : int;
enum class MobEffectId : int32_t;

template <typename Event>
class EventSignal;

struct QueuedActorCommand {
    uint64_t mExecutor = 0;
    Level *mLevel = nullptr;
    Vector3f mPosition;
    Vector3f mRotation;
    std::string mCommand;
};

// packet handling spans ServerNetworkHandler*.cpp and Network/Handler; all player damage goes through hurt()
// the PlayerDimensionChangeSource of a player's dimension change
enum class DimensionChangeCause : uint8_t { Portal, TeleportCommand, PlayerRespawn, Unknown };

class ServerNetworkHandler : public NetworkHandler::Listener,
                             public NetworkPacketHandler,
                             public RakPeerHelper::IPSupportInterface,
                             public PacketSender {
public:
    enum class ModalFormOutcome { Answered, UserClosed, UserBusy, PlayerQuit };
    // the response is empty unless answered
    using ModalFormCallback = std::function<void(ServerPlayer &, const std::string &, ModalFormOutcome)>;

    // the screen-closed reasons in packet order, then the player leaving
    enum class DataDrivenScreenOutcome {
        ProgrammaticClose,
        ProgrammaticCloseAll,
        ClientCanceled,
        UserBusy,
        InvalidForm,
        PlayerLeft,
    };

    struct DataDrivenScreenCallbacks {
        // a client write the store accepted: the path inside the property and the value it now holds
        std::function<void(const std::string &, const DataStoreScalar &)> mOnWrite;
        std::function<void(DataDrivenScreenOutcome)> mOnClose;
    };

    ServerNetworkHandler(const std::string &serverName, const std::string &subName, int maxPlayers,
                         TransportLayer transport = TransportLayer::NetherNet);

    // the last tick ran with the simulation paused
    bool isSimulationPaused() const {
        return mSimulationPaused;
    }

    bool isTransportReady() const {
        return mNetworkHandler != nullptr;
    }

    ~ServerNetworkHandler() override;

    bool startServerListening(const ConnectionDefinition &definition);

    void stopServerListening();

    void tick(bool paused = false);

    // between ticks: packets of players still joining, until they spawn
    void pumpLoginEvents();

    void pumpMovementCatchup();

    void setMotd(const std::string &serverName, const std::string &subName);

    std::string getMotd() const;

    void setProtocolVersion(int protocolVersion, const std::string &gameVersion);

    void setProperties(const PropertiesSettings &properties);

    const PropertiesSettings &getProperties() const {
        return mProperties;
    }

    bool isRedstoneEnabled() const {
        return mRedstoneEnabled;
    }

    bool isMobAiEnabled() const {
        return mMobAiEnabled;
    }

    int getActivePlayerCount() const {
        std::lock_guard<std::mutex> lock(mAnnouncementMutex);
        return mAnnouncement.mCurrentPlayers;
    }

    int64_t getCurrentTick() const {
        return mCurrentTick;
    }

    // a crowd is waiting for its spawn chunks: the others' streaming makes way
    bool isJoinBurst() const {
        return mJoinBurst;
    }

    uint64_t getChunkStreamTick() const {
        return mChunkStreamTick;
    }

    int64_t getUptimeSeconds() const;

    double getTicksPerSecond() const;

    double getMillisecondsPerTick() const;

    double getLastTickMilliseconds() const;

    Profiler &getProfiler() {
        return mProfiler;
    }

    EventBus &getEventBus() {
        return mEventBus;
    }

    ScriptEngine &getScriptEngine() {
        return mScriptEngine;
    }

    PluginManager &getPluginManager() {
        return *mPluginManager;
    }

    MessageChannels &getChannels() {
        return mChannels;
    }

    CommandLists &getCommandLists() {
        return mCommandLists;
    }

    // the same bytes for every player of a protocol: encoded and compressed once
    enum class SharedLoginPacket : int {
        ItemRegistry,
        CraftingData,
        CreativeContent,
        BiomeDefinitions,
        ActorIdentifiers,
        CameraPresets,
        VoxelShapes,
        ArmorTrims,
        JigsawStructures
    };

    std::shared_ptr<const SharedPacket> &getSharedLoginPacket(SharedLoginPacket kind, int protocol);

    // null with chunk-encode-threads at 0
    const ChunkEncodeAhead *getChunkEncodeAhead() const {
        return mChunkEncodeAhead.get();
    }

    ChunkPacketCache &getChunkPacketCache() {
        return mChunkPacketCache;
    }

    double getPeakMillisecondsPerTick() const;

    int getMaxPlayers() const {
        return mMaxPlayers;
    }

    NetworkHandler &getNetworkHandler() {
        return *mNetworkHandler;
    }

    // overworld of the `level-name` world
    Level &getLevel();

    // default world only: code holding an actor or a level uses getLevelFor or getWorldOf
    Level &getDimension(DimensionType dimension);

    Level &getLevelFor(const Actor &actor);

    WorldManager &getWorlds() {
        return mWorlds;
    }

    World &getWorldFor(const Actor &actor);

    World &getWorldOf(const Level &level);

    // null level (console sender): the default world
    World &getWorldOf(const Level *level);

    std::vector<Level *> getLevels();

    World *loadWorld(const std::string &name, bool create, int64_t seed);

    // a new world whose overworld comes from a registered generator; null when one of that name exists
    World *createWorld(const std::string &name, int64_t seed, const std::string &generator);

    // refuses the default world and worlds still holding players; the world goes with the next main thread tasks
    bool unloadWorld(const std::string &name, std::string &error);

    static int64_t randomSeed();

    // the custom item's use_modifiers, else minecraft:use_duration, else the default
    static int64_t useDurationTicksFor(const ItemStack &item);

    void changePlayerDimension(ServerPlayer &player, DimensionType dimension, const Vector3f &position);

    // false when no level change took place
    bool changePlayerLevel(ServerPlayer &player, Level &destination, const Vector3f &position,
                           DimensionChangeCause cause = DimensionChangeCause::Unknown,
                           const Vector3f *rotation = nullptr);

    void changeActorDimension(Actor &actor, DimensionType dimension, const Vector3f &position);

    bool changeActorLevel(Actor &actor, Level &destination, const Vector3f &position,
                          DimensionChangeCause cause = DimensionChangeCause::Unknown,
                          const Vector3f *rotation = nullptr);

    void leaveTheEnd(ServerPlayer &player);

    /**
     * Saves an actor into its column and drops it once nothing loads that column for actors, as the game keeps an
     * actor sent into an unloaded chunk until the chunk loads. True when the actor was detached.
     */
    bool detachActorIfUnloaded(ServerActor &actor, Level &level);

    void onPlayerDimensionChangeAck(ServerPlayer &player);

    std::unordered_map<NetworkIdentifier, ServerPlayer, NetworkIdentifier::Hasher> &getPlayers() {
        return mPlayers;
    }

    PlayerMovementRegistry &getPlayerMovementRegistry();

    void erasePlayer(const NetworkIdentifier &id);

    std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &getActors() {
        mActorMapExposed = true;
        return mActors;
    }

    const std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &getActorMap() const {
        return mActors;
    }

    // bucket membership can lag between rebuilds; callers check exact distances
    template <typename Visitor>
    void forEachActorNear(const Vector3f &position, float radius, Visitor &&visit) {
        // a walk nested in a visitor (a collision query) keeps the index: a refresh clears the outer walk's buckets
        if (mActorIndexWalks == 0)
            _refreshActorIndex();
        struct WalkScope {
            int32_t &mWalks;
            explicit WalkScope(int32_t &walks) : mWalks(walks) {
                ++mWalks;
            }
            ~WalkScope() {
                --mWalks;
            }
        } scope(mActorIndexWalks);
        const float reach = radius + ACTOR_INDEX_MARGIN;
        const int32_t minX = (int32_t) std::floor(position.x - reach) >> 4;
        const int32_t maxX = (int32_t) std::floor(position.x + reach) >> 4;
        const int32_t minZ = (int32_t) std::floor(position.z - reach) >> 4;
        const int32_t maxZ = (int32_t) std::floor(position.z + reach) >> 4;
        for (int32_t chunkX = minX; chunkX <= maxX; chunkX++) {
            for (int32_t chunkZ = minZ; chunkZ <= maxZ; chunkZ++) {
                const std::vector<ServerActor *> *bucket = _indexedActors(chunkX, chunkZ);
                if (bucket == nullptr)
                    continue;

                // by position, null skipped: a visitor may remove an actor, which empties its slot
                for (size_t index = 0; index < bucket->size(); ++index) {
                    if (ServerActor *actor = (*bucket)[index])
                        visit(*actor);
                }
            }
        }
    }

    // every player by chunk, rebuilt at most once per tick and when one joins: positions can lag one tick;
    // callers check exact distances, levels and spawn state
    template <typename Visitor>
    void forEachPlayerNear(const Vector3f &position, float radius, Visitor &&visit) {
        const float reach = radius + ACTOR_INDEX_MARGIN;
        _forEachPlayerInChunks((int32_t) std::floor(position.x - reach) >> 4, (int32_t) std::floor(position.x + reach) >> 4,
                               (int32_t) std::floor(position.z - reach) >> 4, (int32_t) std::floor(position.z + reach) >> 4,
                               visit);
    }

    template <typename Visitor>
    void forEachPlayerAroundChunk(int32_t chunkX, int32_t chunkZ, int32_t radius, Visitor &&visit) {
        _forEachPlayerInChunks(chunkX - radius, chunkX + radius, chunkZ - radius, chunkZ + radius, visit);
    }

    ServerPlayer *getPlayerByRuntimeId(uint64_t runtimeId);

    // to the players who have this one on screen: what a player wears or holds means nothing to the others
    void sendToPlayerViewers(const ServerPlayer &player, const Packet &packet, bool includeSelf);

    void sendToActorViewers(const Actor &actor, const Packet &packet, bool includeSelf);

    // the few actors others stand on, from the index of the tick
    template <typename Visitor>
    void forEachCollidableActor(Visitor &&visit) {
        if (mActorIndexWalks == 0)
            _refreshActorIndex();
        for (size_t index = 0; index < mCollidableActors.size(); ++index) {
            if (ServerActor *actor = mCollidableActors[index])
                visit(*actor);
        }
    }

    // half the width of the widest actor, as each reports it, from the index of the tick
    float getWidestActorHalfWidth() {
        if (mActorIndexWalks == 0)
            _refreshActorIndex();
        return mActorIndexWidestBox;
    }

    // changes whenever an actor joins or leaves: a cached list of actors is stale past it
    uint64_t getActorSetSerial() const {
        return mActorSetSerial;
    }

    // an actor joining or leaving while the explosions of the tick run; a leaver is only an address by then
    struct ActorChange {
        ServerActor *mActor;
        Vector3f mPosition;
        bool mJoined;
    };

    // the changes since the explosions of the tick began, in order; null when they are not being listed
    const std::vector<ActorChange> *getActorChanges() const {
        return mJoinedTracked ? &mActorChanges : nullptr;
    }

    // during the actor pass the explosion waits for its end, where the explosions of the tick share their lookups
    void explodeAfterActors(Level &level, Vector3f center, double size, const ServerActor &source,
                            bool fromTnt);

    // the spawn and drop positions are copies: callers pass an actor's own position, and the events fired here can
    // move that actor to another world, which frees the component the position lives in
    ServerActor *spawnActor(Level &level, const std::string &identifier, Vector3f position,
                            const std::function<void(ServerActor &)> &configure = nullptr,
                            const std::string &spawnEvent = {});

    ServerActor *spawnBabyActor(Level &level, const std::string &identifier, Vector3f position, float scale);

    // the EntityInitializationCause the next spawnActor reports, Spawned otherwise
    void setSpawnCause(const char *cause) {
        mSpawnCause = cause;
    }

    FallingBlock *spawnFallingBlock(Level &level, const BlockState &state, Vector3f position);

    // allowUnderwater: from underwater TNT, its blast breaks blocks in water too
    PrimedTntActor *spawnPrimedTnt(Level &level, Vector3f position, Vector3f motion, int32_t fuse,
                                   bool allowUnderwater = false);

    void spawnExperienceOrbs(Level &level, Vector3f position, int amount);

    // bows fire from eye level; thrown items leave the hand slightly lower
    static constexpr float THROWN_PROJECTILE_DROP = -0.3f;

    // the definition's power times launchPower, along the look turned by angle_offset and yawOffset degrees,
    // spread by uncertainty
    ServerActor *spawnProjectile(ServerPlayer &player, const std::string &identifier, float launchPower = 1.0f,
                                 float verticalOffset = 0.0f, const ItemStack *weapon = nullptr,
                                 float yawOffset = 0.0f);

    // no shooter: the definition's power and uncertainty_base aim it along direction
    ServerActor *spawnDispensedProjectile(Level &level, const std::string &identifier, const Vector3f &position,
                                          const Vector3f &direction,
                                          const std::function<void(ServerActor &)> &configure = nullptr);

    bool allowProjectileLaunch(ServerActor &projectile, Actor *shooter);

    // a projectile's rotation along its flight; set it before the spawn packet goes out
    static void faceMotion(ServerActor &actor, const Vector3f &motion);

    // a projectile's hit: its owner attacks, else it names itself in the death message; impact_damage's death message
    // key replaces deathMessageKey and its scale_damage_with_difficulty is kept
    ActorDamageSource projectileHitSource(ServerActor &projectile, const Actor &victim,
                                          const std::string &deathMessageKey, const Vector3f &hitPosition);

    void returnProjectileToOwner(ServerPlayer &player, ServerActor &projectile);

    // stuck in the block at the point it struck; it quivers for shakeTicks
    void plantProjectile(ServerActor &projectile, const Vector3i &block, const Vector3f &position, int32_t shakeTicks);

    bool tickPlantedProjectile(ServerActor &projectile, Level &level);

    void dropProjectileItem(ServerActor &projectile, const Vector3f &position);

    void sendWeatherTo(ServerPlayer &player);

    void broadcastWeather(World &world);

    bool setWeather(World &world, bool raining, bool thundering, int32_t duration);

    void setRaining(World &world, bool raining);

    void setThundering(World &world, bool thundering);

    void strikeLightning(Level &level, const Vector3f &position);

    void tickWeather();

    // instantScale: the share of an instant health or damage
    void applyPotionEffects(ServerPlayer &player, int32_t potionId, float durationScale, float instantScale = 1.0f);

    void addEffect(Actor &actor, MobEffectId effect, int32_t amplifier, int32_t durationTicks);

    void addEffect(Actor &actor, const MobEffectInstance &instance);

    // the hunger, saturation and effects of a food item; false for anything else
    bool applyFood(ServerPlayer &player, const ItemStack &item);

    void applyPotionEffects(ServerActor &actor, int32_t potionId, float durationScale, float instantScale = 1.0f);

    struct AreaEffectCloudSettings {
        int32_t mPotionId = -1;
        float mRadius = 3.0f;
        float mRadiusPerTick = 0.0f;
        float mRadiusOnUse = 0.0f;
        int32_t mWaitTime = 0;
        int32_t mDuration = 600;
        int32_t mReapplicationDelay = 0;
        int32_t mParticle = 0;
        std::optional<int32_t> mColor;
        // unique id of the cloud's creator; the cloud leaves it alone
        int64_t mOwnerUniqueId = -1;
    };

    ServerActor *spawnAreaEffectCloud(Level &level, const Vector3f &position, const AreaEffectCloudSettings &settings);

    void broadcastLevelEvent(Level &level, int32_t eventId, const Vector3f &position, int32_t data);

    ServerActor *getActor(int64_t uniqueId);

    ServerActor *getActorByRuntimeId(uint64_t runtimeId);

    // players too: getActor holds every actor but the players
    Actor *getEntity(int64_t uniqueId);

    // a dropped item still loaded, or nullptr; item entities are kept apart from the other actors
    ItemActor *getItemEntity(int64_t uniqueId);
    ItemActor *getItemEntityByRuntimeId(uint64_t runtimeId);

    void removeActor(int64_t uniqueId);
    void notifyEntityRemoving(Actor &actor);

    void broadcastActorSpawn(ServerActor &actor);

    // the players whose screen shows the virtual container, closing ones included
    std::vector<ServerPlayer *> getVirtualContainerViewers(const VirtualContainer &container);

    void sendActorsTo(ServerPlayer &player);

    void broadcastActorRemove(ServerActor &actor);

    void updateActorVisibility();

    // forces the next visibility pass of every player: for flips of canPlayerSeeActor inputs
    // no pass notices on its own (a plugin actor becoming drawable again)
    void invalidateActorVisibility();

    // same dimension and within the actor range of the viewer, whatever the chunks sent
    bool canPlayerSeePlayer(ServerPlayer &viewer, const ServerPlayer &target);

    void updatePlayerVisibility();

    void setPlayerVisibleTo(ServerPlayer &viewer, ServerPlayer &target, bool visible);
    void spawnPlayerTo(ServerPlayer &viewer, ServerPlayer &target);
    void despawnPlayerFrom(ServerPlayer &viewer, const ServerPlayer &target, bool sendPacket);

    void broadcastPlayerMove(ServerPlayer &player);

    /** Despawns the player for every client that has them spawned, as they leave the server. */
    void despawnPlayerForViewers(ServerPlayer &player);

    bool canPlayerSeeActor(ServerPlayer &player, const Actor &actor);

    // except: a viewer predicting the actor itself, the rider steering it
    // false: a far viewer was skipped for now and the move is still owed
    bool broadcastActorMove(ServerActor &actor, bool teleported = false, const ServerPlayer *except = nullptr);

    void syncActorProperties(ServerActor &actor);

    void syncPlayerProperties(ServerPlayer &player);

    // run at the end of the tick by the actor, where it stood when it was queued
    void queueActorCommand(Actor &actor, const std::string &command);

    void runQueuedActorCommands();

    void syncActorFlags(ServerActor &actor);

    void syncActorScale(ServerActor &actor, float scale);

    void syncActorAttributes(ServerActor &actor);

    void syncActorFirework(ServerActor &actor);

    void sendActorMetadata(ServerActor &actor, const EntityDataMap &metadata);

    void sendActorNameTag(ServerActor &actor);

    void broadcastActorEvent(ServerActor &actor, EntityEventType eventType, int32_t data = 0);

    bool damageActor(ServerActor &actor, float amount, Actor *attacker, int32_t lootingLevel = -1);

    bool damageActor(ServerActor &actor, float amount, const ActorDamageSource &source, int32_t lootingLevel = -1);

    void hurtActor(Actor &actor, float amount, const std::string &deathMessageKey,
                   std::optional<Vector3i> block = std::nullopt);
    int32_t allowCombustion(Actor &victim, int32_t duration, Actor *source = nullptr,
                           std::optional<Vector3i> block = std::nullopt);

    void sendActorMotion(Actor &actor);

    void knockBack(Actor &actor, float deltaX, float deltaZ, float force, float verticalLimit = 0.4f);

    void knockBack(Actor &actor, float deltaX, float deltaZ, const KnockbackPreset &preset);

    // asks the listeners of the damage event, who may change the hit; false when it does not land
    bool allowHit(Actor &victim, const ActorDamageSource &source, float &amount, int32_t &immunityTicks,
                  HitKnockback &knockback);

    // the push of a hit, by the knockback rules of whoever or whatever dealt it
    void knockBackFrom(Actor &victim, const ActorDamageSource &source, float damage, const HitKnockback &knockback = {});

    // the thorns of the armor worn, back on whoever struck
    void strikeThorns(Actor &victim, const ActorDamageSource &source);

    void pushFrom(Actor &actor, const Vector3f &origin, float strength, float lift);

    void playActorAnimation(ServerActor &actor, const std::string &animation);

    // to every spawned player, whatever their level
    void broadcastToSpawned(const Packet &packet);

    void applyActorEffect(ServerActor &actor, int32_t effectId, int32_t amplifier, int32_t durationTicks,
                          bool particles);

    void playSoundFor(ServerPlayer &player, const std::string &sound, const Vector3f &position, float volume,
                      float pitch);

    void spawnParticleEffect(Level &level, const std::string &identifier, const Vector3f &position);

    // molangJson: a serialized MolangVariableMap, sent as is; viewer: only that player sees it
    void spawnParticleEffect(Level &level, const std::string &identifier, const Vector3f &position,
                             const std::string *molangJson, ServerPlayer *viewer);

    void playLevelSound(Level &level, const std::string &sound, const Vector3f &position,
                        const std::string &actorType = ":", int32_t extraData = -1);

    // block-state extra data, translated per viewer's protocol
    void playBlockSound(Level &level, const std::string &sound, const Vector3f &position, int32_t blockHash,
                        const std::string &actorType = "");

    void playNamedSound(Level &level, const std::string &sound, const Vector3f &position, float volume, float pitch);

    void spawnItemActor(Level &level, const std::string &typeId, int32_t amount, const Vector3f &position);

    void sendActionBar(ServerPlayer &player, const std::string &text, bool json);

    void sendTitle(ServerPlayer &player, const std::string &text, bool json);

    void sendJsonMessage(ServerPlayer &player, const std::string &json);

    void playPlayerAnimation(ServerPlayer &player, const std::string &animation);

    void setPlayerEquipment(ServerPlayer &player, const std::string &slot, const std::string &typeId, int32_t amount,
                            int32_t damage = 0, const Tag &dynamicProperties = Tag());

    void damagePlayerHeldItem(ServerPlayer &player, int32_t amount);

    ItemStack createItemStack(const std::string &identifier, int32_t count);

    int32_t repairWithMending(ServerPlayer &player, int32_t xp);

    void setContainerSlot(ServerPlayer &player, int32_t slot, const std::string &typeId, int32_t amount,
                          const Tag &dynamicProperties);

    void startPlayerItemCooldown(ServerPlayer &player, const std::string &category, int32_t durationTicks);

    void clearPlayerCamera(ServerPlayer &player);

    Scoreboard &getScoreboard() {
        return mScoreboard;
    }

    void loadScoreboard();

    void saveScoreboard(bool checked);

    // the display slots, their scores and the player identities, for a player joining
    void sendScoreboard(ServerPlayer &player);

    void restoreScoreboardSidebar(ServerPlayer &player);

    // sends the score changes kept since the last call, one packet for each objective
    void flushScoreChanges();

    // the scores below the names that changed since the last call, to the players who see them
    void updateScoreTags();

    // a player's name, an entity's name tag or the fake player's own name; script: no offline placeholder
    std::string getScoreboardName(const ScoreboardIdentity &identity, bool script = false);

    // the online player or loaded entity of an identity; null for a fake player
    Actor *findScoreboardActor(const ScoreboardIdentity &identity);

    // null while the actor has no score
    const ScoreboardIdentity *findScoreboardIdentity(const Actor &actor) const;

    int64_t createScoreboardIdentity(const Actor &actor);

    void syncPlayerAttributes(ServerPlayer &player);

    void tickActors();

    void loadActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ);

    // stored actor tags brought to life, those already alive in `level` skipped
    void spawnStoredActors(Level &level, const std::vector<Tag> &entities);

    bool saveActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ, bool cull);

    // saves the columns in one write and takes what stands in them out of the world; false when nothing was written,
    // all of them staying as they are
    bool unloadActorColumns(Level &level, const std::vector<int64_t> &columns);

    void loadBlockActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ);

    bool saveBlockActorsForChunk(Level &level, int32_t chunkX, int32_t chunkZ, bool cull);

    // what the containers of a resident column nobody is near hold is only on disk: reads the columns of the box
    // back, the next tick stores them again. Without `always`, only the columns with a block of the box that holds
    // something. Returns whether the box has such a block
    bool loadColumnContents(Level &level, const Vector3i &low, const Vector3i &high, bool always = false);

    bool saveAllActors(SaveTransaction *transaction = nullptr);

    PacketMiddlewares &getMiddlewares();

    // false for a packet the server does not read, or one a middleware must not delay
    static bool canHoldPacket(MinecraftPacketIds packetId);

    // disconnected already, its connection is about to close
    bool isLeaving(const NetworkIdentifier &id) const;

    // inside a catch: ends the connection the exception came from, never the server
    void closeAfterException(const NetworkIdentifier &id);

    SaveJournal &getSaveJournal();

    void saveCheckpoint(SaveTransaction transaction, bool wait);

    // before reading a save: this player may have left without a checkpoint since
    void flushDepartedPlayer(const ServerPlayer &player);

    // true when the login goes on once the save being written is done: its player left without a checkpoint since
    bool holdLogin(const NetworkIdentifier &id, const ServerPlayer &player);

    // actors of `level` outside `loadedColumns`, added to their chunk's stored actors
    bool saveStrayActors(Level &level, const std::unordered_set<int64_t> &loadedColumns);

    void autoSave(bool wait = false);

    bool syncActorPersistence(Level &level, const std::vector<int64_t> &activeColumns);

    void emitItemUse(ServerPlayer &player, const ItemStack &used);

    void completeItemUse(ServerPlayer &player, const ItemStack &used, int32_t durationTicks, int32_t ticksLeft = 0);

    // starts holding the selected item: the client keeps its own use only while the flag stays on
    // clientStarted: the client began it by itself, and the flag sent back late could restart a use it has ended
    void startItemUse(ServerPlayer &player, const ItemStack &item, int32_t durationTicks, bool clientStarted = false);

    void stopItemUse(ServerPlayer &player);

    // ticks left before the held item's use completes, 0 once it could
    int32_t getItemUseTicksLeft(const ServerPlayer &player) const;

    std::unordered_map<std::string, DynamicPropertyValue> &getWorldDynamicProperties() {
        return mWorldDynamicProperties;
    }

    void loadWorldDynamicProperties();

    void saveWorldDynamicProperties(bool checked = false);

    std::vector<std::unique_ptr<ItemActor>> &getItemEntities() {
        return mItemEntities;
    }

    uint64_t allocateRuntimeId() {
        return mNextRuntimeId++;
    }

    int64_t allocateActorUniqueId();

    // a player keeps its id from one session, and one world, to the next: an actor of this world may have the same
    bool isPlayerUniqueId(int64_t uniqueId) const;

    // gametest: a player with no client, fed inputs by the server; nothing is sent to it;
    // null once this tick's spawn headroom is used up
    ServerPlayer *spawnSimulatedPlayer(const std::string &name, Level &level, const Vector3f &position, float yaw,
                                       int32_t gameType);

    // leaves at the next safe point of the tick, as a closed connection would
    void removeSimulatedPlayer(const NetworkIdentifier &id);

    // pick block: selects the stack in the hotbar, swaps it in from the inventory, or puts it there in creative
    void pickItem(ServerPlayer &player, ItemStack item, int shownSlots);

    // a simulated player's dead: the respawn a client asks for
    void respawnSimulatedPlayer(ServerPlayer &player);


    BlockDefinitionRegistry &getBlockDefinitions() {
        return mBlockDefinitions;
    }

    ItemDefinitionRegistry &getItemDefinitions() {
        return mItemDefinitions;
    }

    const PacketCodecContext &getCodecContext() const {
        return mCodecContext;
    }

    // the current protocol's context until the connection picks one
    const PacketCodecContext &getCodecContext(const NetworkIdentifier &id);

    ServerPlayer *getPlayerByName(const std::string &name);

    // the whole name, any case: for commands that grant or take away rights, never a prefix
    ServerPlayer *getPlayerByExactName(const std::string &name);

    // keeps what a skin carries beside its image within the limits a skin change is held to
    static void boundSkin(SerializedSkin &skin);

    // counts and total size a skin stays under to be stored and relayed: Falcon's own bounds, not the game's
    static bool isSkinWithinLimits(const SerializedSkin &skin);

    std::vector<ServerPlayer *> resolveTargets(CommandOrigin &sender, const std::string &selector);

    // non-player actors only: players come from resolveTargets; any-entity commands call both
    std::vector<ServerActor *> resolveActorTargets(CommandOrigin &sender, const std::string &selector);

    std::vector<ItemActor *> resolveItemTargets(CommandOrigin &sender, const std::string &selector,
                                                size_t alreadySelected);

    std::vector<std::string> getPlayerNames() const;

    void setPlayerGameMode(ServerPlayer &player, int gameMode);

    // for this session only
    void setPlayerOpLevel(ServerPlayer &player, CommandPermission level);

    // for good: the op list keeps the rank, or forgets the player when it is Any
    void recordPlayerOpLevel(ServerPlayer &player, CommandPermission level);

    // the rank the op list gives to the player
    CommandPermission resolveOpLevel(const ServerPlayer &player);

    OpList &getOpList() {
        return mOps;
    }

    static constexpr const char *NOT_ALLOW_LISTED_MESSAGE = "disconnectionScreen.notAllowed";
    static constexpr const char *BANNED_MESSAGE = "disconnectionScreen.title.bannedByHost";
    static constexpr const char *KICKED_MESSAGE = "disconnectionScreen.title.kickedFromWorld";
    static constexpr const char *IDLE_MESSAGE = "disconnectionScreen.body.idleTooLong";
    static constexpr int64_t TICKS_PER_MINUTE = 1200;

    AllowList &getAllowList() {
        return mAllowList;
    }

    MuteList &getMuteList();

    BanList &getBanList() {
        return mBanList;
    }

    BanList &getIpBanList() {
        return mIpBanList;
    }

    bool isAutoSaveEnabled() const {
        return mAutoSaveEnabled;
    }

    void setAutoSaveEnabled(bool enabled) {
        mAutoSaveEnabled = enabled;
    }

    void setPluginsEnabled(bool enabled) {
        mPluginsEnabled = enabled;
    }

    unsigned short getBoundPort() const;

    bool isSignalingSecure() const;

    unsigned short getExtraSignalingPort() const;

    bool isStopRequested() const {
        return mStopRequested;
    }

    void requestStop() {
        mStopRequested = true;
    }

    void setMaxPlayers(int maxPlayers);

    bool isAllowListed(ServerPlayer &player);

    bool isServerFull(const NetworkIdentifier &joining) const;

    bool sleepOn(ServerPlayer &player, const Vector3i &head);

    void stopSleep(ServerPlayer &player);

    void wakeSleepersAt(const Vector3i &head);

    static int32_t getRequiredSleepers(int32_t players, int32_t percentage);

    void setAllowListEnabled(bool enabled);

    void kickNotAllowListedPlayers();

    void sendCommandOutput(ServerPlayer &player, const CommandOriginData &origin, const std::string &message,
                           bool success = true);

    // one command's whole output; successCount 1 when it succeeded
    void sendCommandOutput(ServerPlayer &player, const CommandOriginData &origin,
                           std::vector<CommandOutputMessage> messages, bool success);

    void sendCommandOutput(ServerPlayer &player, const CommandOriginData &origin, const std::string &key,
                           const std::vector<std::string> &parameters);

    // a message a client typed for other players, cut to its first line; false when it goes past the chat's limits
    bool acceptsPlayerMessage(const ServerPlayer &player, std::string &message);

    // disabled-commands, which operators are free of
    bool isCommandDisabledFor(const ServerPlayer &player, const Command &command) const;

    void broadcastSystemMessage(const std::string &message);

    void broadcastTranslation(const std::string &key, const std::vector<std::string> &parameters = {});

    // to everyone, each in their language: one text and one encoding a language
    void broadcastTranslated(const Translatable &translatable);

    void sendTranslated(const std::vector<ServerPlayer *> &players, const Translatable &translatable);

    void broadcastWorldTime(World &world);

    bool changeGameRule(World &world, const std::string &name, const std::string &value);

    // a script knows a single world: every loaded one takes the rule, and the ones opened later too
    void changeScriptGameRule(const std::string &name, const std::string &value);

    void setDefaultGameType(GameType gameType);

    void setDifficulty(const std::string &difficulty);

    // saves it and sends it to every spawned player
    void changeDifficulty(Difficulty difficulty);

    // stored as allow-cheats and sent to every player
    void setCommandsEnabled(bool enabled);

    // overworld levels only; saves level.dat and sends it to every spawned player
    void changeWorldSpawn(Level &level, const Vector3i &spawn);

    ItemActor *dropItem(Level &level, Vector3f position, const ItemStack &item, Vector3f motion,
                        int pickupDelay, Actor *dropper = nullptr);

    // closes the windows opened on the container at that block, its double-chest twin included; call before
    // dropping a container's contents or moving it
    void closeContainersAt(Level &level, const Vector3i &position);

    // what dropItem and spawnExperienceOrbs keep in place of spawning while a capture is set: a death gathers its
    // drops so plugins see them before they fall
    struct DropCapture {
        std::vector<ItemStack> mItems;
        int32_t mExperience = 0;
    };

    // the capture before, given back so captures nest
    DropCapture *setDropCapture(DropCapture *capture) {
        DropCapture *previous = mDropCapture;
        mDropCapture = capture;
        return previous;
    }

    // single entry point for player damage, in order: game mode and spawn invulnerability, damage game rules,
    // scripts and plugins, invulnerability window, shields, armor, Resistance, totem, then death
    DamageResult hurt(ServerPlayer &player, float amount, const ActorDamageSource &source);

    void killPlayer(ServerPlayer &player, const std::string &deathMessageKey,
                    const std::vector<std::string> &deathMessageParameters = {});

    void _throwItem(ServerPlayer &player, const ItemStack &item);

    void _useHeldItem(ServerPlayer &player, bool heldRepeat = false);

    // clientFinished: the client reports the end of the use, a little before or after the ticks counted here
    void _consumeHeldItem(ServerPlayer &player, bool clientFinished = false);

    // the client is done with the item it eats or drinks
    void _finishItemUse(ServerPlayer &player);

    // the client ended the use itself: its flags are not sent back to it
    void _endItemUseFromClient(ServerPlayer &player);

    void _tickItemUse(ServerPlayer &player);

    // false when the held slot or item changed since the use started: the use is then stopped
    bool _keepItemUse(ServerPlayer &player);

    void _completeItemUse(ServerPlayer &player, int32_t itemId);

    void _sendInventory(ServerPlayer &player);

    const std::vector<CreativeItemData> &getCreativeItems() {
        _buildCreativeContent();
        return mCreativeItems;
    }

    const std::vector<ItemStack> &getRecipeOutputs() {
        _buildCraftingData();
        return mRecipeOutputs;
    }

    const std::vector<uint32_t> &getRecipeSourceIndices() {
        _buildCraftingData();
        return mRecipeSourceIndices;
    }

    std::vector<CreativeItemData> &getCreativeItemsMutable() {
        return mCreativeItems;
    }

    std::vector<ItemStack> &getRecipeOutputsMutable() {
        return mRecipeOutputs;
    }

    std::vector<uint32_t> &getRecipeSourceIndicesMutable() {
        return mRecipeSourceIndices;
    }

    // recipe network id to CraftingRecipeTable::getStonecutterRecipes index
    const std::unordered_map<int32_t, uint32_t> &getStonecutterRecipeIndices() {
        _buildCraftingData();
        return mStonecutterRecipeIndices;
    }

    std::unordered_map<int32_t, uint32_t> &getStonecutterRecipeIndicesMutable() {
        return mStonecutterRecipeIndices;
    }

    const RecipeUnlockIndex &getRecipeUnlockIndex() {
        _buildCraftingData();
        return mRecipeUnlockIndex;
    }

    RecipeUnlockIndex &getRecipeUnlockIndexMutable() {
        return mRecipeUnlockIndex;
    }

    // custom recipes absent
    std::unordered_map<int32_t, std::string> &getVanillaRecipeIdsMutable() {
        return mVanillaRecipeIds;
    }

    // -1 for a custom item
    std::vector<int32_t> &getCreativeSourceIndicesMutable() {
        return mCreativeSourceIndices;
    }

    CraftingDataPacket &getCachedCraftingData() {
        return mCachedCraftingData;
    }

    std::vector<ItemStack> _loadPlayerData(ServerPlayer &player);

    // counts the sleepers of a world and tells its players
    void _updateSleepingPlayerList(World &world);

    void _sendHealth(ServerPlayer &player);

    void _sendActorSpawn(ServerPlayer &player, ServerActor &actor);

    void _sendActorRemove(ServerPlayer &player, ServerActor &actor);

    static int64_t _actorIndexKey(int32_t chunkX, int32_t chunkZ) {
        return ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
    }

    void _refreshPlayerIndex();

    // null when the chunk holds none
    const std::vector<ServerActor *> *_indexedActors(int32_t chunkX, int32_t chunkZ) const;
    const std::vector<ServerPlayer *> *_indexedPlayers(int32_t chunkX, int32_t chunkZ) const;

    template <typename Visitor>
    void _forEachPlayerInChunks(int32_t minX, int32_t maxX, int32_t minZ, int32_t maxZ, Visitor &&visit) {
        // a walk nested in a visitor keeps the index: a refresh clears the outer walk's buckets
        if (mPlayerIndexWalks == 0)
            _refreshPlayerIndex();
        // scoped: a visitor that throws must not leave the index frozen
        struct WalkScope {
            int32_t &mWalks;
            explicit WalkScope(int32_t &walks) : mWalks(walks) {
                ++mWalks;
            }
            ~WalkScope() {
                --mWalks;
            }
        } scope(mPlayerIndexWalks);
        for (int32_t chunkX = minX; chunkX <= maxX; chunkX++) {
            for (int32_t chunkZ = minZ; chunkZ <= maxZ; chunkZ++) {
                const std::vector<ServerPlayer *> *bucket = _indexedPlayers(chunkX, chunkZ);
                if (bucket == nullptr)
                    continue;

                // by position: a visitor may make a player leave, which takes it out of its bucket
                for (size_t index = 0; index < bucket->size(); ++index)
                    visit(*(*bucket)[index]);
            }
        }
    }

    void _refreshActorIndex();

    void _syncActorIndexEntry(ServerActor &actor);

    void _syncActorIndexPositions();

    void _flushExplosions();

    // true once the projectile is used up, picked up, expired or lost
    bool _tickProjectile(ServerActor &projectile, Level &level);

    bool _tickReturningProjectile(ServerActor &projectile);

    // what a projectile meets along `way`, nearest first, by unique id; margin: how much larger their boxes are to it
    std::vector<int64_t> _actorsOnWay(const ServerActor &projectile, const Vector3f &from, const Vector3f &way,
                                      float margin);

    bool _strikeBlock(ServerActor &projectile, Level &level, const BlockClipHit &blockHit, const Vector3f &from);

    bool _strikeActor(ServerActor &projectile, Level &level, Actor &target, const Vector3f &position,
                       const Vector3f &motion);

    static bool _isInPickupReach(const ServerActor &projectile, const ServerPlayer &player);

    void _sendProjectileTaken(ServerActor &projectile, const ServerPlayer &player);

    // only players the actor was spawned for; others get the state with the spawn
    // accept: empty sends to every viewer
    void _sendToViewers(const ServerActor &actor, const Packet &packet, const ServerPlayer *except = nullptr,
                        const std::function<bool(ServerPlayer &)> &accept = {});

    // the moves of the mobs, then the attributes and the actor data that changed
    void _sendActorChanges();

    ServerActor *_registerActor(std::unique_ptr<ServerActor> actor);

    void _unloadWorldNow(uint32_t id, const std::string &name);

    enum class ActorRemoval { Removed, Unloaded, WorldClosing };
    void _unregisterActor(int64_t uniqueId, ActorRemoval reason = ActorRemoval::Unloaded);

    void _resolvePendingRides();

    void _resumeRide(ServerPlayer &player);

    bool _equipHeldArmor(ServerPlayer &player, const Item &itemType);

    enum class OwnFlags { Always, WhenChanged };

    // the client follows the UsingItem flag it receives: without it, it drops the use it has just begun, with it,
    // it starts one. WhenChanged leaves the flags out of what the player itself gets when it holds them already
    void _sendEntityData(ServerPlayer &player, OwnFlags ownFlags = OwnFlags::Always);

    EntityDataMap _buildPlayerData(ServerPlayer &player);

    void _sendPlayerSpawn(ServerPlayer &viewer, ServerPlayer &target);

    void _sendPlayerRemove(ServerPlayer &viewer, const ServerPlayer &target);

    void _invalidatePlayerVisibility(const ServerPlayer &viewer);

    void _clearPlayerVisiblePlayers(ServerPlayer &player);

    void _clearVisibleActors(ServerPlayer &player);

    void _rebuildPlayerViewers();

    void _broadcastEntityEvent(const Actor &entity, uint8_t eventId);

    void _broadcastEntityEvent(const Actor &entity, uint8_t eventId, int32_t eventData);

    void _sendChunks(ServerPlayer &player);

    void _admitPlayerChunks();

    void _handleFallDamage(ServerPlayer &player, const Block *supportBlock = nullptr);

    void _disconnect(const NetworkIdentifier &id, DisconnectReason reason, const std::string &message);

    // cost: what the packet asks for when one packet can ask for many
    bool _allowPacket(const NetworkIdentifier &id, RateLimitedPacket category, uint32_t cost = 1);

    // false once the client spent its budget: it is being disconnected
    bool _allowGamePacket(const NetworkIdentifier &id, MinecraftPacketIds packetId);

    // the client speaks the protocol: it gets the time a login can take
    void extendLoginDeadline(const NetworkIdentifier &id);

    // a join step went through after the login: the connection is not stalled
    void _noteLoginProgress(const NetworkIdentifier &id);

    // the client still answers about the packs for a second or more: its first chunks are built meanwhile
    void _queueJoinWarmup(const ServerPlayer &player);

    enum class LoginGate { Accept, Ignore, Reject };

    // a login packet out of step is rejected: no skipping auth, bans or the allowlist;
    // other packets before the game starts are ignored: vanilla clients send a few during login
    LoginGate _checkLoginState(const NetworkIdentifier &id, MinecraftPacketIds packetId);

    void _holdPacket(const NetworkIdentifier &id, MinecraftPacketIds packetId, const std::shared_ptr<Packet> &packet,
                     std::string payload);

    // the packet ids the server decodes from a client; clientbound and ignored packets are dropped before decode
    static const std::unordered_set<MinecraftPacketIds> &_serverboundPackets();

    static bool _isServerboundPacket(MinecraftPacketIds packetId);

    void _validateServerboundPackets() const;

    void _rejectBadPacket(const NetworkIdentifier &id, const std::string &reason);

    // asks the attestation service once about a client that has been playing for a while
    void _inspectSession(ServerPlayer &player);

    // notes the packets a client sends around its first SetLocalPlayerAsInitialized
    void _noteJoinPacket(const NetworkIdentifier &id, MinecraftPacketIds packetId);

    // asks the attestation service once about how a client joined, ten seconds after it said it was ready
    void _inspectJoin(ServerPlayer &player);

    ResourcePackManager &getResourcePacks() {
        return mResourcePacks;
    }

    PingedCompatibleServer &getAnnouncement() {
        return mAnnouncement;
    }

    CommandMap &getCommands() {
        return mCommands;
    }

    FunctionManager &getFunctions() {
        return mFunctions;
    }

    // the entries one function run may take: the maxcommandchainlength game rule
    int getCommandChainLimit();

    BiomeRegistry &getBiomes() {
        return mBiomes;
    }

    const std::vector<BehaviorPack> &getBehaviorPacks() const;

    std::vector<CreativeItemGroup> &getCreativeGroups() {
        return mCreativeGroups;
    }

    PlayerDataProvider &getPlayerDataProvider() {
        return mPlayerData;
    }

    void _registerVanillaDefinitions();

    void _sendStartGame(ServerPlayer &player);

    void _sendAbilities(ServerPlayer &player);

    void _addToPlayerList(ServerPlayer &player);

    void _removeFromPlayerList(ServerPlayer &player);

    void _sendAttributes(ServerPlayer &player, bool movementChange = true);

    void _checkTerrainReady(ServerPlayer &player);

    void _sendBiomeDefinitions(ServerPlayer &player);

    void _sendItemComponents(ServerPlayer &player);

    void _sendActorIdentifiers(ServerPlayer &player);

    void _sendCraftingData(ServerPlayer &player);

    void _buildCraftingData();

    void _buildCreativeContent();

    void _sendCreativeContent(ServerPlayer &player);

    void _sendAvailableCommands(ServerPlayer &player);

    void _loadResourcePacks();

    void sendPacketTo(const NetworkIdentifier &id, const Packet &packet) override;

    void queueConsoleCommand(const std::string &commandLine);
    // server-state thread only
    void executeConsoleCommand(std::string commandLine);

    void postToMainThread(std::function<void()> task);

    void sendModalForm(ServerPlayer &player, uint32_t formId, const std::string &formData,
                       ModalFormCallback callback = {});
    void closeAllForms(ServerPlayer &player);
    void updatePlayerNameTag(ServerPlayer &player, std::string nameTag);

    // the screen binds to propertyPrefix + id in the minecraft store; writable lists the paths the client may set.
    // returns the form id, 0 when the player is not spawned
    int32_t showDataDrivenScreen(ServerPlayer &player, const std::string &screenId, const std::string &propertyPrefix,
                                 DataStoreChangeValue value, std::vector<std::string> writable,
                                 DataDrivenScreenCallbacks callbacks);
    void updateDataDrivenScreen(ServerPlayer &player, int32_t formId, DataStoreChangeValue value,
                                std::vector<std::string> writable);
    void closeDataDrivenScreen(ServerPlayer &player, int32_t formId);

private:
    friend class ActorMovementSystem;
    friend class MobActor;
    friend class MovementInputProbe;
    friend class ActorLevelRegistryProbe;
    friend class ServerTickProbe;

    enum class HeldItemUse { None, Refused, Instant, Started };
    HeldItemUse _applyHeldItemUse(ServerPlayer &player, const ItemStack &heldItem);

    bool onValidateIncomingConnection(const NetworkIdentifier &id) override;

    void onNewIncomingConnection(const NetworkIdentifier &id, uint16_t mtuSize) override;

    void onConnectionClosed(const NetworkIdentifier &id, DisconnectFailReason reason,
                            const std::string &message) override;

    void onEncryptionEnabled(const NetworkIdentifier &id, bool usesAccountKey) override;

    void onDataReceived(const NetworkIdentifier &id, const std::string &data) override;

    void onConnectionFailed(const NetworkIdentifier &id) override;

    void handle(const NetworkIdentifier &id, const RequestNetworkSettingsPacket &packet) override;

    void handle(const NetworkIdentifier &id, const LoginPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ClientToServerHandshakePacket &packet) override;

    void handle(const NetworkIdentifier &id, const DisconnectPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ResourcePackClientResponsePacket &packet) override;

    void handle(const NetworkIdentifier &id, const ResourcePackChunkRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const SetLocalPlayerAsInitializedPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ServerboundLoadingScreenPacket &packet) override;

    void handle(const NetworkIdentifier &id, const NetworkStackLatencyPacket &packet) override;

    void handle(const NetworkIdentifier &id, const PlayerAuthInputPacket &packet) override;

    void handle(const NetworkIdentifier &id, const CompletedUsingItemPacket &packet) override;

    void handle(const NetworkIdentifier &id, const CommandRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const TextPacket &packet) override;

    void handle(const NetworkIdentifier &id, const PacketViolationWarningPacket &packet) override;

    void handle(const NetworkIdentifier &id, const RequestChunkRadiusPacket &packet) override;

    void handle(const NetworkIdentifier &id, const MapInfoRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const MapCreateLockedCopyPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ServerboundStonecutterSetRecipePacket &packet) override;

    void handle(const NetworkIdentifier &id, const SubChunkRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const RequestAbilityPacket &packet) override;

    void handle(const NetworkIdentifier &id, const MobEquipmentPacket &packet) override;

    void handle(const NetworkIdentifier &id, const PlayerHotbarPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ItemStackRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const CraftingEventPacket &packet) override;

    void handle(const NetworkIdentifier &id, const InventoryTransactionPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ContainerClosePacket &packet) override;

    void handle(const NetworkIdentifier &id, const VirtualContainerClosePacket &packet) override;

    void handle(const NetworkIdentifier &id, const InteractPacket &packet) override;

    void handle(const NetworkIdentifier &id, const NpcRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const PlayerActionPacket &packet) override;

    void handle(const NetworkIdentifier &id, const RespawnPacket &packet) override;
    void handle(const NetworkIdentifier &id, const ShowCreditsPacket &packet) override;

    void handle(const NetworkIdentifier &id, const SetPlayerGameTypePacket &packet) override;

    void handle(const NetworkIdentifier &id, const BlockActorDataPacket &packet) override;

    void handle(const NetworkIdentifier &id, const CommandBlockUpdatePacket &packet) override;

    void handle(const NetworkIdentifier &id, const StructureBlockUpdatePacket &packet) override;

    void handle(const NetworkIdentifier &id, const StructureTemplateDataRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const BlockPickRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ActorPickRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const EmotePacket &packet) override;

    void handle(const NetworkIdentifier &id, const PlayerToggleArmorVisibilityRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const AnimatePacket &packet) override;

    void handle(const NetworkIdentifier &id, const LevelSoundEventPacket &packet) override;

    void handle(const NetworkIdentifier &id, const SetDefaultGameTypePacket &packet) override;

    void handle(const NetworkIdentifier &id, const SetDifficultyPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ScriptMessagePacket &packet) override;

    void handle(const NetworkIdentifier &id, const ServerboundPackSettingChangePacket &packet) override;

    void handle(const NetworkIdentifier &id, const RequestPermissionsPacket &packet) override;

    void handle(const NetworkIdentifier &id, const BookEditPacket &packet) override;

    void handle(const NetworkIdentifier &id, const LecternUpdatePacket &packet) override;

    void handle(const NetworkIdentifier &id, const PositionTrackingDBClientRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const PlayerToggleCrafterSlotRequestPacket &packet) override;

    void handle(const NetworkIdentifier &id, const UpdateClientOptionsPacket &packet) override;

    void handle(const NetworkIdentifier &id, const ModalFormResponsePacket &packet) override;

    void handle(const NetworkIdentifier &id, const ServerboundDataStorePacket &packet) override;

    void handle(const NetworkIdentifier &id, const ServerboundDataDrivenScreenClosedPacket &packet) override;

    void _sendDataStoreChange(const NetworkIdentifier &id, const std::string &property, int32_t updateCount,
                              const DataStoreChangeValue &value);

    void _endDataDrivenScreens(const NetworkIdentifier &id, DataDrivenScreenOutcome outcome);

    void handle(const NetworkIdentifier &id, const PlayerSkinPacket &packet) override;

    ServerPlayer *_getPlayer(const NetworkIdentifier &id);

    void _retryLoginsAwaitingKeys();

    void _closeSession(const NetworkIdentifier &id, DisconnectFailReason reason, const std::string &message);

    // closes the connections that logged in and never reached the world
    void _expireStalledLogins();

    // custom items keep their ids; one colliding with a vanilla id gets the first id the client leaves free
    std::shared_ptr<const ItemNetworkIdMap> _itemNetworkIdsFor(int protocol) const;

    int _getServerViewDistance() const;

    void _logPackStack() const;

    size_t _getChunkWorkerThreadCount() const;

    void _loadScripts();
    void _attachTickingAreas();

    void _validatePackDependencies();

    // leaving: the last save of a player who left
    Tag _writePlayerData(const ServerPlayer &player, bool leaving = false);

    void _savePlayerData(const ServerPlayer &player, SaveTransaction &transaction);

    void _queueDepartedPlayer(const ServerPlayer &player);

    bool _hasDepartedSave(const ServerPlayer &player) const;

    void _saveDepartedPlayers();

    void _notifyWorldSave(World *only = nullptr);

    void _saveCheckpoint(SaveTransaction transaction, bool wait);

    // those a player or an item on the ground links to what a checkpoint saves with them
    std::unordered_set<int64_t> _columnsNeedingCheckpoint(const Level &level,
                                                          const std::unordered_set<int64_t> &columns) const;

    void _rememberSavedItems();

    void _resumeHeldLogins();

    void _handleVoidDamage(ServerPlayer &player);

    void _handleSuffocationDamage(ServerPlayer &player);

    bool _isInWall(Level &level, const Vector3f &point);

    // called once a tick: the breathing point has to stay in a wall for a few of them
    bool _suffocates(Actor &actor, const Vector3f &breathingPoint);

    void _dropInventoryOnDeath(ServerPlayer &player);
    void _killPlayerWithListeners(EventSignal<PlayerDeathBeforeEvent> &death, ServerPlayer &player,
                                  std::string &deathMessage, bool ruleKeepsInventory);
    void _dropExperienceOnDeath(ServerPlayer &player, int32_t experience);

    void _respawnPlayer(ServerPlayer &player);

    // anchor: the respawn anchor to spend a charge from once the respawn goes through
    Vector3f _respawnPositionFor(ServerPlayer &player, Level *&destination, std::optional<Vector3i> &anchor);

    void _tickSleep();

    bool _isStorageWriteStalled();

    void _tickSleep(World &world);

    enum class WeatherTimer { Rain, Thunder, Both };
    bool _applyWeather(World &world, bool raining, bool thundering, int32_t duration, WeatherTimer timer);

    void _tickWeather(World &world);

    bool _applyPendingPlayerMove(ServerPlayer &player);

    enum class PlayerMovementInputResult { Empty, Consumed, Committed };

    PlayerMovementInputResult _consumePlayerMovementInput(ServerPlayer &player);

    void _tickPlayer(ServerPlayer &player);

    void _tickPlayerMovementCatchup();

    void _registerCommands();

    void _bindScoreboard();

    void onReceiveIPSupport(RakPeerHelper::IPSupport support) override;

    void _updatePlayerCounts();
    void _updateDiscoveryProperties();

    void _updateJoinBurst();

    // the first joins find the terrain under the world spawn built instead of waiting on generation
    void _queueSpawnWarmup();

    void _tickSpawnWarmup();

    void _tickJoinWarmups();

    std::unique_ptr<NetworkHandler> mNetworkHandler;
    NetherNetInstance *mNetherNetInstance = nullptr;

    bool mRedstoneEnabled = true;
    bool mMobAiEnabled = true;
    static const int DEFAULT_VIEW_DISTANCE = 4;
    // the game grants no radius below it and puts no cap above view-distance
    static const int MIN_VIEW_DISTANCE = 5;

    static const int64_t HEAP_RELEASE_INTERVAL_TICKS = 600;
    static constexpr unsigned CHUNK_REQUEST_BATCH = 32;
    static const size_t SPAWN_CHUNK_THRESHOLD = 56;

    void _tickOverworld(World &world);

    bool _loadActiveColumnActors(Level &level, std::unordered_set<int64_t> &loaded, int64_t column);

    void _tickDimension(World &world, Level &level);

    void _processChunkUnloads(Level &level);

    void _broadcastFluidChanges(Level &level);

    void _tickVillages(Level &level);

    // changes, sends and saves the rule without telling the scripts
    bool _applyGameRule(World &world, const std::string &name, const std::string &value);

    void _sendWorldState(ServerPlayer &player);

    void _clearWorldView(ServerPlayer &player);

    void _sendDimensionChange(ServerPlayer &player, DimensionType dimension, const Vector3f &position);

    World &_openWorld(const std::string &name, int64_t seed, bool starting = false,
                      const std::string &generator = std::string());

    // the startup worlds whose generator only a plugin can bring
    void _openDeferredWorlds();
    void _dispatchWorldOpen(World &world, bool created);
    std::vector<std::pair<uint32_t, bool>> mStartingWorlds;
    std::vector<std::string> mDeferredWorlds;
    // a world opened earlier, by a plugin too, keeps its ticking areas waiting
    bool mPacksRegistered = false;

    std::vector<uint32_t> mRecipeSourceIndices;
    std::vector<int32_t> mCreativeSourceIndices;
    bool mAutoSaveEnabled = true;
    // tick an auto-save fell due on, -1 when none waits
    int64_t mAutoSaveDueTick = -1;
    bool mPluginsEnabled = true;
    bool mStopRequested = false;
    PingedCompatibleServer mAnnouncement;
    // copies of the properties the discovery answer needs: mProperties belongs to the main thread
    struct DiscoveryProperties {
        std::string mLevelName;
        GameType mGameType = GameType::Survival;
        bool mOnlineMode = false;
    };
    DiscoveryProperties mDiscoveryProperties;
    // the announcement and discovery properties are read by the transport threads answering status queries
    mutable std::mutex mAnnouncementMutex;
    int mMaxPlayers;
    bool mIsListening;
    bool mSimulationPaused = false;

    // actors move a few blocks per tick, more than any mob walks: stale entries stay in range
    static constexpr float ACTOR_INDEX_MARGIN = 4.0f;
    bool mActorIndexDirty = true;
    int32_t mActorIndexWalks = 0;
    // half width of the widest indexed actor, for queries that must reach a box and not only its position
    float mActorIndexWidestBox = 0.0f;
    std::vector<ServerActor *> mCollidableActors;
    bool mPlayerViewersValid = false;
    bool mPlayerIndexDirty = true;
    bool mPlayerIndexBoundsChanged = false;
    float mPlayerIndexWidestBox = 0.0f;
    int32_t mPlayerIndexWalks = 0;
    uint64_t mActorSetSerial = 0;
    uint64_t mActorIndexSerial = 1;

    struct PendingExplosion {
        Level *mLevel;
        Vector3f mCenter;
        double mSize;
        int64_t mSourceId;
        bool mFromTnt;
    };
    std::vector<PendingExplosion> mPendingExplosions;
    struct ConfiguredExplosion {
        PendingExplosion mExplosion;
        bool mBreakBlocks;
        double mFireChance;
    };
    std::vector<ConfiguredExplosion> mConfiguredExplosions;
    TntBlastTime mTntBlastTime;
    std::chrono::steady_clock::time_point mTickStarted;
    bool mLastTickLate = false;
    int32_t mPackHoldTicks = 0;
    bool mJoinedTracked = false;
    std::vector<ActorChange> mActorChanges;
    // a world's registry holds every dimension: the dimension tells an actor that moved from one that stayed
    struct ActorTickMembership {
        int64_t mUniqueId;
        const entt::registry *mRegistry;
        entt::entity mEntity;
        DimensionType mDimension;
    };
    bool _queuePostMoveMobPush(ServerActor &actor);
    void _applyPostMoveMobPushes();
    void _applyPostMovePlayerPushes();
    bool _queuePostMoveMobAi(MobActor &mob);
    void _applyPostMoveMobAi(std::vector<int64_t> &expired);
    MobActor *_resolvePostMoveMob(const ActorTickMembership &queued);

    bool mTickingActors = false;
    const ServerActor *mMovingActor = nullptr;
    std::vector<ActorTickMembership> mPostMoveMobPushes;
    struct PlayerPushMembership {
        NetworkIdentifier mNetworkId;
        ActorTickMembership mActor;
    };
    std::vector<PlayerPushMembership> mPostMovePlayerPushes;
    std::vector<std::pair<NetworkIdentifier, uint64_t>> mPlayerMovementCatchup;
    struct MobAiLevel {
        entt::registry *mRegistry;
        std::weak_ptr<ActorRegistryLifetime> mLifetime;
    };
    struct MobAiEntry {
        int64_t mUniqueId;
        entt::entity mEntity;
        size_t mLevel;
    };
    std::vector<MobAiLevel> mPostMoveMobAiLevels;
    std::vector<MobAiEntry> mPostMoveMobAi;
    uint64_t mPostMoveMobAiRun = 0;
    // the first mob the last tick had no path search left for, 0 for none
    int64_t mNextPathSearcher = 0;
    bool mActorMapExposed = false;
    uint32_t mActorUniqueIdCounter = 0;
    std::vector<QueuedActorCommand> mQueuedActorCommands;
    // written each tick, read by the transport thread when a connection asks in
    std::atomic<int> mAuthenticatedConnections{0};

    // a client the attestation service asked to remove, kept until it has said what platform it is on
    struct PendingRemoval {
        NetworkIdentifier mId;
        int mCheck;
        int64_t mDeadline;
    };
    std::vector<PendingRemoval> mPendingRemovals;

    void _tickSimulatedPlayer(ServerPlayer &player);
    void _removeSimulatedPlayers();
    void _reserveSimulatedSpawns();
    // spawns a tick may make without a rehash of mPlayers: they can run inside a walk over it
    static constexpr size_t SIMULATED_SPAWN_HEADROOM = 64;
    unsigned long long mSimulatedPlayerCount = 0;
    std::vector<NetworkIdentifier> mSimulatedRemovals;

    void _applyCloudEffects(ServerPlayer &player, const std::vector<MobEffectInstance> &effects);
    void _applyCloudEffects(ServerActor &actor, const std::vector<MobEffectInstance> &effects);

    std::vector<int64_t> mDetachedActors;
    std::unordered_set<int64_t> mRemovingActors;
    bool mScoreboardUnreadable = false;
    bool mWorldDynamicPropertiesUnreadable = false;

    int32_t mNextDataDrivenScreenId = 1;
    uint64_t mNextRuntimeId;
    int64_t mCurrentTick = 0;
    int64_t mPlayerIdleTimeoutTicks = 0;
    uint64_t mChunkStreamTick = 0;
    bool mJoinBurst = false;
    static const int64_t JOIN_BURST_TICKS = 200;
    static const uint64_t CHUNK_PACKET_EXPIRY_INTERVAL = 20;
    std::chrono::steady_clock::time_point mStartTime = std::chrono::steady_clock::now();

    // held in ServerNetworkHandlerState.h: hundreds of files include this header, and these types are long to read.
    // above the plugins, tasks and encoding threads: those are gone before the state they use
    struct PlayerVisibilityState;
    struct LingeringCloud;
    struct DataDrivenScreen;
    struct ChunkAdmission;
    struct LoginAwaitingKeys;
    struct DepartedPlayer;
    struct HeldUnload;
    struct HeldLogin;
    struct ScoreChanges;
    struct State;
    std::unique_ptr<State> mState;
    BlockDefinitionRegistry &mBlockDefinitions;
    ItemDefinitionRegistry &mItemDefinitions;
    PacketCodecContext &mCodecContext;
    std::unordered_map<int, std::unique_ptr<PacketCodecContext>> &mProtocolContexts;
    PropertiesSettings &mProperties;
    std::unordered_set<std::string> &mScriptGameRules;
    WorldManager &mWorlds;
    BiomeRegistry &mBiomes;
    std::vector<CreativeItemGroup> &mCreativeGroups;
    std::vector<CreativeItemData> &mCreativeItems;
    CraftingDataPacket &mCachedCraftingData;
    std::vector<ItemStack> &mRecipeOutputs;
    std::unordered_map<int32_t, std::string> &mVanillaRecipeIds;
    RecipeUnlockIndex &mRecipeUnlockIndex;
    std::unordered_map<int32_t, uint32_t> &mStonecutterRecipeIndices;
    PlayerDataProvider &mPlayerData;
    OpList &mOps;
    AllowList &mAllowList;
    BanList &mBanList;
    BanList &mIpBanList;
    ResourcePackManager &mResourcePacks;
    CommandMap &mCommands;
    std::unordered_map<NetworkIdentifier, ServerPlayer, NetworkIdentifier::Hasher> &mPlayers;
    std::unique_ptr<PlayerMovementRegistry> &mPlayerMovementRegistry;
    std::unordered_map<int64_t, std::unique_ptr<ServerActor>> &mActors;
    std::unordered_map<int64_t, std::vector<ServerActor *>> &mActorIndex;
    std::unordered_map<int64_t, std::vector<ServerPlayer *>> &mPlayerIndex;
    std::unordered_map<uint64_t, ServerPlayer *> &mPlayersByRuntimeId;
    std::unordered_map<uint64_t, PlayerVisibilityState> &mPlayerVisibility;
    std::unordered_map<uint64_t, int64_t> &mActorUniqueIdsByRuntimeId;
    std::unordered_set<int64_t> &mVehiclesWithPendingPassengers;
    NaturalSpawner &mNaturalSpawner;
    std::unordered_map<NetworkIdentifier, PacketRateLimiter, NetworkIdentifier::Hasher> &mRateLimiters;
    std::unordered_map<NetworkIdentifier, GamePacketLimiter, NetworkIdentifier::Hasher> mGamePacketLimiters;
    std::unordered_map<NetworkIdentifier, std::string, NetworkIdentifier::Hasher> &mLeaveReasons;
    std::unordered_map<NetworkIdentifier, int64_t, NetworkIdentifier::Hasher> &mLoginDeadlines;
    ClientProbeTracker &mClientProbes;
    std::unordered_map<int64_t, LingeringCloud> &mLingeringClouds;
    std::unordered_map<std::string, DynamicPropertyValue> &mWorldDynamicProperties;
    Scoreboard &mScoreboard;
    std::unordered_map<NetworkIdentifier, std::unordered_map<uint32_t, ModalFormCallback>, NetworkIdentifier::Hasher>
            &mModalFormCallbacks;
    std::unordered_map<NetworkIdentifier, std::unordered_map<int32_t, DataDrivenScreen>, NetworkIdentifier::Hasher>
            &mDataDrivenScreens;
    std::vector<std::unique_ptr<ItemActor>> &mItemEntities;
    std::unordered_map<Level *, ChunkAdmission> &mChunkAdmissions;
    Profiler &mProfiler;
    EventBus &mEventBus;
    ScriptEngine &mScriptEngine;
    BehaviorPackManager &mBehaviorPacks;
    FunctionManager &mFunctions;
    std::map<std::pair<int, int>, std::shared_ptr<const SharedPacket>> &mSharedLoginPackets;
    ChunkPacketCache &mChunkPacketCache;
    std::vector<LoginAwaitingKeys> &mLoginsAwaitingKeys;
    std::unordered_map<NetworkIdentifier, std::chrono::steady_clock::time_point, NetworkIdentifier::Hasher>
            &mLoginProgress;
    MessageChannels &mChannels;
    CommandLists &mCommandLists;

    // the hit hurt() is dealing while killPlayer runs: the death event reports its cause
    const ActorDamageSource *mFatalSource = nullptr;
    DropCapture *mDropCapture = nullptr;
    const char *mSpawnCause = nullptr;

    // null with chunk-encode-threads at 0; made on the first tick
    std::unique_ptr<ChunkEncodeAhead> mChunkEncodeAhead;
    bool mChunkEncodeAheadMade = false;
    std::vector<int64_t> mSpawnWarmup;

    struct JoinWarmup {
        NetworkIdentifier mPlayer;
        uint32_t mWorldId = 0;
        DimensionType mDimension = DimensionType::Overworld;
        int32_t mChunkX = 0;
        int32_t mChunkZ = 0;
        // not built yet, in the order they will be sent
        std::vector<int64_t> mChunks;
    };
    std::vector<JoinWarmup> mJoinWarmups;
    // the chunks a PlayerSpawn status waits for, plus the neighbours their decoration needs
    static const int32_t SPAWN_WARMUP_RADIUS = 6;

    static const size_t TICK_SAMPLE_COUNT = 100;
    std::deque<std::chrono::steady_clock::time_point> mTickStartSamples;
    std::deque<double> mTickDurationSamples;
    ServerPerformanceWarning mPerformanceWarning;

    std::mutex mConsoleQueueMutex;
    std::queue<std::string> mConsoleQueue;

    std::mutex mMainThreadTaskMutex;
    std::vector<std::function<void()>> mMainThreadTasks;

    std::chrono::steady_clock::time_point mNextLoginSweep;

    std::unique_ptr<PluginManager> mPluginManager;
};
