#pragma once

#include "Network/NetworkEnums.h"
#include "Protocol/Packets/NetworkSettingsPacket.h"
#include "Protocol/Types/AdventureSettingData.h"
#include "Protocol/Types/StartGameTypes.h"

#include <string>
#include <unordered_map>
#include <vector>

enum class Difficulty : int { Peaceful = 0, Easy = 1, Normal = 2, Hard = 3 };

enum class ContentLogLevel : int { Error = 0, Warning = 1, Info = 2, Verbose = 3 };

enum class PropertyKind { String, Bool, Int, Float, Enum };

struct PropertyDefinition {
    const char *mKey;
    const char *mDefault;
    PropertyKind mKind;
    int mMinimum;
    int mMaximum;
    const char *mValues;
    // one line, plain words: written above the key in the generated server.properties
    const char *mDescription;
};

// BDS-style server.properties; unknown keys kept: a rewrite doesn't lose settings this build ignores
class PropertiesSettings {
public:
    static const std::vector<PropertyDefinition> &getDefinitions();

    static const PropertyDefinition *findDefinition(const std::string &key);

    // a whole server.properties: every setting under its description, at its default when values lacks it
    static std::string getContents(const std::unordered_map<std::string, std::string> &values);

    static std::string getDefaultContents();

    PropertiesSettings();

    explicit PropertiesSettings(const std::string &path);

    bool load(const std::string &path);

    bool isLoaded() const {
        return mLoaded;
    }

    const std::string &getPath() const {
        return mPath;
    }

    bool hasProperty(const std::string &key) const;

    std::string getString(const std::string &key, const std::string &defaultValue = std::string()) const;

    int getInt(const std::string &key, int defaultValue) const;

    float getFloat(const std::string &key, float defaultValue) const;

    bool getBool(const std::string &key, bool defaultValue) const;

    std::string getString(const char *key) const;

    int getInt(const char *key) const;

    float getFloat(const char *key) const;

    bool getBool(const char *key) const;

    const std::vector<std::string> &getInvalidProperties() const {
        return mInvalid;
    }

    std::string getServerName() const {
        return getString("server-name");
    }

    std::string getLanguage() const {
        return getString("language");
    }

    GameType getGameType() const;

    bool getForceGameType() const {
        return getBool("force-gamemode");
    }

    Difficulty getDifficulty() const;

    bool getAllowCheats() const {
        return getBool("allow-cheats");
    }

    int getMaxPlayers() const {
        return getInt("max-players");
    }

    bool getOnlineMode() const {
        return getBool("online-mode");
    }

    bool getNetworkEncryption() const {
        return getBool("network-encryption");
    }

    bool getAllowList() const {
        return getBool("allow-list");
    }

    unsigned short getServerPort() const {
        return (unsigned short) getInt("server-port");
    }

    unsigned short getServerPortV6() const {
        return (unsigned short) getInt("server-portv6");
    }

    std::string getSignalingCertificate() const {
        return getString("signaling-certificate");
    }

    std::string getSignalingPrivateKey() const {
        return getString("signaling-private-key");
    }

    unsigned short getSignalingExtraPort() const {
        return (unsigned short) getInt("signaling-extra-port");
    }

    std::string getSignalingAcmeDomain() const {
        return getString("signaling-acme-domain");
    }

    std::string getSignalingAcmeEmail() const {
        return getString("signaling-acme-email");
    }

    std::string getSignalingAcmeDirectory() const {
        return getString("signaling-acme-directory");
    }

    std::string getSignalingAcmeChallenge() const {
        return getString("signaling-acme-challenge");
    }

    bool getEnableRedstone() const {
        return getBool("enable-redstone");
    }

    bool getEnableMobAi() const {
        return getBool("enable-mob-ai");
    }

    bool getEnableNaturalSpawning() const {
        return getBool("enable-natural-spawning");
    }

    // false: nether portals still light, but standing in one in the Overworld takes nobody to the Nether
    bool getEnableNether() const {
        return getBool("enable-nether");
    }

    // false: end portals still open, but stepping in one outside the End takes nobody to the End
    bool getEnableEnd() const {
        return getBool("enable-end");
    }

    bool getEnableLanVisibility() const {
        return getBool("enable-lan-visibility");
    }

    int getViewDistance() const {
        return getInt("view-distance");
    }

    int getTickDistance() const {
        return mTickDistance;
    }

    int getPlayerIdleTimeout() const {
        return getInt("player-idle-timeout");
    }

    int getServerPerformanceWarningThresholdMs() const {
        return mServerPerformanceWarningThresholdMs;
    }

