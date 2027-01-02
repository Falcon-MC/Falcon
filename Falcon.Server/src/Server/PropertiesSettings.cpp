#include "Server/PropertiesSettings.h"

#include <cctype>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {
    const int UNBOUNDED = 0x7FFFFFFF;

    bool isInteger(const std::string &value) {
        if (value.empty())
            return false;

        size_t index = value[0] == '-' ? 1 : 0;
        if (index >= value.size())
            return false;

        for (; index < value.size(); ++index) {
            if (std::isdigit((unsigned char) value[index]) == 0)
                return false;
        }

        return true;
    }

    bool isFloating(const std::string &value) {
        if (value.empty())
            return false;

        char *end = nullptr;
        std::strtod(value.c_str(), &end);
        return end != value.c_str() && *end == '\0';
    }

    bool isListed(const std::string &value, const char *values) {
        if (values == nullptr)
            return true;

        std::stringstream stream(values);
        std::string candidate;

        while (std::getline(stream, candidate, ',')) {
            if (candidate == value)
                return true;
        }

        return false;
    }
}

namespace {
    // other names of a setting accepted on input, never generated alongside: name, the setting it stands for
    const std::map<std::string, std::string, std::less<>> INPUT_ONLY = {
            // BDS spelling
            {"server-authoritative-block-breaking-pick-range-scalar", "server-authoritative-block-breaking-range-scalar"},
            {"simulation", "movement-simulation"}};

    bool isInputOnly(const std::string &key) {
        return INPUT_ONLY.contains(key);
    }
}

