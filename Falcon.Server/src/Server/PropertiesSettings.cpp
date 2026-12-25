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

const std::vector<PropertyDefinition> &PropertiesSettings::getDefinitions() {
    static const std::vector<PropertyDefinition> definitions = {
            {"server-name", "Falcon Server", PropertyKind::String, 0, 0, nullptr},
            {"language", "en_US", PropertyKind::String, 0, 0, nullptr},
            {"gamemode", "survival", PropertyKind::Enum, 0, 0, "survival,creative,adventure,spectator"},
            {"force-gamemode", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"difficulty", "easy", PropertyKind::Enum, 0, 0, "peaceful,easy,normal,hard"},
            {"allow-cheats", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"max-players", "10", PropertyKind::Int, 1, UNBOUNDED, nullptr},
            {"online-mode", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"network-encryption", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"allow-list", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"server-port", "19132", PropertyKind::Int, 1, 65535, nullptr},
            {"server-portv6", "19133", PropertyKind::Int, 1, 65535, nullptr},
            {"enable-redstone", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"enable-mob-ai", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"enable-natural-spawning", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"enable-nether", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"enable-end", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"enable-lan-visibility", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"view-distance", "32", PropertyKind::Int, 4, 96, nullptr},
            {"tick-distance", "4", PropertyKind::Int, 4, 12, nullptr},
            {"server-performance-warning-threshold-ms", "125", PropertyKind::Int, -UNBOUNDED - 1, UNBOUNDED, nullptr},
            {"server-performance-warning-cooldown-minutes", "2", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"player-idle-timeout", "30", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-threads", "8", PropertyKind::Int, 0, 256, nullptr},
            // Falcon only: threads encoding the tick's chunk packets beside the main thread before the players' tick;
            // 0 encodes each at its send
            {"chunk-encode-threads", "0", PropertyKind::Int, 0, 64, nullptr},
            {"autosave-interval", "6000", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"level-name", "Bedrock level", PropertyKind::String, 0, 0, nullptr},
            {"level-seed", "", PropertyKind::String, 0, 0, nullptr},
            {"worlds-autoload", "", PropertyKind::String, 0, 0, nullptr},
            {"default-player-permission-level", "member", PropertyKind::Enum, 0, 0, "visitor,member,operator"},
            {"op-permission-level", "operator", PropertyKind::Enum, 0, 0, "operator,admin,host,owner"},
            {"texturepack-required", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"content-log-file-enabled", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"content-log-console-output-enabled", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"content-log-level", "info", PropertyKind::Enum, 0, 0, "error,warning,info,verbose"},
            {"compression-threshold", "1", PropertyKind::Int, 0, 65535, nullptr},
            {"compression-algorithm", "zlib", PropertyKind::Enum, 0, 0, "zlib,snappy"},
            {"any-version", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"chat-restriction", "None", PropertyKind::Enum, 0, 0, "None,Dropped,Disabled"},
            {"disable-player-interaction", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"client-side-chunk-generation-enabled", "false", PropertyKind::Bool, 0, 0, nullptr},
            // Falcon only: structures whose chunks stay on the server under client side generation, because
            // Falcon does not generate them exactly yet and the client's copy would differ from the server's.
            {"client-side-chunk-generation-server-structures",
             "village,temple,shipwreck,monument,ancient_city,trial_chambers", PropertyKind::String, 0, 0, nullptr},
            {"block-network-ids-are-hashes", "true", PropertyKind::Bool, 0, 0, nullptr},
            // Falcon only: clients ask for a chunk section by section, as from the game's own server, instead of
            // getting it whole
            {"sub-chunk-requests-enabled", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"disable-custom-skins", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"allow-unofficial-clients", "false", PropertyKind::Bool, 0, 0, nullptr},
            // the game's client sends no identity when it joins from the LAN worlds list, and the game takes it
            {"allow-lan-without-identity", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"emit-server-telemetry", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"check-version-updates", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"disable-client-vibrant-visuals", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"skin-change-cooldown", "30", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"spawn-protection", "16", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            // Replays player movement server-side and corrects clients that diverge. Packet validity checks do not
            // depend on it. server-authoritative-movement-strict only tightens this simulation.
            {"movement-simulation", "false", PropertyKind::Bool, 0, 0, nullptr},
            // former name of movement-simulation: still read, no longer generated
            {"simulation", "true", PropertyKind::Bool, 0, 0, nullptr},
            {"server-authoritative-movement-strict", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"server-authoritative-dismount-strict", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"server-authoritative-entity-interactions-strict", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"server-authoritative-block-breaking", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"server-authoritative-block-breaking-range-scalar", "1.5", PropertyKind::Float, 1, 0, nullptr},
            {"server-authoritative-block-breaking-pick-range-scalar", "1.5", PropertyKind::Float, 0, 0, nullptr},
            {"server-build-radius-ratio", "Disabled", PropertyKind::String, 0, 0, nullptr},
            {"player-position-acceptance-threshold", "0.5", PropertyKind::Float, 0, 0, nullptr},
            // 1.26.10 movement settings: -1 for both policy limits
            {"player-tick-throttled-input-batch-size", "-1", PropertyKind::Int, -1, UNBOUNDED, nullptr},
            {"player-tick-throttled-max-tick-credits", "-1", PropertyKind::Int, -1, UNBOUNDED, nullptr},
            {"player-movement-action-direction-threshold", "0.85", PropertyKind::Float, 0, 0, nullptr},
            {"allow-inbound-script-debugging", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"allow-outbound-script-debugging", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"script-debugger-auto-attach", "disabled", PropertyKind::String, 0, 0, nullptr},
            {"disable-persona", "false", PropertyKind::Bool, 0, 0, nullptr},
            {"fluid-budget-ms", "20", PropertyKind::Int, -1, UNBOUNDED, nullptr},
            {"auto-compaction-interval", "360", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-inbound-packets-per-second", "2500", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-commands-per-second", "10", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-chat-messages-per-second", "2", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-form-responses-per-second", "20", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-movement-packets-per-second", "40", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"max-chat-message-length", "512", PropertyKind::Int, 0, UNBOUNDED, nullptr},
            {"wasm-plugin-memory-mb", "64", PropertyKind::Int, 1, 4096, nullptr},
            {"wasm-plugin-fuel", "10000000", PropertyKind::Int, 1, UNBOUNDED, nullptr},
            {"wasm-plugin-disk-mb", "64", PropertyKind::Int, 1, 65536, nullptr},
            {"transport", "nethernet", PropertyKind::Enum, 0, 0, "nethernet"},
            // Falcon only: PEM chain and key for https on the signaling port; the game tries https before http
            {"signaling-certificate", "", PropertyKind::String, 0, 0, nullptr},
            {"signaling-private-key", "", PropertyKind::String, 0, 0, nullptr},
            // Falcon only: second signaling listener, 0 for none; the game probes 443 and 80 beside port 19132 only
            {"signaling-extra-port", "0", PropertyKind::Int, 0, 65535, nullptr},
            // Falcon only: domain the players type, empty for no ACME; the certificate lands in certificates/
            {"signaling-acme-domain", "", PropertyKind::String, 0, 0, nullptr},
            {"signaling-acme-email", "", PropertyKind::String, 0, 0, nullptr},
            {"signaling-acme-directory", "https://acme-v02.api.letsencrypt.org/directory", PropertyKind::String, 0, 0,
             nullptr},
            // tls-alpn-01 answers on TCP 443, http-01 on TCP 80
            {"signaling-acme-challenge", "tls-alpn-01", PropertyKind::Enum, 0, 0, "tls-alpn-01,http-01"}};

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

std::string PropertiesSettings::getDefaultContents() {
    std::string contents;

    for (const PropertyDefinition &definition: getDefinitions()) {
        // BDS spelling and former names accepted on input, never generated alongside
        if (std::string(definition.mKey) == "server-authoritative-block-breaking-pick-range-scalar"
            || std::string(definition.mKey) == "simulation")
            continue;
        contents += definition.mKey;
        contents += "=";
        contents += definition.mDefault;
        contents += "\n";
    }

    return contents;
}

PropertiesSettings::PropertiesSettings() : mLoaded(false) {}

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
    std::vector<std::string> names;
    std::stringstream list(getString("worlds-autoload"));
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

bool PropertiesSettings::load(const std::string &path) {
    mPath = path;
    mProperties.clear();
    mLoaded = false;

    std::ifstream file(path);
    if (!file.is_open()) {
        _writeDefault(path);
        file.open(path);
    }

    if (!file.is_open())
        return false;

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

        mProperties[key] = _trim(trimmed.substr(separator + 1));
    }

    _validate();
    _resolveMovementSettings();

    mLoaded = true;
    return true;
}

bool PropertiesSettings::setProperty(const std::string &key, const std::string &value) {
    mProperties[key] = value;
    _resolveMovementSettings();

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