    int getServerPerformanceWarningCooldownMinutes() const {
        return mServerPerformanceWarningCooldownMinutes;
    }

    int getMaxThreads() const {
        return getInt("max-threads");
    }

    int getChunkEncodeThreads() const {
        return getInt("chunk-encode-threads");
    }

    int getAutoSaveInterval() const {
        return getInt("autosave-interval");
    }

    size_t getMaxPendingTicksPerChunk() const {
        return (size_t) getInt("max-pending-ticks-per-chunk");
    }

    size_t getMaxTntPerTick() const {
        return (size_t) getInt("max-tnt-per-tick");
    }

    int getMaxTntTickTime() const {
        return getInt("max-tnt-tick-time");
    }

    bool getSaveJournal() const {
        return getBool("save-journal");
    }

    std::string getLevelName() const {
        return getString("level-name");
    }

    std::string getLevelSeed() const {
        return getString("level-seed");
    }

    // comma-separated `worlds-autoload` list
    std::vector<std::string> getAutoloadWorlds() const;

    PlayerPermission getDefaultPlayerPermissionLevel() const;

    CommandPermission getMaxOpPermissionLevel() const;

    bool getTexturePackRequired() const {
        return getBool("texturepack-required");
    }

    bool getPluginResourcePacksRequired() const {
        return getBool("plugin-resource-packs-required");
    }

    // on, a resource pack without a key of its own is encrypted with one the server makes and keeps
    bool getEncryptAllResourcePacks() const {
        return getBool("encrypt-all-resource-packs");
    }

    // false: only the newest protocol may join
    // client checks are only known for the newest version: other versions are let in only when the
    // checks are off, whatever the file says
    bool getAnyVersion() const {
        return isAnyVersionRequested() && getAllowUnofficialClients();
    }

    bool isAnyVersionRequested() const {
        return getBool("any-version");
    }

    bool getContentLogFileEnabled() const {
        return getBool("content-log-file-enabled");
    }

    bool getContentLogConsoleOutputEnabled() const {
        return getBool("content-log-console-output-enabled");
    }

    ContentLogLevel getContentLogLevel() const;

    unsigned short getCompressionThreshold() const {
        return (unsigned short) getInt("compression-threshold");
    }

    NetworkSettingsPacket::CompressionAlgorithm getCompressionAlgorithm() const;

    ChatRestrictionLevel getChatRestrictionLevel() const;

    bool getDisablePlayerInteraction() const {
        return getBool("disable-player-interaction");
    }

    bool getClientSideChunkGenerationEnabled() const {
        return getBool("client-side-chunk-generation-enabled");
    }

    bool getSubChunkRequestsEnabled() const {
        return getBool("sub-chunk-requests-enabled");
    }

    // Comma-separated structure names, as StructureFeature registers them.
    std::string getClientSideChunkGenerationServerStructures() const {
        return getString("client-side-chunk-generation-server-structures");
    }

    /**
     * server-build-radius-ratio: the share of the view the server builds for client side generation clients, or a
     * negative value when it is "Disabled" and the ratio follows each client's hardware.
     */
    float getServerBuildRadiusRatio() const;

    bool getBlockNetworkIdsAreHashes() const {
        return getBool("block-network-ids-are-hashes");
    }

    bool getDisableCustomSkins() const {
        return getBool("disable-custom-skins");
    }

    // on, the server reports its version, system, player count and check counts to the Falcon service
    bool getEmitServerTelemetry() const {
        return getBool("emit-server-telemetry");
    }

    // off, the server does not ask GitHub which Falcon release is the latest
    bool getCheckVersionUpdates() const {
        return getBool("check-version-updates");
    }

    // off, release or nightly
    std::string getAutoUpdate() const {
        return getString("auto-update");
    }

    // off, a client that does not behave as the game does is refused or removed
    bool getAllowUnofficialClients() const {
        return getBool("allow-unofficial-clients");
    }

    // on, LAN players from a private address may join without the identity assertion the game leaves out there
    bool getAllowLanWithoutIdentity() const {
        return getBool("allow-lan-without-identity");
    }

    // on, players join through a proxy, the only one to know their account and address
    bool getProxyMode() const {
        return getBool("proxy-mode");
    }

    // comma-separated `trusted-proxies` list
    std::vector<std::string> getTrustedProxies() const;

    bool getDisableClientVibrantVisuals() const {
        return getBool("disable-client-vibrant-visuals");
    }

    // seconds between two skin changes of one player
    int getSkinChangeCooldown() const {
        return getInt("skin-change-cooldown");
    }