const std::vector<PropertyDefinition> &PropertiesSettings::getDefinitions() {
    static const std::vector<PropertyDefinition> definitions = {
            {"server-name", "Falcon Server", PropertyKind::String, 0, 0, nullptr,
             "name shown in the server list"},
            {"language", "en_US", PropertyKind::String, 0, 0, nullptr,
             "language for server-side messages such as console replies. Players use their own game language"},
            {"gamemode", "survival", PropertyKind::Enum, 0, 0, "survival,creative,adventure,spectator",
             "game mode players start in"},
            {"force-gamemode", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, players are put back into the server's game mode at every join"},
            {"difficulty", "easy", PropertyKind::Enum, 0, 0, "peaceful,easy,normal,hard",
             "world difficulty"},
            {"allow-cheats", "true", PropertyKind::Bool, 0, 0, nullptr,
             "on, cheat commands are available to players allowed to use them, and nobody earns achievements"},
            {"max-players", "10", PropertyKind::Int, 1, UNBOUNDED, nullptr,
             "players connected at once, above it joins are refused"},
            {"online-mode", "true", PropertyKind::Bool, 0, 0, nullptr,
             "on, players must authenticate with Xbox Live; off, anyone can take any name, an operator's too"},
            {"network-encryption", "true", PropertyKind::Bool, 0, 0, nullptr,
             "on, the traffic of every client is encrypted after the login; off, only that of signed logins is"},
            {"allow-list", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, only the players of allowlist.json may join"},
            {"server-port", "19132", PropertyKind::Int, 1, 65535, nullptr,
             "port the players connect on"},
            {"server-portv6", "19133", PropertyKind::Int, 1, 65535, nullptr,
             "accepted for the files of the official server, no effect yet: Falcon listens on server-port alone"},
            {"enable-redstone", "true", PropertyKind::Bool, 0, 0, nullptr,
             "off, redstone stops simulating"},
            {"enable-mob-ai", "true", PropertyKind::Bool, 0, 0, nullptr,
             "off, mobs stop acting"},
            {"enable-natural-spawning", "true", PropertyKind::Bool, 0, 0, nullptr,
             "off, mobs stop spawning by themselves"},
            {"enable-nether", "true", PropertyKind::Bool, 0, 0, nullptr,
             "off, nether portals still light but take nobody to the Nether"},
            {"enable-end", "true", PropertyKind::Bool, 0, 0, nullptr,
             "off, end portals still open but take nobody to the End"},
            {"enable-lan-visibility", "true", PropertyKind::Bool, 0, 0, nullptr,
             "NetherNet only: off, the server is not listed on the local network, and the other worlds hosted on this "
             "machine can take players from it; the address of the server still works"},
            {"view-distance", "32", PropertyKind::Int, 4, 96, nullptr,
             "chunks sent around each player"},
            {"tick-distance", "4", PropertyKind::Int, 4, 12, nullptr,
             "chunks simulated around each player"},
            {"server-performance-warning-threshold-ms", "125", PropertyKind::Int, -UNBOUNDED - 1, UNBOUNDED, nullptr,
             "tick length in milliseconds past which the players are warned, 0 or less never warns"},
            {"server-performance-warning-cooldown-minutes", "2", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "minutes before the players are warned again"},
            {"player-idle-timeout", "30", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "minutes of idleness before a player is kicked, 0 never kicks"},
            {"max-threads", "8", PropertyKind::Int, 0, 256, nullptr,
             "threads loading and generating chunks, 0 picks by itself"},
            {"chunk-encode-threads", "0", PropertyKind::Int, 0, 64, nullptr,
             "Falcon only: threads encoding chunk packets beside the main thread, 0 leaves it to the main thread"},
            {"autosave-interval", "6000", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "ticks between two autosaves, 0 disables"},
            {"save-journal", "true", PropertyKind::Bool, 0, 0, nullptr,
             "Falcon only: on, a crash during a save never leaves the worlds and the players apart; off, saves write "
             "less to the disk, but a crash can lose or duplicate items. Plugin transactions always use it"},
            {"max-pending-ticks-per-chunk", "32768", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "Falcon only: block ticks a chunk can have waiting; a machine built to flood it cannot fill the memory. 0 "
             "sets no limit, as Bedrock Dedicated Server"},
            {"max-tnt-per-tick", "0", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "Falcon only: lit TNT each dimension moves and burns down in a tick, the oldest first; the others wait, "
             "which delays their explosion and can upset large TNT cannons. 0 sets no limit, as the official server"},
            {"max-tnt-tick-time", "0", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "Falcon only: milliseconds a tick should last at most when TNT goes off, 40 for example; the TNT left go "
             "off in the next ticks, the oldest first. Nothing waits while the server keeps up. 0 sets no limit, as "
             "the official server"},
            {"level-name", "Bedrock level", PropertyKind::String, 0, 0, nullptr,
             "folder of the default world under worlds/"},
            {"level-seed", "", PropertyKind::String, 0, 0, nullptr,
             "seed of a new world, empty for a random one"},
            {"worlds-autoload", "", PropertyKind::String, 0, 0, nullptr,
             "extra world folders loaded at startup, comma separated"},
            {"default-player-permission-level", "member", PropertyKind::Enum, 0, 0, "visitor,member,operator",
             "permission of the players who are not operators"},
            {"op-permission-level", "operator", PropertyKind::Enum, 0, 0, "operator,admin,host,owner",
             "highest rank /op may grant"},
            {"texturepack-required", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, players must accept the server's resource packs to join"},
            {"encrypt-all-resource-packs", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, every resource pack of the server and of its plugins is sent encrypted. A pack without a .key file gets "
             "a random key, kept in resource_pack_keys. Leave it off for packs players download from a CDN"},
            {"plugin-resource-packs-required", "true", PropertyKind::Bool, 0, 0, nullptr,
             "require the entire pack offer when a plugin bundles a resource pack. Off leaves texturepack-required in effect"},
            {"content-log-file-enabled", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, what the server's packs and scripts log is also written to a file of the logs folder"},
            {"content-log-console-output-enabled", "false", PropertyKind::Bool, 0, 0, nullptr,
             "off, the server says so at startup; what packs and scripts log is shown in the console either way"},
            {"content-log-level", "info", PropertyKind::Enum, 0, 0, "error,warning,info,verbose",
             "least serious message written to the content log file"},
            {"compression-threshold", "1", PropertyKind::Int, 0, 65535, nullptr,
             "size in bytes from which packets are compressed, 0 or 1 compresses them all"},
            {"compression-algorithm", "zlib", PropertyKind::Enum, 0, 0, "zlib,snappy",
             "algorithm compressing the packets"},
            {"any-version", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, clients of other protocol versions may join; only with allow-unofficial-clients on too"},
            {"chat-restriction", "None", PropertyKind::Enum, 0, 0, "None,Dropped,Disabled",
             "what clients are told about chat: None leaves it open, Dropped drops the players' messages, Disabled "
             "hides it; the server itself drops nothing"},
            {"disable-player-interaction", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, clients are told to ignore the other players when they interact with the world"},
            {"client-side-chunk-generation-enabled", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, clients generate their chunks locally and the server sends fewer"},
            {"client-side-chunk-generation-server-structures",
             "village,temple,shipwreck,monument,ancient_city,trial_chambers", PropertyKind::String, 0, 0, nullptr,
             "Falcon only: structures whose chunks stay on the server under client side generation, because Falcon "
             "does not generate them exactly yet"},
            {"block-network-ids-are-hashes", "true", PropertyKind::Bool, 0, 0, nullptr,
             "on, clients are told that block network ids are hashes of the block states"},
            {"sub-chunk-requests-enabled", "true", PropertyKind::Bool, 0, 0, nullptr,
             "Falcon only: on, clients ask for a chunk section by section, as from the game's own server; off, they "
             "get it whole and show it before its light is worked out: dark patches in the distance"},
            {"disable-custom-skins", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, clients are told not to show custom skins"},
            {"allow-unofficial-clients", "false", PropertyKind::Bool, 0, 0, nullptr,
             "off, a client that does not behave as the game does is refused or removed"},
            {"allow-lan-without-identity", "true", PropertyKind::Bool, 0, 0, nullptr,
             "on, connections from the local network may leave out the proof the game does not send from the LAN "
             "worlds list; online-mode still checks who the player is"},
            {"proxy-mode", "false", PropertyKind::Bool, 0, 0, nullptr,
             "Falcon only: on, players join through the proxies of trusted-proxies and through nothing else, and keep "
             "their own Xbox account and address; needs allow-unofficial-clients, and a plugin that reads the logins "
             "of that proxy"},
            {"trusted-proxies", "", PropertyKind::String, 0, 0, nullptr,
             "Falcon only: with proxy-mode, exact addresses the proxies connect from, comma separated. Whoever "
             "connects from one of them can be any player"},
            {"emit-server-telemetry", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, the server reports its version, system, player count and check counts to the Falcon service"},
            {"check-version-updates", "true", PropertyKind::Bool, 0, 0, nullptr,
             "off, the server does not ask GitHub which Falcon release, or nightly for a nightly, is the latest"},
            {"auto-update", "off", PropertyKind::Enum, 0, 0, "off,release,nightly",
             "which builds the server installs by itself: the releases, or the nightlies too. It downloads a new one while "
             "it runs, which starts with the next restart. The build before is kept beside it and comes back by itself "
             "when the new one crashes as it starts"},
            {"disable-client-vibrant-visuals", "true", PropertyKind::Bool, 0, 0, nullptr,
             "on, clients are told not to use vibrant visuals"},
            {"skin-change-cooldown", "30", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "seconds a player waits between two skin changes"},
            {"keep-item-cooldowns", "false", PropertyKind::Bool, 0, 0, nullptr,
             "Falcon only: on, a player who leaves finds their item cooldowns where they were on their return; off, "
             "they are gone, as on the official server"},
            {"spawn-protection", "16", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "blocks protected on each side of the spawn, a square, from non-operators and indirect changes including "
             "blasts, fire, fluids and pistons. 0 protects only the spawn column"},
            {"spawn-protection-center", "block", PropertyKind::Enum, 0, 0, "block,corner",
             "block: the protected square has the spawn block in its middle, 33 by 33 blocks for 16. corner: its middle is "
             "the exact spawn coordinates, 32 by 32 blocks for 16, for a spawn built around the corner of four blocks"},
            {"spawn-protection-operators", "always", PropertyKind::Enum, 0, 0, "always,creative",
             "always: operators build and use blocks in the protected spawn in any game mode. creative: only in creative, "
             "in survival they are held off like everyone"},
            {"movement-simulation", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, the server replays player movement and corrects the clients that diverge"},
            // former name of movement-simulation: still read, no longer generated
            {"simulation", "true", PropertyKind::Bool, 0, 0, nullptr,
             "former name of movement-simulation, still read, no longer generated"},
            {"server-authoritative-movement-strict", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, movement-simulation corrects smaller differences too; no effect without it"},
            {"server-authoritative-dismount-strict", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, the server decides where a player lands when leaving a mount"},
            {"server-authoritative-entity-interactions-strict", "false", PropertyKind::Bool, 0, 0, nullptr,
             "accepted for the files of the official server, no effect yet"},
            {"server-authoritative-block-breaking", "false", PropertyKind::Bool, 0, 0, nullptr,
             "on, the server breaks the block when its own count of the progress is done"},
            {"server-authoritative-block-breaking-range-scalar", "1.5", PropertyKind::Float, 1, 0, nullptr,
             "multiplier of the reach allowed for block breaking, above 1; only with "
             "server-authoritative-block-breaking on"},
            {"server-authoritative-block-breaking-pick-range-scalar", "1.5", PropertyKind::Float, 0, 0, nullptr,
             "the official server's name for server-authoritative-block-breaking-range-scalar"},
            {"server-build-radius-ratio", "Disabled", PropertyKind::String, 0, 0, nullptr,
             "share of the view the server builds itself under client side generation, from 0 to 1; Disabled follows "
             "the hardware of each client"},
            {"player-position-acceptance-threshold", "0.5", PropertyKind::Float, 0, 0, nullptr,
             "squared distance in blocks a client may drift before movement-simulation corrects it"},
            {"player-tick-throttled-input-batch-size", "-1", PropertyKind::Int, -1, UNBOUNDED, nullptr,
             "movement inputs a late player may have waiting, the oldest are dropped past it; -1 for no limit"},
            {"player-tick-throttled-max-tick-credits", "-1", PropertyKind::Int, -1, UNBOUNDED, nullptr,
             "ticks a late player may catch up on, -1 for no limit"},
            {"player-movement-action-direction-threshold", "0.85", PropertyKind::Float, 0, 0, nullptr,
             "how straight a player must look at what they attack, from 0 to 1"},
            {"predicted-knockback", "false", PropertyKind::Bool, 0, 0, nullptr,
             "Falcon only: on, the others see a player with a ping of 50 ms or more fly off as soon as "
             "it is hit, then slide to where it really is; hits follow what the attacker sees"},
            {"predicted-knockback-max-ping", "500", PropertyKind::Int, 50, 1000, nullptr,
             "ping in milliseconds over which a player is shown where it really is, as without predicted-knockback: the "
             "higher, the more of its way is a guess"},
            {"allow-inbound-script-debugging", "false", PropertyKind::Bool, 0, 0, nullptr,
             "accepted for the files of the official server, no effect yet"},
            {"allow-outbound-script-debugging", "false", PropertyKind::Bool, 0, 0, nullptr,
             "accepted for the files of the official server, no effect yet"},
            {"script-debugger-auto-attach", "disabled", PropertyKind::String, 0, 0, nullptr,
             "accepted for the files of the official server, no effect yet"},
            {"disable-persona", "false", PropertyKind::Bool, 0, 0, nullptr,
             "accepted for the files of the official server, no effect yet"},
            {"fluid-budget-ms", "20", PropertyKind::Int, -1, UNBOUNDED, nullptr,
             "accepted for the files of the official server, no effect yet"},
            {"auto-compaction-interval", "360", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "seconds between two compactions of the world's database, done when the world is quiet; 0 never compacts"},
            {"max-inbound-packets-per-second", "2500", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "packets one client may send per second before it is disconnected, 0 for no limit"},
            // a new name for max-game-packets-per-second: the 80 it wrote in the files refused players breaking
            // blocks fast in creative
            {"max-player-packets-per-second", "400", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "packets one player may send per second on average before being disconnected, with a reserve for lag "
             "spikes; chunk, pack and latency packets are not counted, 0 for no limit"},
            {"max-commands-per-second", "10", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "commands one player may run per second, 0 for no limit"},
            {"disabled-commands", "", PropertyKind::String, 0, 0, nullptr,
             "commands closed to players who are not operators, comma separated; me,tell stops the messages sent "
             "outside the chat"},
            {"max-chat-messages-per-second", "2", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "chat messages one player may send per second, 0 for no limit"},
            {"max-form-responses-per-second", "20", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "form responses one player may send per second, 0 for no limit"},
            {"max-movement-packets-per-second", "40", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "movement packets one player may send per second, 0 for no limit"},
            {"max-chat-message-length", "512", PropertyKind::Int, 0, UNBOUNDED, nullptr,
             "bytes of a chat message, a longer one is dropped; 0 for no limit"},
            {"wasm-plugin-memory-mb", "64", PropertyKind::Int, 1, 4096, nullptr,
             "memory one WebAssembly plugin may use, in megabytes"},
            {"wasm-plugin-fuel", "10000000", PropertyKind::Int, 1, UNBOUNDED, nullptr,
             "fuel units one call into a WebAssembly plugin may burn"},
            {"wasm-plugin-disk-mb", "64", PropertyKind::Int, 1, 65536, nullptr,
             "disk space the data folder of one WebAssembly plugin may use, in megabytes"},
            {"transport", "nethernet", PropertyKind::Enum, 0, 0, "nethernet",
             "network transport the players connect over"},
            {"signaling-certificate", "", PropertyKind::String, 0, 0, nullptr,
             "Falcon only: PEM chain and key for https on the signaling port; the game tries https before http"},
            {"signaling-private-key", "", PropertyKind::String, 0, 0, nullptr,
             "private key matching signaling-certificate"},
            {"signaling-extra-port", "0", PropertyKind::Int, 0, 65535, nullptr,
             "Falcon only: second signaling listener, 0 for none; the game tries 443 and 80 by itself only when "
             "server-port is 19132"},
            {"signaling-acme-domain", "", PropertyKind::String, 0, 0, nullptr,
             "Falcon only: domain the players type, empty for no ACME; the certificate lands in certificates/"},
            {"signaling-acme-email", "", PropertyKind::String, 0, 0, nullptr,
             "contact email of the ACME account"},
            {"signaling-acme-directory", "https://acme-v02.api.letsencrypt.org/directory", PropertyKind::String, 0, 0,
             nullptr, "ACME directory the certificate is requested from"},
            {"signaling-acme-challenge", "tls-alpn-01", PropertyKind::Enum, 0, 0, "tls-alpn-01,http-01",
             "tls-alpn-01 answers on TCP 443, http-01 on TCP 80"}};

    return definitions;
}

const PropertyDefinition *PropertiesSettings::findDefinition(const std::string &key) {
    static const auto byKey = [] {
        const auto &definitions = getDefinitions();
        std::unordered_map<std::string_view, const PropertyDefinition *> index;
        index.reserve(definitions.size());
        for (const PropertyDefinition &definition: definitions)
            index.emplace(definition.mKey, &definition);
        return index;
    }();

    const auto found = byKey.find(key);
    return found == byKey.end() ? nullptr : found->second;
}

std::string PropertiesSettings::getContents(const std::unordered_map<std::string, std::string> &values) {
    std::string contents;

    for (const PropertyDefinition &definition: getDefinitions()) {
        const std::string key = definition.mKey;
        if (isInputOnly(key))
            continue;

        const auto value = values.find(key);
        contents += "# ";
        contents += definition.mDescription;
        contents += "\n" + key + "=";
        contents += value == values.end() ? definition.mDefault : value->second;
        contents += "\n";
    }

    return contents;
}

std::string PropertiesSettings::getDefaultContents() {
    return getContents({});
}

PropertiesSettings::PropertiesSettings() : mLoaded(false) {
    _resolveTickSettings();
}

PropertiesSettings::PropertiesSettings(const std::string &path) : mLoaded(false) {
    load(path);
}

std::string PropertiesSettings::_trim(const std::string &value) {
    size_t start = 0;
    size_t end = value.size();

    while (start < end && (value[start] == ' ' || value[start] == '\t' || value[start] == '\r'))
        start++;

    while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r'))
        end--;

    return value.substr(start, end - start);
}

void PropertiesSettings::_writeDefault(const std::string &path) {
    std::ofstream file(path);
    if (!file.is_open())
        return;

    file << getDefaultContents();
}

bool PropertiesSettings::_isValidValue(const PropertyDefinition &definition, const std::string &value) {
    switch (definition.mKind) {
        case PropertyKind::String:
            return true;
        case PropertyKind::Bool:
            if (std::string(definition.mKey) == "movement-simulation" || std::string(definition.mKey) == "simulation"
                || std::string(definition.mKey) == "server-authoritative-block-breaking"
                || std::string(definition.mKey) == "disable-client-vibrant-visuals")
                return value == "true" || value == "false";
            return value == "true" || value == "false" || value == "1" || value == "0";
        case PropertyKind::Int: {
            if (!isInteger(value))
                return false;

            const long parsed = std::strtol(value.c_str(), nullptr, 10);
            return parsed >= definition.mMinimum && parsed <= definition.mMaximum;
        }
        case PropertyKind::Float:
            if (!isFloating(value))
                return false;
            if (std::string(definition.mKey) == "server-authoritative-block-breaking-range-scalar"
                || std::string(definition.mKey) == "server-authoritative-block-breaking-pick-range-scalar") {
                const float scalar = std::strtof(value.c_str(), nullptr);
                return std::isfinite(scalar) && scalar > 1.0f;
            }
            return true;
        case PropertyKind::Enum:
            return isListed(value, definition.mValues);
    }

    return true;
}

void PropertiesSettings::_validate() {
    mInvalid.clear();

    for (const PropertyDefinition &definition: getDefinitions()) {
        const auto it = mProperties.find(definition.mKey);
        if (it == mProperties.end())
            continue;

        if (it->second.empty() && definition.mKind != PropertyKind::String) {
            it->second = definition.mDefault;
            continue;
        }

        if (_isValidValue(definition, it->second))
            continue;

        mInvalid.push_back(std::string(definition.mKey) + "=" + it->second);
        it->second = definition.mDefault;
    }
}

void PropertiesSettings::_resolveTickSettings() {
    mTickDistance = getInt("tick-distance");
    mServerPerformanceWarningThresholdMs = getInt("server-performance-warning-threshold-ms");
    mServerPerformanceWarningCooldownMinutes = getInt("server-performance-warning-cooldown-minutes");
    mPlayerPositionAcceptanceThreshold = getFloat("player-position-acceptance-threshold");
    mPlayerMovementActionDirectionThreshold = getFloat("player-movement-action-direction-threshold");
    mPredictedKnockback = getBool("predicted-knockback");
    mPredictedKnockbackMaxPing = getInt("predicted-knockback-max-ping");
    mPlayerTickThrottledInputBatchSize = getInt("player-tick-throttled-input-batch-size");
    mPlayerTickThrottledMaxTickCredits = getInt("player-tick-throttled-max-tick-credits");
    mDisabledCommands = _getList("disabled-commands");
}

void PropertiesSettings::_resolveMovementSettings() {
    mServerAuthoritativeMovementStrict = getBool("server-authoritative-movement-strict");
    // a file predating movement-simulation keeps its behaviour: the former name if set, else strict mode:
    // it asks for the simulation, and used to get it by default
    if (hasProperty("movement-simulation"))
        mMovementSimulation = getBool("movement-simulation");
    else if (hasProperty("simulation"))
        mMovementSimulation = getBool("simulation");
    else
        mMovementSimulation = mServerAuthoritativeMovementStrict;
}

std::vector<std::string> PropertiesSettings::getAutoloadWorlds() const {
    return _getList("worlds-autoload");
}

std::vector<std::string> PropertiesSettings::getTrustedProxies() const {
    return _getList("trusted-proxies");
}

std::vector<std::string> PropertiesSettings::_getList(const std::string &key) const {
    std::vector<std::string> names;
    std::stringstream list(getString(key));
    std::string name;
    while (std::getline(list, name, ',')) {
        const size_t first = name.find_first_not_of(" \t");
        const size_t last = name.find_last_not_of(" \t");
        if (first != std::string::npos)
            names.push_back(name.substr(first, last - first + 1));
    }
    return names;
}

TransportLayer PropertiesSettings::getTransportLayer() const {
    const std::string value = getString("transport");

    if (value.empty() || value == "nethernet")
        return TransportLayer::NetherNet;

    return TransportLayer::Unknown;
}

namespace {
    // settings that changed name, rewritten in the file at the next start
    const std::map<std::string, std::string, std::less<>> RENAMED = {
            {"experimental-predicted-knockback", "predicted-knockback"},
            {"experimental-predicted-knockback-max-ping", "predicted-knockback-max-ping"}};
}

void PropertiesSettings::_renameFormerKeys(const std::string &path) {
    std::ifstream input(path);
    if (!input.is_open())
        return;

    std::vector<std::string> lines;
    std::set<std::string> keys;
    bool renamed = false;
    const auto keyOf = [](const std::string &line) {
        const std::string trimmed = _trim(line);
        const size_t separator = trimmed.find('=');
        return trimmed.empty() || trimmed[0] == '#' || separator == std::string::npos
                       ? std::string()
                       : _trim(trimmed.substr(0, separator));
    };
    for (std::string line; std::getline(input, line);) {
        const std::string key = keyOf(line);
        keys.insert(key);
        renamed |= RENAMED.contains(key);
        lines.push_back(std::move(line));
    }
    input.close();
    if (!renamed)
        return;

    std::vector<std::string> kept;
    for (const std::string &line: lines) {
        const auto former = RENAMED.find(keyOf(line));
        if (former == RENAMED.end()) {
            kept.push_back(line);
            continue;
        }
        // the description over it names the old setting
        const bool described = !kept.empty() && kept.back().starts_with("# ")
                               && kept.back().find("experimental") != std::string::npos;
        if (described)
            kept.pop_back();
        // already there under its new name: that one was written last
        if (!keys.insert(former->second).second)
            continue;
        if (described)
            kept.push_back(std::string("# ") + findDefinition(former->second)->mDescription);
        kept.push_back(former->second + line.substr(line.find('=')));
    }

    std::ofstream output(path, std::ios::trunc);
    for (const std::string &line: kept)
        output << line << "\n";
}

bool PropertiesSettings::load(const std::string &path) {
    mPath = path;
    mProperties.clear();
    mLoaded = false;
    _renameFormerKeys(path);

    std::ifstream file(path);
    if (!file.is_open()) {
        _writeDefault(path);
        file.open(path);
    }

    if (!file.is_open()) {
        _resolveTickSettings();
        return false;
    }

    std::string line;
    while (std::getline(file, line)) {
        const std::string trimmed = _trim(line);
        if (trimmed.empty() || trimmed[0] == '#')
            continue;

        const size_t separator = trimmed.find('=');
        if (separator == std::string::npos)
            continue;

        const std::string key = _trim(trimmed.substr(0, separator));
        if (key.empty())
            continue;

        const std::string value = _trim(trimmed.substr(separator + 1));
        // still there when the file could not be written
        if (const auto renamed = RENAMED.find(key); renamed != RENAMED.end())
            mProperties.try_emplace(renamed->second, value);
        else
            mProperties[key] = value;
    }

    _validate();
    _resolveMovementSettings();
    _resolveTickSettings();

    mLoaded = true;
    return true;
}

bool PropertiesSettings::setProperty(const std::string &key, const std::string &value) {
    mProperties[key] = value;
    _resolveMovementSettings();
    _resolveTickSettings();

    std::vector<std::string> lines;
    bool replaced = false;

    std::ifstream input(mPath);
    std::string line;
    while (std::getline(input, line)) {
        const std::string trimmed = _trim(line);
        const size_t separator = trimmed.find('=');
        if (!replaced && !trimmed.empty() && trimmed[0] != '#' && separator != std::string::npos
            && _trim(trimmed.substr(0, separator)) == key) {
            lines.push_back(key + "=" + value);
            replaced = true;
            continue;
        }

        lines.push_back(line);
    }
    input.close();

    if (!replaced)
        lines.push_back(key + "=" + value);

    std::ofstream output(mPath, std::ios::trunc);
    if (!output.is_open())
        return false;

    for (const std::string &entry: lines)
        output << entry << "\n";

    return true;
}

std::vector<std::string> PropertiesSettings::addMissingProperties() {
    if (!mLoaded)
        return {};

    std::vector<std::pair<std::string, std::string>> missing;
    std::string contents;
    for (const PropertyDefinition &definition: getDefinitions()) {
        const std::string key = definition.mKey;
        // set under its other name: written too, it would win over the line the owner edits
        bool named = hasProperty(key) || isInputOnly(key);
        for (const auto &[other, setting]: INPUT_ONLY)
            named |= setting == key && hasProperty(other);
        if (named)
            continue;

        // its value follows another setting while the file lacks it: the one in use is kept
        const std::string value = key == "movement-simulation" ? (mMovementSimulation ? "true" : "false")
                                                               : definition.mDefault;
        contents += std::string("# ") + definition.mDescription + "\n" + key + "=" + value + "\n";
        missing.emplace_back(key, value);
    }
    if (missing.empty())
        return {};

    // the last line of a file edited by hand often has no end
    bool ended = true;
    {
        std::ifstream input(mPath, std::ios::binary | std::ios::ate);
        if (input.is_open() && input.tellg() > 0) {
            input.seekg(-1, std::ios::end);
            ended = input.get() == '\n';
        }
    }

    // added at the end, never written over: a failure leaves what the owner had
    std::ofstream output(mPath, std::ios::app);
    if (!output.is_open())
        return {};
    if (!ended)
        output << "\n";
    output << contents;
    output.flush();
    if (!output)
        return {};

    std::vector<std::string> added;
    for (auto &[key, value]: missing) {
        added.push_back(key);
        mProperties[key] = std::move(value);
    }
    return added;
}

bool PropertiesSettings::_isKnownProperty(const std::string &key) {
    return findDefinition(key) != nullptr;
}

std::string PropertiesSettings::getUnknownContents() const {
    std::map<std::string, std::string> unknown;

    for (const auto &entry: mProperties) {
        if (!_isKnownProperty(entry.first))
            unknown.insert(entry);
    }

    std::string contents("{");
    for (const auto &entry: unknown) {
        if (contents.size() > 1)
            contents += ", ";

        contents += entry.first;
        contents += "=";
        contents += entry.second;
    }

    contents += "}";
    return contents;
}

bool PropertiesSettings::hasProperty(const std::string &key) const {
    return mProperties.find(key) != mProperties.end();
}

std::string PropertiesSettings::getString(const std::string &key, const std::string &defaultValue) const {
    auto it = mProperties.find(key);
    return it == mProperties.end() ? defaultValue : it->second;
}

int PropertiesSettings::getInt(const std::string &key, int defaultValue) const {
    auto it = mProperties.find(key);
    if (it == mProperties.end() || it->second.empty())
        return defaultValue;

    return atoi(it->second.c_str());
}

float PropertiesSettings::getServerBuildRadiusRatio() const {
    const std::string value = getString("server-build-radius-ratio");
    if (value.empty() || value == "Disabled")
        return -1.0f;

    char *end = nullptr;
    const float ratio = std::strtof(value.c_str(), &end);
    if (end == value.c_str() || *end != '\0' || !(ratio >= 0.0f && ratio <= 1.0f))
        return -1.0f;

    return ratio;
}

float PropertiesSettings::getFloat(const std::string &key, float defaultValue) const {
    auto it = mProperties.find(key);
    if (it == mProperties.end() || it->second.empty())
        return defaultValue;

    return (float) atof(it->second.c_str());
}

bool PropertiesSettings::getBool(const std::string &key, bool defaultValue) const {
    auto it = mProperties.find(key);
    if (it == mProperties.end() || it->second.empty())
        return defaultValue;

    return it->second == "true" || it->second == "1";
}

std::string PropertiesSettings::getString(const char *key) const {
    const PropertyDefinition *definition = findDefinition(key);
    return getString(key, definition == nullptr ? std::string() : definition->mDefault);
}

int PropertiesSettings::getInt(const char *key) const {
    const PropertyDefinition *definition = findDefinition(key);
    const int fallback = definition == nullptr ? 0 : atoi(definition->mDefault);
    return getInt(key, fallback);
}

float PropertiesSettings::getFloat(const char *key) const {
    const PropertyDefinition *definition = findDefinition(key);
    const float fallback = definition == nullptr ? 0.0f : (float) atof(definition->mDefault);
    return getFloat(key, fallback);
}

bool PropertiesSettings::getBool(const char *key) const {
    const PropertyDefinition *definition = findDefinition(key);
    const bool fallback = definition != nullptr
                          && (std::string(definition->mDefault) == "true" || std::string(definition->mDefault) == "1");
    return getBool(key, fallback);
}

float PropertiesSettings::getServerAuthoritativeBlockBreakingRangeScalar() const {
    // Falcon's spelling first; the BDS pick-range spelling stays for existing files
    const char *key = hasProperty("server-authoritative-block-breaking-range-scalar")
                              ? "server-authoritative-block-breaking-range-scalar"
                              : "server-authoritative-block-breaking-pick-range-scalar";
    const float scalar = getFloat(key);
    return std::isfinite(scalar) && scalar > 1.0f ? scalar : 1.5f;
}

GameType PropertiesSettings::getGameType() const {
    const std::string value = getString("gamemode");

    if (value == "creative" || value == "1")
        return GameType::Creative;
    if (value == "adventure" || value == "2")
        return GameType::Adventure;
    if (value == "spectator" || value == "6")
        return GameType::Spectator;

    return GameType::Survival;
}

Difficulty PropertiesSettings::getDifficulty() const {
    const std::string value = getString("difficulty");

    if (value == "peaceful" || value == "0")
        return Difficulty::Peaceful;
    if (value == "normal" || value == "2")
        return Difficulty::Normal;
    if (value == "hard" || value == "3")
        return Difficulty::Hard;

    return Difficulty::Easy;
}

PlayerPermission PropertiesSettings::getDefaultPlayerPermissionLevel() const {
    const std::string value = getString("default-player-permission-level");

    if (value == "visitor")
        return PlayerPermission::Visitor;
    if (value == "operator")
        return PlayerPermission::Operator;

    return PlayerPermission::Member;
}

// the highest rank /op may grant; a rank above it stays reachable by hand-editing the op list
CommandPermission PropertiesSettings::getMaxOpPermissionLevel() const {
    const std::string value = getString("op-permission-level");

    if (value == "admin")
        return CommandPermission::Admin;
    if (value == "host")
        return CommandPermission::Host;
    if (value == "owner")
        return CommandPermission::Owner;

    return CommandPermission::GameDirectors;
}

ContentLogLevel PropertiesSettings::getContentLogLevel() const {
    const std::string value = getString("content-log-level");

    if (value == "error")
        return ContentLogLevel::Error;
    if (value == "warning")
        return ContentLogLevel::Warning;
    if (value == "verbose")
        return ContentLogLevel::Verbose;

    return ContentLogLevel::Info;
}

NetworkSettingsPacket::CompressionAlgorithm PropertiesSettings::getCompressionAlgorithm() const {
    if (getString("compression-algorithm") == "snappy")
        return NetworkSettingsPacket::CompressionAlgorithm::Snappy;

    return NetworkSettingsPacket::CompressionAlgorithm::ZLib;
}

ChatRestrictionLevel PropertiesSettings::getChatRestrictionLevel() const {
    const std::string value = getString("chat-restriction");

    if (value == "Dropped")
        return ChatRestrictionLevel::Dropped;
    if (value == "Disabled")
        return ChatRestrictionLevel::Disabled;

    return ChatRestrictionLevel::None;
}