    int getSpawnProtection() const {
        return getInt("spawn-protection");
    }

    // true: an operator has to be in creative to change or use the protected spawn
    bool isSpawnProtectionForOperators() const {
        return getString("spawn-protection-operators") == "creative";
    }

    // true: around the corner where the coordinates of the spawn block meet, not around the block
    bool isSpawnProtectionOnCorner() const {
        return getString("spawn-protection-center") == "corner";
    }

    int getAutoCompactionInterval() const {
        return getInt("auto-compaction-interval");
    }

    int getMaxGamePacketsPerSecond() const {
        return getInt("max-player-packets-per-second");
    }

    int getMaxInboundPacketsPerSecond() const {
        return getInt("max-inbound-packets-per-second");
    }

    int getMaxCommandsPerSecond() const {
        return getInt("max-commands-per-second");
    }

    int getMaxChatMessagesPerSecond() const {
        return getInt("max-chat-messages-per-second");
    }

    int getMaxFormResponsesPerSecond() const {
        return getInt("max-form-responses-per-second");
    }

    int getMaxMovementPacketsPerSecond() const {
        return getInt("max-movement-packets-per-second");
    }

    const std::vector<std::string> &getDisabledCommands() const {
        return mDisabledCommands;
    }

    int getMaxChatMessageLength() const {
        return getInt("max-chat-message-length");
    }

    int getWasmPluginMemoryMb() const {
        return getInt("wasm-plugin-memory-mb");
    }

    int getWasmPluginFuel() const {
        return getInt("wasm-plugin-fuel");
    }

    int getWasmPluginDiskMb() const {
        return getInt("wasm-plugin-disk-mb");
    }

    float getPlayerPositionAcceptanceThreshold() const {
        return mPlayerPositionAcceptanceThreshold;
    }

    // read on every player input: resolved once at load
    bool getMovementSimulation() const {
        return mMovementSimulation;
    }

    bool getServerAuthoritativeMovementStrict() const {
        return mServerAuthoritativeMovementStrict;
    }

    bool getServerAuthoritativeDismountStrict() const {
        return getBool("server-authoritative-dismount-strict");
    }

    bool getKeepItemCooldowns() const {
        return getBool("keep-item-cooldowns");
    }

    bool getPredictedKnockback() const {
        return mPredictedKnockback;
    }

    int getPredictedKnockbackMaxPing() const {
        return mPredictedKnockbackMaxPing;
    }

    float getPlayerMovementActionDirectionThreshold() const {
        return mPlayerMovementActionDirectionThreshold;
    }

    int getPlayerTickThrottledInputBatchSize() const {
        return mPlayerTickThrottledInputBatchSize;
    }

    int getPlayerTickThrottledMaxTickCredits() const {
        return mPlayerTickThrottledMaxTickCredits;
    }

    bool getServerAuthoritativeBlockBreaking() const {
        return getBool("server-authoritative-block-breaking");
    }

    float getServerAuthoritativeBlockBreakingRangeScalar() const;

    TransportLayer getTransportLayer() const;

    bool setProperty(const std::string &key, const std::string &value);

    // writes at the end of the file, under their descriptions, the settings it lacks: those a newer build brought.
    // What is there stays as it is; returns the settings written, none when the file cannot be
    std::vector<std::string> addMissingProperties();

    // the way BDS reports them at startup
    std::string getUnknownContents() const;

private:
    static bool _isKnownProperty(const std::string &key);

    static std::string _trim(const std::string &value);

    static void _writeDefault(const std::string &path);

    static void _renameFormerKeys(const std::string &path);

    static bool _isValidValue(const PropertyDefinition &definition, const std::string &value);

    std::vector<std::string> _getList(const std::string &key) const;

    void _validate();

    void _resolveMovementSettings();

    void _resolveTickSettings();

    std::string mPath;
    bool mLoaded;
    int mTickDistance;
    int mServerPerformanceWarningThresholdMs;
    int mServerPerformanceWarningCooldownMinutes;
    float mPlayerPositionAcceptanceThreshold;
    float mPlayerMovementActionDirectionThreshold;
    int mPlayerTickThrottledInputBatchSize;
    int mPlayerTickThrottledMaxTickCredits;
    bool mMovementSimulation = false;
    bool mPredictedKnockback = false;
    int mPredictedKnockbackMaxPing = 500;
    bool mServerAuthoritativeMovementStrict = false;
    std::vector<std::string> mDisabledCommands;
    std::unordered_map<std::string, std::string> mProperties;
    std::vector<std::string> mInvalid;
};
