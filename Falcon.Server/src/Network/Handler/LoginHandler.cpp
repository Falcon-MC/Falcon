#include "Network/Handler/LoginHandler.h"
#include "World/Actor/Movement/MovementConstants.h"

#include "Scripting/Content/CustomContentRegistry.h"

#include "World/Level/Block/Components/CreativeContentTable.h"
#include "World/Level/Block/DataDrivenBlockDefinitions.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/VoxelShapeRegistry.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Json/PackJson.h"
#include "Core/NBT/NbtIo.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/VanillaActorTable.h"
#include "World/Actor/Player/FogStack.h"
#include "World/Actor/Player/PlayerAbility.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Inventory/BannerRecipes.h"
#include "World/Inventory/GridRecipes.h"
#include "World/Inventory/CartographyRecipes.h"
#include "World/Item/ItemNetworkIdTable.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Level.h"
#include "Network/ClientAttestation.h"
#include "Network/ConnectionRequest.h"
#include "Network/Crypto/EncryptionHandshake.h"
#include "Network/Crypto/KeyPair.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/LoginChainVerifier.h"
#include "Network/PacketMiddlewares.h"
#include "Network/ProxyLogin.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "Network/Handler/NetworkHandler.h"
#include "Core/Text/StringUtil.h"
#include "Core/Event/EventBus.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AvailableCommandsPacket.h"
#include "Protocol/Packets/AvailableActorIdentifiersPacket.h"
#include "Protocol/Packets/BiomeDefinitionListPacket.h"
#include "Protocol/Packets/DimensionDataPacket.h"
#include "Protocol/Packets/CreativeContentPacket.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "Protocol/Packets/CameraPresetsPacket.h"
#include "Server/CameraPresetRegistry.h"
#include "Protocol/Packets/ItemRegistryPacket.h"
#include "Protocol/Packets/JigsawStructureDataPacket.h"
#include "Protocol/Packets/LoginPacket.h"
#include "Protocol/Packets/PlayerListPacket.h"
#include "Protocol/Codec/ProtocolCodecRegistry.h"
#include "Protocol/Packets/PlayStatusPacket.h"
#include "Protocol/Packets/NetworkSettingsPacket.h"
#include "Protocol/Packets/RequestNetworkSettingsPacket.h"
#include "Protocol/Packets/ResourcePackChunkDataPacket.h"
#include "Protocol/Packets/ResourcePackChunkRequestPacket.h"
#include "Protocol/Packets/ResourcePackClientResponsePacket.h"
#include "Protocol/Packets/ResourcePackDataInfoPacket.h"
#include "Protocol/Packets/ResourcePackStackPacket.h"
#include "Protocol/Packets/ResourcePacksInfoPacket.h"
#include "Protocol/Packets/ServerToClientHandshakePacket.h"
#include "Protocol/Packets/SyncActorPropertyPacket.h"
#include "Protocol/Packets/StartGamePacket.h"
#include "Protocol/Packets/SetTimePacket.h"
#include "Protocol/Packets/UpdateAbilitiesPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"
#include "World/Level/BonusChest.h"
#include "World/Level/Biome/BiomeRegistry.h"
#include "World/Level/World.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Server/PlayerAccess.h"
#include "Server/PropertiesSettings.h"
#include "Server/AllowList.h"
#include "Server/BanList.h"
#include "Server/Commands/CommandLists.h"
#include "Server/Localization.h"
#include "Server/MessageChannels.h"
#include "Server/MuteList.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/ScriptEngine.h"
#include "Resources/ResourcePackManager.h"
#include "World/Item/ArmorTrims.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct PendingPlayerLogin {
    bool mHandshakeReady = false;
    bool mSigned = false;
    bool mVouched = false;
    bool mUsesAccountKey = false;
    std::string mClientData;
    std::string mName;
    std::string mUuid;
    std::string mXuid;
};

namespace {
    using LoginStep = void (*)(ServerNetworkHandler &, const NetworkIdentifier &, ServerPlayer &);

    // goes on with next once the middlewares of the step let the player through, at once without any
    void holdAtStep(ServerNetworkHandler &owner, PacketMiddlewares::Step step, const NetworkIdentifier &id,
                    ServerPlayer &player, LoginStep next) {
        PacketMiddlewares &middlewares = owner.getMiddlewares();
        if (!middlewares.watches(step, player.getRuntimeId())) {
            next(owner, id, player);
            return;
        }

        middlewares.hold(step, player.getRuntimeId(), [&owner, id, next](PacketMiddlewares::Answer answer,
                                                                        const std::string &reason) {
            const auto held = owner.getPlayers().find(id);
            if (held == owner.getPlayers().end() || owner.isLeaving(id))
                return;
            try {
                if (answer == PacketMiddlewares::Answer::Next) {
                    next(owner, id, held->second);
                    return;
                }
                LOG_INFO(LogAreaID::Server, "Player %s was refused by a middleware", held->second.getName().c_str());
                const bool late = answer == PacketMiddlewares::Answer::Expired;
                const char *fallback = late ? "disconnectionScreen.timeout" : "disconnectionScreen.noReason";
                owner._disconnect(id, late ? DisconnectReason::Timeout : DisconnectReason::NotAllowed,
                                  reason.empty() ? std::string(fallback) : reason);
                // not erased here: this may run inside a walk over the players
            } catch (...) {
                owner.closeAfterException(id);
            }
        });
    }

    // the client's download bar moves once per chunk; the 100 it asks for at once must also fit the 16 MiB
    // send queue of a NetherNet connection
    const int64_t RESOURCE_PACK_CHUNK_SIZE = 128 * 1024;
    using MovementPhysics::PLAYER_BASE_OFFSET;
    const char *const ENABLED_EXPERIMENTS[] = {"data_driven_vanilla_blocks_and_items"};

    // the definition the game gives every script dimension
    const int32_t CUSTOM_DIMENSION_GENERATOR = 5;
    const char *const CUSTOM_DIMENSION_BIOME = "minecraft:ocean";
    const int32_t CUSTOM_DIMENSION_CLOUD_HEIGHT = 128;

    // Falcon's own toggles, then the ones the world's level.dat turns on
    std::vector<ExperimentData> enabledExperiments(ServerNetworkHandler &owner) {
        std::vector<std::string> names(std::begin(ENABLED_EXPERIMENTS), std::end(ENABLED_EXPERIMENTS));
        for (const std::string &name: owner.getLevel().getExperiments()) {
            if (std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(name);
        }

        std::vector<ExperimentData> experiments;
        for (const std::string &name: names) {
            ExperimentData experiment;
            experiment.mName = name;
            experiment.mEnabled = true;
            experiments.push_back(experiment);
        }
        return experiments;
    }

    Uuid listUuidFor(const ServerPlayer &player) {
        Uuid parsed = Uuid::fromString(player.getUuid());
        if (parsed.mostSignificantBits != 0 || parsed.leastSignificantBits != 0)
            return parsed;

        const std::hash<std::string> hasher;
        uint64_t most = hasher(player.getName() + "-most");
        const uint64_t least = hasher(player.getName() + "-least");
        if (most == 0)
            most = 1;

        return Uuid(most, least);
    }

    // what the client's recipe book needs to show the recipe; registered for the unlocking too
    void addUnlocking(ServerNetworkHandler &owner, CraftingRecipeEntry &entry, const std::string &recipeId,
                      const RecipeUnlockRequirement *requirement) {
        owner.getRecipeUnlockIndexMutable().add(recipeId, entry.mRecipeId, entry.mRecipeNetId, requirement);
        entry.mHasUnlockingRequirement = requirement != nullptr;
        if (requirement == nullptr)
            return;

        entry.mUnlockingContext = (int32_t) requirement->mContext;
        entry.mHasUnlockingIngredients = !requirement->mItems.empty();
        entry.mUnlockingIngredients.clear();
        for (RecipeIngredientEntry item: requirement->mItems) {
            if (item.mType == RecipeIngredientType::Name && item.mAuxValue < 0)
                item.mAuxValue = 0x7fff;
            entry.mUnlockingIngredients.push_back(std::move(item));
        }
    }

    std::string packRecipeId(uint32_t value) {
        std::string result(4, '\0');
        result[0] = (char) (value >> 24);
        result[1] = (char) (value >> 16);
        result[2] = (char) (value >> 8);
        result[3] = (char) value;
        return result;
    }

    std::string encodePacket(const Packet &packet, const PacketCodecContext &context) {
        if (!context.getCodec().supports(packet.getId()))
            return std::string();

        BinaryStream stream;
        packet.writeWithHeader(stream, context);
        return stream.getBuffer();
    }

    void sendSharedLoginPacket(ServerNetworkHandler &owner, const ServerPlayer &player,
                               ServerNetworkHandler::SharedLoginPacket kind,
                               const std::function<std::string(const PacketCodecContext &)> &encode) {
        const PacketCodecContext &context = owner.getCodecContext(player.getNetworkIdentifier());
        std::shared_ptr<const SharedPacket> &cached = owner.getSharedLoginPacket(
                kind, context.getCodec().getProtocolVersion());
        if (cached == nullptr)
            cached = std::make_shared<const SharedPacket>(encode(context));

        owner.getNetworkHandler().sendShared(player.getNetworkIdentifier(), cached);
    }

    Tag propertySchemaTag(const std::string &identifier, const std::vector<ActorPropertyDescription> &schema) {
        Tag properties = Tag::ofList(Tag::Type::Compound);
        for (const ActorPropertyDescription &property: schema) {
            if (!property.mClientSync)
                continue;
            Tag entry = Tag::ofCompound();
            entry.putString("name", property.mName);

            switch (property.mType) {
                case ActorPropertyDescription::Type::Float:
                    entry.putInt("type", 1);
                    entry.putFloat("min", property.mMinFloat);
                    entry.putFloat("max", property.mMaxFloat);
                    break;
                case ActorPropertyDescription::Type::Bool:
                    entry.putInt("type", 2);
                    break;
                case ActorPropertyDescription::Type::Enum: {
                    entry.putInt("type", 3);
                    Tag values = Tag::ofList(Tag::Type::String);
                    for (const std::string &value: property.mEnumValues)
                        values.addToList(Tag::ofString(value));
                    entry.put("enum", values);
                    break;
                }
                default:
                    entry.putInt("type", 0);
                    entry.putInt("min", property.mMinInt);
                    entry.putInt("max", property.mMaxInt);
                    break;
            }

            properties.addToList(entry);
        }

        Tag data = Tag::ofCompound();
        data.putString("type", identifier);
        data.put("properties", properties);
        return data;
    }

    void sendPropertySchema(ServerNetworkHandler &owner, const ServerPlayer &player, const std::string &identifier,
                            const std::vector<ActorPropertyDescription> &schema) {
        if (std::none_of(schema.begin(), schema.end(),
                         [](const ActorPropertyDescription &property) { return property.mClientSync; }))
            return;

        SyncActorPropertyPacket packet;
        packet.mData = propertySchemaTag(identifier, schema);
        owner.getNetworkHandler().send(player.getNetworkIdentifier(), packet, owner.getCodecContext());
    }
}

void LoginHandler::registerVanillaDefinitions(ServerNetworkHandler &owner) {
    for (const std::unique_ptr<Block> &block: VanillaBlocks::getAll()) {
        const BlockState item = block->getItemState();
        owner.getBlockDefinitions().registerDefinition(std::make_shared<BlockDefinition>(
                item.mName, BlockStateHasher::hash(item.mName, item.mStates), item.mStates));
    }

    for (size_t index = 0; index < ItemNetworkIdTable::getCount(); ++index) {
        const ItemNetworkIdEntry &entry = ItemNetworkIdTable::getEntries()[index];

        auto definition = std::make_shared<ItemDefinition>(entry.mIdentifier, entry.mNetworkId, entry.mComponentBased,
                                                           entry.mComponents);
        const Item *type = VanillaItems::fromIdentifier(entry.mIdentifier);
        definition->setDurabilityInTag(type != nullptr && type->keepsDurabilityInTag());
        owner.getItemDefinitions().registerDefinition(std::move(definition));
    }

    LOG_TRACE(LogAreaID::Server, "Registered %zu block(s) and %zu item definition(s)", VanillaBlocks::getAll().size(),
              owner.getItemDefinitions().size());
}

void LoginHandler::handleRequestNetworkSettings(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                                const RequestNetworkSettingsPacket &packet) {
    const int newest = ProtocolCodecRegistry::instance().getProtocolVersions().back();
    std::shared_ptr<const ProtocolCodec> codec = ProtocolCodecRegistry::instance().find(packet.mProtocolVersion);
    if (!owner.getProperties().getAnyVersion() && packet.mProtocolVersion != newest)
        codec = nullptr;
    if (codec == nullptr) {
        PlayStatusPacket status;
        status.mStatus = packet.mProtocolVersion < newest ? PlayStatusPacket::Status::LoginFailedClientOld
                                                          : PlayStatusPacket::Status::LoginFailedServerOld;

        owner.getNetworkHandler().send(id, status, owner.getCodecContext());
        owner.getNetworkHandler().flush(id);

        LOG_WARN(LogAreaID::Network, "%s uses protocol %d, which the server does not support", id.getAddress().c_str(),
                 packet.mProtocolVersion);
        // nothing more to say to it: left open, it could ask again for as long as it likes
        owner.getNetworkHandler().closeConnection(id);
        return;
    }

    owner.erasePlayer(id);
    auto inserted = owner.getPlayers().try_emplace(id, id, owner.allocateRuntimeId(), &owner);
    ServerPlayer &player = inserted.first->second;
    player.setCodec(std::move(codec));
    const PacketCodecContext &context = owner.getCodecContext(id);
    owner.getNetworkHandler().setSessionCodecContext(id, &context);

    NetworkSettingsPacket settings;
    settings.mCompressionThreshold = owner.getProperties().getCompressionThreshold();
    settings.mCompressionAlgorithm = owner.getProperties().getCompressionAlgorithm();
    settings.mClientThrottleEnabled = false;
    settings.mClientThrottleThreshold = 0;
    settings.mClientThrottleScalar = 0.0f;

    owner.getNetworkHandler().send(id, settings, context);

    owner.getNetworkHandler().flush(id);
    const CompressedNetworkPeer::CompressionAlgorithm algorithm =
            settings.mCompressionAlgorithm == NetworkSettingsPacket::CompressionAlgorithm::Snappy
                    ? CompressedNetworkPeer::CompressionAlgorithm::Snappy
                    : CompressedNetworkPeer::CompressionAlgorithm::ZLib;
    owner.getNetworkHandler().enableCompression(id, algorithm, settings.mCompressionThreshold);

    player.setLoginState(ServerPlayer::LoginState::NetworkSettingsSent);
    owner.extendLoginDeadline(id);
}

namespace {
    // the number of the player in the list of actors
    const int32_t PLAYER_LIST_ID = 257;

    // empty, or hex digits and dashes: 36 characters at most
    bool isUuidShaped(const std::string &uuid) {
        if (uuid.size() > 36)
            return false;
        for (const char character: uuid) {
            const bool hex = (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')
                             || (character >= 'A' && character <= 'F');
            if (!hex && character != '-')
                return false;
        }
        return true;
    }
}

namespace {
    int32_t clientPort(const NetworkIdentifier &id) {
        return id.getType() == NetworkIdentifier::Type::RakNet ? id.getSystemAddress().GetPort() : 0;
    }
}

void LoginHandler::handleLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                               const LoginPacket &packet) {
    if (player.getCodec() == nullptr || packet.mProtocolVersion != player.getCodec()->getProtocolVersion()) {
        LOG_WARN(LogAreaID::Network, "%s logged in with protocol %d after announcing another one",
                 id.getAddress().c_str(), packet.mProtocolVersion);
        owner._disconnect(id, DisconnectReason::UnexpectedPacket, "disconnectionScreen.unexpectedPacket");
        owner.erasePlayer(id);
        return;
    }

    ConnectionRequest request;
    if (!request.parse(packet.mAuthJwt, packet.mClientJwt)) {
        LOG_WARN(LogAreaID::Network, "%s sent a login that could not be parsed", id.getAddress().c_str());
        owner._disconnect(id, DisconnectReason::UnexpectedPacket, "disconnectionScreen.unexpectedPacket");
        owner.erasePlayer(id);
        return;
    }

    bool requireAuthentication = owner.getProperties().getOnlineMode();
    EventSignal<PlayerLoginAttemptBeforeEvent> &loginAttempt = owner.getEventBus().before().mPlayerLoginAttempt;
    if (loginAttempt.hasSubscribers()) {
        PlayerLoginAttemptBeforeEvent event(id, request, clientPort(id), requireAuthentication);
        loginAttempt.emit(event);
        if (event.isCancelled()) {
            owner._disconnect(id, DisconnectReason::NotAllowed, event.mKickReason);
            owner.erasePlayer(id);
            return;
        }
        requireAuthentication = event.mRequireAuthentication;
    }

    LoginChainVerifier verifier;
    const bool verified = verifier.verify(packet.mAuthJwt, packet.mClientJwt);

    if (!verified) {
        LOG_WARN(LogAreaID::Network, "%s sent a login that failed verification: %s", id.getAddress().c_str(),
                 verifier.getFailureReason().c_str());
        owner._disconnect(id, DisconnectReason::NotAuthenticated, "disconnectionScreen.notAuthenticated");
        owner.erasePlayer(id);
        return;
    }

    ProxyLogin proxied;
    const PropertiesSettings &properties = owner.getProperties();
    if (properties.getProxyMode()) {
        const bool trusted = ProxyLogin::isTrusted(properties.getTrustedProxies(), id);
        // a proxy signs the login itself: one Xbox signed comes from a client beside it
        if (verifier.isSigned() || !trusted) {
            const char *reason = "trusted-proxies does not list it";
            if (trusted)
                reason = "Xbox signed this login, a proxy has to sign its own";
            else if (id.getObservedAddress().empty())
                reason = "the address it connects from is unknown";
            LOG_WARN(LogAreaID::Network, "Refused a login from %s: proxy-mode is on, %s", id.getAddress().c_str(),
                     reason);
            owner._disconnect(id, DisconnectReason::NotAllowed, ServerNetworkHandler::NOT_ALLOW_LISTED_MESSAGE);
            owner.erasePlayer(id);
            return;
        }

        proxied = ProxyLogin::read(request.getClientData(), request.getXuid(), owner.getPluginManager().getServices());
        if (proxied.mAddress.empty()) {
            const bool readable = owner.getPluginManager().getServices().hasService(ProxyLogin::READER_SERVICE);
            LOG_WARN(LogAreaID::Network, "Refused a login from the proxy at %s: %s", id.getAddress().c_str(),
                     readable ? "the plugin that reads its logins found no player address in this one"
                              : "proxy-mode needs a plugin that reads its logins, and none does");
            owner._disconnect(id, DisconnectReason::NotAuthenticated, "disconnectionScreen.notAuthenticated");
            owner.erasePlayer(id);
            return;
        }
        player.setForwardedAddress(proxied.mAddress);
    }

    if (requireAuthentication && !verifier.isSigned() && proxied.mXuid.empty()) {
        LOG_WARN(LogAreaID::Network, "%s failed Xbox Live authentication", id.getAddress().c_str());
        owner._disconnect(id, DisconnectReason::NotAuthenticated, "disconnectionScreen.notAuthenticated");
        owner.erasePlayer(id);
        return;
    }

    if (!owner.getProperties().getAllowUnofficialClients())
        ClientAttestation::getInstance().inspectLogin(id, packet.mAuthJwt, packet.mClientJwt);

    auto pending = std::make_shared<PendingPlayerLogin>();
    pending->mSigned = verifier.isSigned();
    pending->mName = verifier.getDisplayName();
    pending->mUuid = verifier.getIdentity();
    if (verifier.isSigned()) {
        pending->mXuid = verifier.getXuid();
    } else {
        if (pending->mName.empty())
            pending->mName = request.getDisplayName();
        if (pending->mUuid.empty())
            pending->mUuid = request.getIdentity();
    }
    if (!proxied.mXuid.empty()) {
        pending->mVouched = true;
        pending->mXuid = proxied.mXuid;
        // the one this account gets without the proxy
        pending->mUuid = ConnectionRequest::identityFromXuid(proxied.mXuid);
    }

    if (!PlayerDataProvider::isSafeName(pending->mName)) {
        owner._disconnect(id, DisconnectReason::NotAllowed, "disconnectionScreen.invalidName");
        owner.erasePlayer(id);
        return;
    }
    if (!isUuidShaped(pending->mUuid)) {
        owner._disconnect(id, DisconnectReason::NotAllowed, "disconnectionScreen.notAuthenticated");
        owner.erasePlayer(id);
        return;
    }

    SerializedSkin skin = request.getSkin();
    ServerNetworkHandler::boundSkin(skin);
    player.setSkin(skin);
    player.setLocale(request.getLanguageCode());
    player.setBuildPlatform(request.getBuildPlatform());

    // the game reads the flag as a JSON bool that defaults to true when the client leaves it out.
    player.setClientSideGenerationCompatible(
            ConnectionRequest::findJsonBool(request.getClientData(), "CompatibleWithClientSideChunkGen", true));
    ServerPlayer::ClientDevice &device = player.getClientDevice();
    const std::string &clientData = request.getClientData();
    device.mMemoryTier = std::max(0, std::min(4, ConnectionRequest::findJsonInt(clientData, "MemoryTier", 0)));
    device.mMaxViewDistance = ConnectionRequest::findJsonInt(clientData, "MaxViewDistance", 0);
    device.mGraphicsMode = ConnectionRequest::findJsonInt(clientData, "GraphicsMode", 1);
    device.mPlatformType = ConnectionRequest::findJsonInt(clientData, "PlatformType", 0);
    player.readSyncedClientOptions(request.getClientData());
    player.getJoinTraits().mSkinHasEmotes =
            request.getClientData().find("\"PieceType\":\"persona_emote\"") != std::string::npos;

    player.setPlayFabId(request.getPlayFabId());
    if (owner.getEventBus().before().mPlayerPreLogin.hasSubscribers())
        pending->mClientData = request.getClientData();
    player.mPendingLogin = std::move(pending);
    if (requiresEncryption(owner.getProperties().getNetworkEncryption(), verifier.isSigned())) {
        startEncryption(owner, id, player, verifier.getIdentityPublicKey());
        return;
    }
    admitLogin(owner, id, player, false);
}

void LoginHandler::admitLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                             bool accountKeyProven) {
    auto pending = std::move(player.mPendingLogin);
    if (!pending)
        return;

    if (pending->mSigned && !accountKeyProven) {
        LOG_WARN(LogAreaID::Network, "Rejected a signed login without proof of the account key");
        owner._disconnect(id, DisconnectReason::NotAuthenticated, "disconnectionScreen.notAuthenticated");
        owner.erasePlayer(id);
        return;
    }

    player.setName(pending->mName);
    player.setUuid(pending->mUuid);
    player.setXuid(pending->mXuid);

    owner.getMuteList().bindAccount(player);
    owner.getBanList().bindXuid(player.getName(), player.getXuid());
    const BanEntry *ban = owner.getBanList().find(player.getName(), player.getXuid());
    if (ban == nullptr)
        ban = owner.getIpBanList().find(player.getAddress());
    if (ban != nullptr) {
        LOG_INFO(LogAreaID::Server, "Player %s is banned", player.getName().c_str());
        owner._disconnect(id, DisconnectReason::NotAllowed,
                          ban->mReason.empty() ? ServerNetworkHandler::BANNED_MESSAGE
                                               : player.localize("falcon.disconnect.bannedReason", {ban->mReason}));
        owner.erasePlayer(id);
        return;
    }

    if (!owner.isAllowListed(player)) {
        LOG_INFO(LogAreaID::Server, "Player %s is not in the allow list", player.getName().c_str());
        owner._disconnect(id, DisconnectReason::NotAllowed, ServerNetworkHandler::NOT_ALLOW_LISTED_MESSAGE);
        owner.erasePlayer(id);
        return;
    }

    if (owner.isServerFull(id) && !owner.getAllowList().ignoresPlayerLimit(player.getName(), player.getXuid())) {
        LOG_INFO(LogAreaID::Server, "Player %s was refused because the server is full", player.getName().c_str());
        owner._disconnect(id, DisconnectReason::ServerFull, "disconnectionScreen.serverFull");
        owner.erasePlayer(id);
        return;
    }

    EventSignal<PlayerPreLoginBeforeEvent> &preLogin = owner.getEventBus().before().mPlayerPreLogin;
    if (preLogin.hasSubscribers()) {
        PlayerPreLoginBeforeEvent event(player, clientPort(id), pending->mClientData);
        preLogin.emit(event);
        if (event.isCancelled()) {
            LOG_INFO(LogAreaID::Server, "Player %s was refused by a plugin", player.getName().c_str());
            owner._disconnect(id, DisconnectReason::NotAllowed, event.mKickReason);
            owner.erasePlayer(id);
            return;
        }
    }

    // Only a verified account can take over its session. Close and save it before the new session reads the save.
    bool alreadyOnline = false;
    std::vector<NetworkIdentifier> takeovers;
    EventSignal<PlayerDuplicateLoginBeforeEvent> &duplicateLogin = owner.getEventBus().before().mPlayerDuplicateLogin;
    const bool duplicates = duplicateLogin.hasSubscribers();
    std::string duplicateMessage = "disconnectionScreen.loggedinOtherLocation";
    const std::string loweredName = StringUtil::toLowerCase(player.getName());
    for (auto &entry: owner.getPlayers()) {
        const ServerPlayer &other = entry.second;
        if (&other == &player || other.isSimulated() || other.getName().empty())
            continue;

        const bool sameAccount = !player.getXuid().empty() && other.getXuid() == player.getXuid();
        if (!sameAccount && StringUtil::toLowerCase(other.getName()) != loweredName)
            continue;

        bool replaceExisting = sameAccount && (accountKeyProven || pending->mVouched);
        if (duplicates) {
            PlayerDuplicateLoginBeforeEvent event(player, entry.second, sameAccount, clientPort(id), duplicateMessage);
            duplicateLogin.emit(event);
            replaceExisting = replaceExisting && !event.isCancelled();
        }
        if (replaceExisting && duplicates) {
            takeovers.push_back(entry.first);
        } else {
            alreadyOnline = true;
            if (replaceExisting)
                owner._disconnect(entry.first, DisconnectReason::LoggedInOtherLocation, duplicateMessage);
        }
    }
    if (alreadyOnline) {
        LOG_INFO(LogAreaID::Server, "Player %s logged in from another location", player.getName().c_str());
        owner._disconnect(id, DisconnectReason::LoggedInOtherLocation, duplicateMessage);
        owner.erasePlayer(id);
        return;
    }

    for (const NetworkIdentifier &prior: takeovers) {
        owner._disconnect(prior, DisconnectReason::LoggedInOtherLocation, duplicateMessage);
        static_cast<NetworkHandler::Listener &>(owner).onConnectionClosed(
                prior, DisconnectFailReason::Disconnected, duplicateMessage);
    }

    claimSave(owner, id, player);
}

void LoginHandler::claimSave(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player) {
    player.setLoginState(ServerPlayer::LoginState::Authenticated);
    // the save of its last leave waits for the one being written: so does the login, not the tick
    if (owner.holdLogin(id, player))
        return;

    owner.flushDepartedPlayer(player);
    // a gamertag can change hands: the save under it must be this account's before it is read or written
    if (!owner.getPlayerDataProvider().claimData(player.getName(), player.getXuid())) {
        if (player.getXuid().empty())
            LOG_WARN(LogAreaID::Server, "Refused an unsigned login onto the save of the account named %s",
                     player.getName().c_str());
        else
            LOG_ERROR(LogAreaID::Server, "Could not set aside the save another account left under the name %s",
                      player.getName().c_str());
        owner._disconnect(id, DisconnectReason::NotAllowed, "disconnectionScreen.internalError.cantConnect");
        owner.erasePlayer(id);
        return;
    }

    completeLogin(owner, id, player);
}

void LoginHandler::startEncryption(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                                   const std::string &clientPublicKey) {
    const std::shared_ptr<KeyPair> serverKey = KeyPair::generate();
    ServerToClientHandshakePacket handshake;
    EncryptionKey key{};
    if (serverKey == nullptr
        || !EncryptionHandshake::createServerToken(*serverKey, clientPublicKey, handshake.mJwt, key)) {
        LOG_WARN(LogAreaID::Network, "Could not prepare the encryption handshake for %s", id.getAddress().c_str());
        owner._disconnect(id, DisconnectReason::NotAuthenticated, "disconnectionScreen.notAuthenticated");
        owner.erasePlayer(id);
        return;
    }

    owner.getNetworkHandler().send(id, handshake, owner.getCodecContext());
    owner.getNetworkHandler().flush(id);
    owner.getNetworkHandler().enableEncryption(id, key, clientPublicKey);
    player.setLoginState(ServerPlayer::LoginState::EncryptionHandshake);
}

void LoginHandler::encryptionEnabled(ServerPlayer &player, bool usesAccountKey) {
    if (player.mPendingLogin && player.getLoginState() == ServerPlayer::LoginState::EncryptionHandshake) {
        player.mPendingLogin->mHandshakeReady = true;
        player.mPendingLogin->mUsesAccountKey = usesAccountKey;
    }
}

void LoginHandler::handleClientToServerHandshake(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                                 ServerPlayer &player) {
    if (player.getLoginState() != ServerPlayer::LoginState::EncryptionHandshake || !player.mPendingLogin
        || !player.mPendingLogin->mHandshakeReady) {
        owner._disconnect(id, DisconnectReason::UnexpectedPacket, "disconnectionScreen.unexpectedPacket");
        owner.erasePlayer(id);
        return;
    }

    admitLogin(owner, id, player, player.mPendingLogin->mUsesAccountKey);
}

void LoginHandler::completeLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player) {
    holdAtStep(owner, PacketMiddlewares::Step::Login, id, player, &LoginHandler::holdForScripts);
}

void LoginHandler::holdForScripts(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player) {
    ScriptEngine &scripts = owner.getScriptEngine();
    if (scripts.isHoldingJoin(id))
        return;
    // asyncPlayerJoin: the login goes on once every subscriber's promise settled
    const bool held = scripts.holdPlayerJoin(player, [&owner, id, session = &player]() {
        // the same session, still waiting for this join: not a reconnect from the same address and port
        const auto it = owner.getPlayers().find(id);
        if (it != owner.getPlayers().end() && &it->second == session
            && it->second.getLoginState() < ServerPlayer::LoginState::LoggedIn)
            _finishLogin(owner, id, it->second);
    });
    if (!held)
        _finishLogin(owner, id, player);
}

void LoginHandler::_finishLogin(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player) {
    player.setLoginState(ServerPlayer::LoginState::LoggedIn);
    player.setLoggedInTick(owner.getCurrentTick());
    owner._noteLoginProgress(id);
    owner._queueJoinWarmup(player);

    LOG_INFO(LogAreaID::Server, "Player %s logged in, uuid %s, xuid %s", player.getName().c_str(),
             player.getUuid().c_str(), player.getXuid().c_str());

    PlayStatusPacket status;
    status.mStatus = PlayStatusPacket::Status::LoginSuccess;
    owner.getNetworkHandler().send(id, status, owner.getCodecContext());

    auto proposedOffer = owner.getResourcePacks().getOffer(owner.getProperties().getTexturePackRequired());
    EventSignal<PlayerResourcePackOfferBeforeEvent> &packOffer = owner.getEventBus().before().mPlayerResourcePackOffer;
    if (packOffer.hasSubscribers()) {
        PlayerResourcePackOfferBeforeEvent event(player, proposedOffer);
        packOffer.emit(event);
    }
    player.setResourcePackOffer(std::move(proposedOffer));
    const auto &offer = *player.getResourcePackOffer();
    ResourcePacksInfoPacket packs;
    packs.mForcedToAccept = offer.mRequired;
    packs.mWorldTemplateVersion = "";
    packs.mHasAddonPacks = false;
    packs.mScriptingEnabled = false;
    packs.mVibrantVisualsForceDisabled = owner.getProperties().getDisableClientVibrantVisuals();

    for (const ResourcePack &pack: offer.mPacks) {
        ResourcePacksInfoPacket::Entry entry;
        entry.mPackId = pack.mUuid;
        entry.mPackVersion = pack.mVersion;
        entry.mPackSize = pack.mSize;
        entry.mContentKey = pack.mContentKey;
        entry.mContentId = pack.mUuidString;
        entry.mCdnUrl = pack.mCdnUrl;
        packs.mResourcePackInfos.push_back(entry);
    }

    owner.getNetworkHandler().send(id, packs, owner.getCodecContext());

    player.setLoginState(ServerPlayer::LoginState::ResourcePacksSent);
}

void LoginHandler::handleResourcePackClientResponse(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                                    ServerPlayer &player,
                                                    const ResourcePackClientResponsePacket &packet) {
    const auto *offer = player.getResourcePackOffer();
    if (offer == nullptr)
        return;
    switch (packet.mStatus) {
        case ResourcePackClientResponsePacket::Status::SendPacks: {
            // a pack named twice is announced once
            std::unordered_set<const ResourcePack *> announced;
            const bool allHosted = std::none_of(offer->mPacks.begin(), offer->mPacks.end(),
                                                [](const ResourcePack &pack) { return pack.mCdnUrl.empty(); });
            for (const std::string &requested: packet.mPackIds) {
                const std::string uuid = requested.substr(0, requested.find('_'));
                const ResourcePack *pack = offer->findById(uuid);
                if (pack == nullptr || !announced.insert(pack).second)
                    continue;
                // the client turns to the server when the CDN fails it: left without an answer, it would wait there
                if (allHosted) {
                    LOG_WARN(LogAreaID::Network,
                             "%s takes resource pack %s from the server, its CDN download may have failed: %s",
                             player.getName().c_str(), pack->mName.c_str(), pack->mCdnUrl.c_str());
                }

                ResourcePackDataInfoPacket info;
                info.mPackId = pack->mUuid;
                info.mPackVersion = pack->mVersion;
                info.mMaxChunkSize = RESOURCE_PACK_CHUNK_SIZE;
                info.mChunkCount = (int64_t) ((pack->mSize + RESOURCE_PACK_CHUNK_SIZE - 1) / RESOURCE_PACK_CHUNK_SIZE);
                info.mCompressedPackSize = (int64_t) pack->mSize;
                info.mHash = pack->mSha256;
                info.mType = ResourcePackType::Resources;
                owner.getNetworkHandler().send(id, info, owner.getCodecContext());
            }
            break;
        }

        case ResourcePackClientResponsePacket::Status::HaveAllPacks: {
            ResourcePackStackPacket stack;
            stack.mForcedToAccept = offer->mRequired;
            stack.mGameVersion = owner.getAnnouncement().mGameVersion;
            stack.mExperiments = enabledExperiments(owner);
            stack.mExperimentsPreviouslyToggled = true;

            for (const ResourcePack &pack: offer->mPacks) {
                ResourcePackStackPacket::Entry entry;
                entry.mPackId = pack.mUuidString;
                entry.mPackVersion = pack.mVersion;
                stack.mResourcePacks.push_back(entry);
            }

            owner.getNetworkHandler().send(id, stack, owner.getCodecContext());
            break;
        }

        case ResourcePackClientResponsePacket::Status::Completed:
            sendStartGame(owner, player);
            player.setResourcePackOffer(nullptr);
            owner._noteLoginProgress(id);
            break;

        case ResourcePackClientResponsePacket::Status::Refused:
            owner._disconnect(id, DisconnectReason::ResourcePackProblem, "disconnectionScreen.resourcePack");
            break;

        default:
            break;
    }
}

void LoginHandler::handleResourcePackChunkRequest(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                                  const ResourcePackChunkRequestPacket &packet) {
    const auto requester = owner.getPlayers().find(id);
    if (requester == owner.getPlayers().end() || requester->second.getResourcePackOffer() == nullptr)
        return;
    const ResourcePack *pack = requester->second.getResourcePackOffer()->findById(packet.mPackId.toString());
    if (pack == nullptr) {
        LOG_WARN(LogAreaID::Network, "Client requested unknown resource pack %s", packet.mPackId.toString().c_str());
        return;
    }

    const uint64_t offset = (uint64_t) packet.mChunkIndex * (uint64_t) RESOURCE_PACK_CHUNK_SIZE;
    if (packet.mChunkIndex < 0 || offset >= pack->mSize)
        return;

    // each answer is large: a chunk goes out a few times per login at most
    if (!requester->second.countPackChunkRequest(pack->mUuidString, packet.mChunkIndex))
        return;
    owner._noteLoginProgress(id);

    const uint64_t remaining = pack->mSize - offset;
    const uint64_t length = remaining < (uint64_t) RESOURCE_PACK_CHUNK_SIZE ? remaining
                                                                            : (uint64_t) RESOURCE_PACK_CHUNK_SIZE;

    ResourcePackChunkDataPacket chunk;
    chunk.mPackId = pack->mUuid;
    chunk.mPackVersion = pack->mVersion;
    chunk.mChunkIndex = packet.mChunkIndex;
    chunk.mProgress = (int64_t) offset;
    chunk.mData = pack->mData.substr(offset, length);
    // packs are zips: deflate saves ~0.3% for ~30 ms per MiB on the main thread; the client asks for
    // 100 chunks at once
    chunk.mCompressible = Packet::Compressibility::Incompressible;
    owner.getNetworkHandler().send(id, chunk, owner.getCodecContext());
    // one batch per chunk: a batch fills up to 1 MiB, its chunks would all land together
    owner.getNetworkHandler().flush(id);
}

void LoginHandler::sendStartGame(ServerNetworkHandler &owner, ServerPlayer &player) {
    const NetworkIdentifier &id = player.getNetworkIdentifier();

    player.getFlags().applyPlayerDefaults();
    player.initializeAttributes();
    player.setGameType((int32_t) owner.getProperties().getGameType());
    const auto overflow = owner._loadPlayerData(player);
    if (owner.getProperties().getForceGameType())
        player.setGameType((int32_t) owner.getProperties().getGameType());
    player.setHungerEnabled(player.isSurvival()
                            || player.isAdventure());

    EventSignal<PlayerCreationAfterEvent> &creation = owner.getEventBus().after().mPlayerCreation;
    if (creation.hasSubscribers()) {
        PlayerCreationAfterEvent event(player, clientPort(id));
        creation.emit(event);
    }

    Level &world = owner.getWorldFor(player).getOverworld();
    StartGamePacket startGame;
    startGame.mUniqueActorId = player.getUniqueId();
    startGame.mRuntimeActorId = player.getRuntimeId();
    startGame.mPlayerGameType = (GameType) player.getGameType();
    startGame.mPlayerPosition = Vector3f(player.getPosition().x, player.getPosition().y + PLAYER_BASE_OFFSET,
                                         player.getPosition().z);
    startGame.mRotation = Vector2f(player.getRotation().x, player.getRotation().y);

    startGame.mSeed = world.getSeed();
    player.getChunkStreamState().mTerrainOriginWorld = world.getWorldId();
    startGame.mDimensionId = Dimension::toId(player.getDimension());
    startGame.mGeneratorId = 1;
    startGame.mLevelGameType = owner.getProperties().getGameType();
    startGame.mDifficulty = (int32_t) owner.getProperties().getDifficulty();
    startGame.mDefaultSpawn = world.getSpawnPosition();
    startGame.mCommandsEnabled = owner.getProperties().getAllowCheats();
    // a world without commands keeps its achievements: the client then reports them to Xbox Live itself;
    // a world opened in creative hides them too
    startGame.mAchievementsDisabled = PlayerAchievements::areDisabled(owner, player);
    const auto *offer = player.getResourcePackOffer();
    startGame.mTexturePacksRequired = offer != nullptr ? offer->mRequired : owner.getProperties().getTexturePackRequired();
    startGame.mDefaultPlayerPermission = owner.getProperties().getDefaultPlayerPermissionLevel();
    startGame.mChatRestrictionLevel = owner.getProperties().getChatRestrictionLevel();
    startGame.mDisablingPlayerInteractions = owner.getProperties().getDisablePlayerInteraction();
    // only a client able to generate chunks is told the server leaves some to it.
    startGame.mClientSideGenerationEnabled = owner.getProperties().getClientSideChunkGenerationEnabled()
                                             && player.isClientSideGenerationCompatible()
                                             && world.getGeneratorName().empty();
    startGame.mDisablingCustomSkins = owner.getProperties().getDisableCustomSkins();
    startGame.mServerAuthoritativeBlockBreaking = owner.getProperties().getServerAuthoritativeBlockBreaking();
    startGame.mServerChunkTickRange = owner.getProperties().getTickDistance();
    startGame.mVanillaVersion = owner.getAnnouncement().mGameVersion;
    startGame.mLevelId = "RmFsY29u";
    startGame.mLevelName = world.getName();
    startGame.mMultiplayerCorrelationId = "";
    startGame.mServerEngine = "Falcon";
    startGame.mCurrentTick = 0;
    startGame.mEnchantmentSeed = 0;
    startGame.mBlockNetworkIdsHashed = owner.getProperties().getBlockNetworkIdsAreHashes();
    startGame.mInventoriesServerAuthoritative = true;
    startGame.mExperiments = enabledExperiments(owner);
    startGame.mEduFeaturesEnabled = owner.getLevel().isEducationFeaturesEnabled();
    startGame.mEduEditionOffers = (uint32_t) owner.getLevel().getEducationOffer();
    startGame.mExperimentsPreviouslyToggled = true;
    startGame.mRewindHistorySize = 40;

    startGame.mBlockProperties = DataDrivenBlockDefinitions::getAll();
    const std::vector<BlockPropertyData> &customBlocks = CustomContentRegistry::getInstance().getBlockProperties();
    startGame.mBlockProperties.insert(startGame.mBlockProperties.end(), customBlocks.begin(), customBlocks.end());

    startGame.mGamerules = world.getGameRules().toNetwork();
    // the game lists the player's property schema here too, besides its SyncActorProperty
    const std::vector<ActorPropertyDescription> *playerProperties = ServerPlayer::getPropertySchema();
    if (playerProperties != nullptr && !playerProperties->empty())
        startGame.mPlayerPropertyData = propertySchemaTag(player.getIdentifier(), *playerProperties);

    sendSharedLoginPacket(
            owner, player, ServerNetworkHandler::SharedLoginPacket::JigsawStructures,
            [](const PacketCodecContext &context) {
                JigsawStructureDataPacket jigsawStructureData;
                jigsawStructureData.mJigsawStructureData.put("processors", Tag::ofList(Tag::Type::Compound));
                jigsawStructureData.mJigsawStructureData.put("template_pools", Tag::ofList(Tag::Type::Compound));
                jigsawStructureData.mJigsawStructureData.put("jigsaws", Tag::ofList(Tag::Type::Compound));
                jigsawStructureData.mJigsawStructureData.put("structure_sets", Tag::ofList(Tag::Type::Compound));
                return encodePacket(jigsawStructureData, context);
            });

    sendSharedLoginPacket(
            owner, player, ServerNetworkHandler::SharedLoginPacket::VoxelShapes,
            [](const PacketCodecContext &context) { return encodePacket(VoxelShapeRegistry::getPacket(), context); });

    owner.getNetworkHandler().send(id, startGame, owner.getCodecContext());

    // right after StartGame, only when there are definitions to send
    if (!Dimension::customDimensions().empty()) {
        DimensionDataPacket dimensions;
        for (const auto &entry: Dimension::customDimensions()) {
            const DimensionType custom = (DimensionType) entry.first;
            DimensionDefinition definition;
            definition.mId = entry.second;
            definition.mMinimumHeight = Dimension::getMinY(custom);
            // the second field is the height range, not the top
            definition.mMaximumHeight = Dimension::getMaxY(custom) + 1 - Dimension::getMinY(custom);
            definition.mGeneratorType = CUSTOM_DIMENSION_GENERATOR;
            definition.mDimensionType = Dimension::toId(custom);
            definition.mDefaultBiome = CUSTOM_DIMENSION_BIOME;
            definition.mCloudHeight = CUSTOM_DIMENSION_CLOUD_HEIGHT;
            dimensions.mDefinitions.push_back(definition);
        }
        owner.getNetworkHandler().send(id, dimensions, owner.getCodecContext());
    }

    SetTimePacket time;
    time.mTime = (int32_t) world.getDayTime();
    owner.getNetworkHandler().send(id, time, owner.getCodecContext());

    player.setLoginState(ServerPlayer::LoginState::StartGameSent);
    player.getInventoryManager().attach(&player, &owner);
    // only once the player can be saved alongside the dropped stacks
    for (const auto &item: overflow)
        owner._throwItem(player, item);

    sendItemComponents(owner, player);
    // the clock registry follows the item registry
    owner.getScriptEngine().sendWorldClocks(player);
    owner.sendScoreboard(player);
    sendActorIdentifiers(owner, player);
    sendCameraPresets(owner, player);
    // the whole aim assist registry
    owner.getScriptEngine().sendAimAssist(player);
    sendSharedLoginPacket(
            owner, player, ServerNetworkHandler::SharedLoginPacket::ArmorTrims,
            [](const PacketCodecContext &context) { return encodePacket(ArmorTrims::getPacket(), context); });
    sendBiomeDefinitions(owner, player);
    sendAttributes(owner, player);
    sendAbilities(owner, player);
    owner._sendEntityData(player);

    player.getInventoryManager().syncAll();
    player.getInventoryManager().syncSelectedHotbarSlot();

    sendCreativeContent(owner, player);
    owner._sendCraftingData(player);

    addToPlayerList(owner, player);
}

PlayerAbilityData LoginHandler::buildAbilities(ServerNetworkHandler &owner, const ServerPlayer &player) {
    const int32_t gameType = player.getGameType();
    const bool isCreative = gameType == (int32_t) GameType::Creative;
    const bool isSpectator = gameType == (int32_t) GameType::Spectator;

    const uint32_t abilitiesSet = (1u << ((int) PlayerAbility::VerticalFlySpeed + 1)) - 1u;

    uint32_t abilityValues = 1u << (int) PlayerAbility::WalkSpeed;
    abilityValues |= 1u << (int) PlayerAbility::FlySpeed;
    abilityValues |= 1u << (int) PlayerAbility::VerticalFlySpeed;
    const bool isVisitor = PlayerAccess::isVisitor(owner, player);
    if (!isVisitor)
        abilityValues |= 1u << (int) PlayerAbility::WorldBuilder;

    if (isSpectator) {
        abilityValues |= 1u << (int) PlayerAbility::Invulnerable;
        abilityValues |= 1u << (int) PlayerAbility::NoClip;
    } else {
        if (!isVisitor) {
            abilityValues |= 1u << (int) PlayerAbility::Build;
            abilityValues |= 1u << (int) PlayerAbility::Mine;
            abilityValues |= 1u << (int) PlayerAbility::DoorsAndSwitches;
            abilityValues |= 1u << (int) PlayerAbility::OpenContainers;
            abilityValues |= 1u << (int) PlayerAbility::AttackMobs;
            abilityValues |= 1u << (int) PlayerAbility::AttackPlayers;
        }

        if (isCreative) {
            abilityValues |= 1u << (int) PlayerAbility::Instabuild;
            abilityValues |= 1u << (int) PlayerAbility::Invulnerable;
        }
    }

    if (player.isOp()) {
        abilityValues |= 1u << (int) PlayerAbility::OperatorCommands;
        abilityValues |= 1u << (int) PlayerAbility::Teleport;
    }

    if (player.canToggleFlight())
        abilityValues |= 1u << (int) PlayerAbility::MayFly;
    if (player.isFlying())
        abilityValues |= 1u << (int) PlayerAbility::Flying;

    AbilityLayer layer;
    layer.mLayerType = 1;
    layer.mAbilitiesSet = abilitiesSet;
    layer.mAbilityValues = abilityValues;
    layer.mWalkSpeed = 0.1f;
    layer.mFlySpeed = player.getFlySpeed();
    layer.mVerticalFlySpeed = MovementPhysics::VERTICAL_FLY_SPEED;

    PlayerAbilityData data;
    data.mUniqueActorId = player.getUniqueId();
    data.mPlayerPermission = (uint8_t) (player.isOp() ? PlayerPermission::Operator
                                                      : owner.getProperties().getDefaultPlayerPermissionLevel());
    data.mCommandPermission = (uint8_t) player.getOpLevel();
    data.mAbilityLayers.push_back(layer);
    return data;
}

void LoginHandler::sendAbilities(ServerNetworkHandler &owner, ServerPlayer &player) {
    UpdateAbilitiesPacket abilities;
    abilities.mAbilities = buildAbilities(owner, player);

    owner.getNetworkHandler().send(player.getNetworkIdentifier(), abilities, owner.getCodecContext());
}

Uuid LoginHandler::playerListUuid(const ServerPlayer &player) {
    return listUuidFor(player);
}

void LoginHandler::sendBiomeDefinitions(ServerNetworkHandler &owner, ServerPlayer &player) {
    sendSharedLoginPacket(owner, player, ServerNetworkHandler::SharedLoginPacket::BiomeDefinitions,
                          [&owner](const PacketCodecContext &context) {
                              BiomeDefinitionListPacket biomes;
                              biomes.mBiomes = owner.getBiomes().getBiomes();
                              biomes.mStrings = owner.getBiomes().getStrings();
                              return encodePacket(biomes, context);
                          });
}

void LoginHandler::sendCameraPresets(ServerNetworkHandler &owner, ServerPlayer &player) {
    sendSharedLoginPacket(owner, player, ServerNetworkHandler::SharedLoginPacket::CameraPresets,
                          [](const PacketCodecContext &context) {
                              CameraPresetsPacket presets;
                              presets.mPresets = CameraPresetRegistry::getPresets();
                              return encodePacket(presets, context);
                          });
}

void LoginHandler::sendItemComponents(ServerNetworkHandler &owner, ServerPlayer &player) {
    sendSharedLoginPacket(
            owner, player, ServerNetworkHandler::SharedLoginPacket::ItemRegistry,
            [&owner](const PacketCodecContext &context) {
                ItemRegistryPacket components;
                const int protocol = context.getCodec().getProtocolVersion();
                const bool translated = ItemNetworkIdTable::getNetworkIds(protocol) != nullptr;

                if (translated) {
                    for (const ItemNetworkIdEntry &source: ItemNetworkIdTable::getPalette(protocol)) {
                        ItemComponentEntry entry;
                        entry.mIdentifier = source.mIdentifier;
                        entry.mRuntimeId = (int16_t) source.mNetworkId;
                        entry.mComponentBased = source.mComponentBased;
                        entry.mItemVersion = source.mVersion;
                        entry.mComponentData = source.mComponents;
                        components.mEntries.push_back(entry);
                    }
                }

                for (const std::shared_ptr<ItemDefinition> &definition: owner.getItemDefinitions().getAll()) {
                    if (translated && ItemNetworkIdTable::find(definition->getIdentifier()) != nullptr)
                        continue;

                    ItemComponentEntry entry;
                    entry.mIdentifier = definition->getIdentifier();
                    entry.mRuntimeId = (int16_t) context.toNetworkItemId(definition->getRuntimeId());
                    entry.mComponentBased = definition->isComponentBased();

                    const ItemNetworkIdEntry *source = ItemNetworkIdTable::find(definition->getIdentifier());
                    // 0 for an item of the game's code, 1 for one made of components, 2 for the item of a block
                    if (source != nullptr)
                        entry.mItemVersion = source->mVersion;
                    else if (definition->isComponentBased())
                        entry.mItemVersion = 1;
                    else
                        entry.mItemVersion =
                                CustomContentRegistry::getInstance().findBlock(entry.mIdentifier) != nullptr
                                                || CustomContentRegistry::getInstance().isSpawnEgg(entry.mIdentifier)
                                        ? 2
                                        : 0;

                    entry.mComponentData = definition->getComponentData();
                    components.mEntries.push_back(entry);
                }

                BinaryStream stream;
                components.writeWithHeader(stream, context);
                return stream.getBuffer();
            });
}

void LoginHandler::sendActorIdentifiers(ServerNetworkHandler &owner, ServerPlayer &player) {
    sendSharedLoginPacket(owner, player, ServerNetworkHandler::SharedLoginPacket::ActorIdentifiers,
                          [](const PacketCodecContext &context) {
                              AvailableActorIdentifiersPacket identifiers;
                              identifiers.mIdentifiers = Tag::ofCompound();

                              Tag idlist = Tag::ofList(Tag::Type::Compound);
                              int32_t rid = 1;

                              // the client completes type= in a selector from this list: nobody summons a player
                              Tag playerEntry = Tag::ofCompound();
                              playerEntry.putString("bid", "minecraft:");
                              playerEntry.putByte("hasspawnegg", 0);
                              playerEntry.putString("id", "minecraft:player");
                              playerEntry.putInt("rid", PLAYER_LIST_ID);
                              playerEntry.putByte("summonable", 0);
                              playerEntry.putByte("experimental", 0);
                              idlist.addToList(playerEntry);

                              const CustomContentRegistry &custom = CustomContentRegistry::getInstance();
                              std::unordered_set<std::string> listed;
                              const char *const *vanillaIds = VanillaActorTable::getIdentifiers();
                              for (size_t index = 0; index < VanillaActorTable::getCount(); ++index) {
                                  // a pack that changes a vanilla actor does not add another one
                                  const auto *changed = custom.getActorDefinition(vanillaIds[index]);
                                  listed.insert(vanillaIds[index]);
                                  Tag entry = Tag::ofCompound();
                                  entry.putString("bid", "");
                                  entry.putByte("hasspawnegg", 0);
                                  entry.putString("id", vanillaIds[index]);
                                  entry.putInt("rid", rid++);
                                  entry.putByte("summonable", changed == nullptr || changed->mIsSummonable ? 1 : 0);
                                  entry.putByte("experimental", 0);
                                  idlist.addToList(entry);
                              }

                              for (const CustomActorDefinition &actor: custom.getActors()) {
                                  if (listed.contains(actor.mIdentifier))
                                      continue;
                                  Tag entry = Tag::ofCompound();
                                  entry.putString("bid", "");
                                  entry.putByte("hasspawnegg", actor.mIsSpawnable ? 1 : 0);
                                  entry.putString("id", actor.mIdentifier);
                                  entry.putInt("rid", rid++);
                                  entry.putByte("summonable", actor.mIsSummonable ? 1 : 0);
                                  entry.putByte("experimental", actor.mIsExperimental ? 1 : 0);
                                  idlist.addToList(entry);
                              }
                              identifiers.mIdentifiers.put("idlist", idlist);
                              return encodePacket(identifiers, context);
                          });

    const CustomContentRegistry &custom = CustomContentRegistry::getInstance();
    for (const auto &entry: EntityDefinitions::getAllProperties()) {
        if (custom.getActorDefinition(entry.first) == nullptr)
            sendPropertySchema(owner, player, entry.first, entry.second);
    }

    for (const CustomActorDefinition &actor: custom.getActors())
        sendPropertySchema(owner, player, actor.mIdentifier, actor.mProperties);
}

void LoginHandler::buildCraftingData(ServerNetworkHandler &owner) {
    if (owner.getCachedCraftingData().mCleanRecipes)
        return;

    const CraftingIngredientData *ingredients = CraftingRecipeTable::getIngredients();
    const CraftingOutputData *outputs = CraftingRecipeTable::getOutputs();
    const CraftingRecipeData *recipes = CraftingRecipeTable::getRecipes();

    CraftingDataPacket &cached = owner.getCachedCraftingData();
    std::vector<ItemStack> &recipeOutputs = owner.getRecipeOutputsMutable();
    std::vector<uint32_t> &recipeSourceIndices = owner.getRecipeSourceIndicesMutable();

    const std::unordered_set<std::string> &disabled = CustomContentRegistry::getInstance().getDisabledRecipes();
    // the game registers the chemistry recipes only in a world with Education Edition features
    const bool chemistry = owner.getLevel().isEducationFeaturesEnabled();
    for (size_t index = 0; index < CraftingRecipeTable::getRecipeCount(); ++index) {
        const CraftingRecipeData &source = recipes[index];
        if (!disabled.empty() && disabled.count(source.mRecipeId) != 0)
            continue;
        if (source.mChemistry && !chemistry)
            continue;

        CraftingRecipeEntry entry;
        entry.mWidth = source.mWidth;
        entry.mHeight = source.mHeight;
        entry.mUuid = Uuid();
        entry.mBlockName = "crafting_table";
        entry.mPriority = 50;
        entry.mSymmetric = source.mWidth > 0;
        entry.mRecipeNetId = (int32_t) recipeOutputs.size() + 1;
        entry.mRecipeId = packRecipeId((uint32_t) entry.mRecipeNetId);

        for (uint32_t i = 0; i < source.mIngredientCount; ++i) {
            const CraftingIngredientData &ingredient = ingredients[source.mIngredientOffset + i];

            RecipeIngredientEntry parsed;
            if (ingredient.mItemId != nullptr) {
                parsed.mHasItem = true;
                parsed.mItemId = ingredient.mItemId;
                parsed.mAuxValue = ingredient.mAuxValue < 0 ? 0x7fff : ingredient.mAuxValue;
                parsed.mCount = ingredient.mCount;
            } else {
                parsed.mCount = 0;
            }

            entry.mInputs.push_back(parsed);
        }

        ItemStack resolvedOutput;

        for (uint32_t i = 0; i < source.mOutputCount; ++i) {
            const CraftingOutputData &output = outputs[source.mOutputOffset + i];
            const ItemNetworkIdEntry *networkEntry = ItemNetworkIdTable::find(output.mItemId);

            if (networkEntry == nullptr)
                continue;

            RecipeOutputEntry parsedOutput;
            parsedOutput.mRuntimeId = networkEntry->mNetworkId;
            parsedOutput.mCount = output.mCount;
            parsedOutput.mMeta = output.mDamage;
            parsedOutput.mTag = output.mTag;
            parsedOutput.mIsShield = std::string(output.mItemId) == "minecraft:shield";
            const auto blockDefinition = owner.getBlockDefinitions().getDefinition(output.mItemId);
            parsedOutput.mBlockRuntimeId = blockDefinition == nullptr ? 0 : blockDefinition->getRuntimeId();
            entry.mOutputs.push_back(parsedOutput);

            if (resolvedOutput.isAir()) {
                resolvedOutput.mDefinition = owner.getItemDefinitions().getDefinition(output.mItemId);
                resolvedOutput.mBlockDefinition = owner.getBlockDefinitions().getDefinition(output.mItemId);
                resolvedOutput.mCount = output.mCount;
                resolvedOutput.mDamage = output.mDamage;
                resolvedOutput.mTag = output.mTag;
            }
        }

        if (entry.mOutputs.empty())
            continue;

        addUnlocking(owner, entry, CraftingRecipeTable::baseRecipeId(source.mRecipeId),
                     CraftingRecipeTable::getUnlockRequirement(source.mRecipeId));
        if (source.mChemistry)
            (source.mWidth > 0 ? cached.mShapedChemistryRecipes : cached.mShapelessChemistryRecipes).push_back(entry);
        else if (source.mWidth > 0)
            cached.mShapedRecipes.push_back(entry);
        else
            cached.mShapelessRecipes.push_back(entry);

        recipeOutputs.push_back(resolvedOutput);
        recipeSourceIndices.push_back((uint32_t) index);
        owner.getVanillaRecipeIdsMutable()[entry.mRecipeNetId] = source.mRecipeId;
    }

    const std::vector<CustomRecipe> &customRecipes = CustomContentRegistry::getInstance().getRecipes();
    for (size_t customIndex = 0; customIndex < customRecipes.size(); ++customIndex) {
        const CustomRecipe &recipe = customRecipes[customIndex];

        std::shared_ptr<ItemDefinition> outputDefinition = owner.getItemDefinitions().getDefinition(recipe.mResultItem);
        if (outputDefinition == nullptr)
            continue;

        CraftingRecipeEntry entry;
        entry.mWidth = recipe.mShaped ? recipe.mWidth : 0;
        entry.mHeight = recipe.mShaped ? recipe.mHeight : 0;
        entry.mUuid = Uuid();
        entry.mBlockName = "crafting_table";
        entry.mPriority = 50;
        entry.mSymmetric = false;
        entry.mRecipeNetId = (int32_t) recipeOutputs.size() + 1;
        entry.mRecipeId = packRecipeId((uint32_t) entry.mRecipeNetId);

        for (const CustomRecipeIngredient &ingredient: recipe.mInputs) {
            RecipeIngredientEntry parsed;
            if (ingredient.mEmpty || ingredient.mItemId.empty()) {
                parsed.mCount = 0;
            } else {
                parsed.mHasItem = true;
                parsed.mItemId = ingredient.mItemId;
                parsed.mAuxValue = 0x7fff;
                parsed.mCount = ingredient.mCount;
            }
            entry.mInputs.push_back(parsed);
        }

        RecipeOutputEntry parsedOutput;
        parsedOutput.mRuntimeId = outputDefinition->getRuntimeId();
        parsedOutput.mCount = recipe.mResultCount;
        parsedOutput.mMeta = 0;
        parsedOutput.mIsShield = false;
        const auto outputBlock = owner.getBlockDefinitions().getDefinition(recipe.mResultItem);
        parsedOutput.mBlockRuntimeId = outputBlock == nullptr ? 0 : outputBlock->getRuntimeId();
        entry.mOutputs.push_back(parsedOutput);

        static const RecipeUnlockRequirement ALWAYS{RecipeUnlockRequirement::Context::AlwaysUnlocked, {}};
        addUnlocking(owner, entry, recipe.mIdentifier, &ALWAYS);
        if (recipe.mShaped)
            cached.mShapedRecipes.push_back(entry);
        else
            cached.mShapelessRecipes.push_back(entry);

        ItemStack resolvedOutput;
        resolvedOutput.mDefinition = outputDefinition;
        resolvedOutput.mBlockDefinition = owner.getBlockDefinitions().getDefinition(recipe.mResultItem);
        resolvedOutput.mCount = recipe.mResultCount;

        recipeOutputs.push_back(resolvedOutput);
        recipeSourceIndices.push_back((uint32_t) (CraftingRecipeTable::getRecipeCount() + customIndex));
    }

    const FurnaceRecipeData *furnaceRecipes = CraftingRecipeTable::getFurnaceRecipes();
    int32_t furnaceRecipeNetId = (int32_t) recipeOutputs.size() + 1;
    static const char *const furnaceBlocks[] = {"furnace", "blast_furnace", "smoker"};
    for (const char *blockName: furnaceBlocks) {
        for (size_t index = 0; index < CraftingRecipeTable::getFurnaceRecipeCount(); ++index) {
            const FurnaceRecipeData &source = furnaceRecipes[index];
            if (std::string(source.mBlockName) != blockName)
                continue;
            const ItemNetworkIdEntry *inputNetwork = ItemNetworkIdTable::find(source.mInputItemId);
            const ItemNetworkIdEntry *outputNetwork = ItemNetworkIdTable::find(source.mOutputItemId);
            if (inputNetwork == nullptr || outputNetwork == nullptr) {
                continue;
            }

            CraftingRecipeEntry entry;
            entry.mRecipeId = packRecipeId((uint32_t) furnaceRecipeNetId);
            entry.mWidth = 1;
            entry.mHeight = 1;
            entry.mBlockName = blockName;
            entry.mPriority = 50;
            entry.mSymmetric = false;
            entry.mRecipeNetId = furnaceRecipeNetId++;

            RecipeIngredientEntry input;
            input.mHasItem = true;
            input.mItemId = source.mInputItemId;
            input.mAuxValue = source.mInputAuxValue < 0 ? 0x7fff : source.mInputAuxValue;
            input.mCount = source.mInputCount;
            entry.mInputs.push_back(std::move(input));

            RecipeOutputEntry output;
            output.mRuntimeId = outputNetwork->mNetworkId;
            output.mCount = source.mOutputCount;
            output.mMeta = 0;
            const auto blockDefinition = owner.getBlockDefinitions().getDefinition(source.mOutputItemId);
            output.mBlockRuntimeId = blockDefinition == nullptr ? 0 : blockDefinition->getRuntimeId();
            output.mIsShield = std::string(source.mOutputItemId) == "minecraft:shield";
            entry.mOutputs.push_back(output);
            owner.getVanillaRecipeIdsMutable()[entry.mRecipeNetId] = source.mRecipeId;
            addUnlocking(owner, entry, CraftingRecipeTable::baseRecipeId(source.mRecipeId),
                         CraftingRecipeTable::getUnlockRequirement(source.mRecipeId));
            cached.mShapelessRecipes.push_back(std::move(entry));
        }
    }

    // the cartography table crafts through the game's multi recipes, which the client finds by uuid
    const char *const cartographyRecipes[] = {CartographyRecipes::CLONING_UUID, CartographyRecipes::EXTENDING_UUID,
                                              CartographyRecipes::LOCKING_UUID, CartographyRecipes::UPGRADING_UUID};
    for (const char *uuid: cartographyRecipes) {
        MultiRecipeEntry multi;
        multi.mUuid = Uuid::fromString(uuid);
        multi.mRecipeNetId = furnaceRecipeNetId++;
        cached.mMultiRecipes.push_back(multi);
    }

    // the grid's banner copy and shield decoration, also multi recipes the client finds by uuid
    int32_t bannerRecipeIds[2] = {0, 0};
    const char *const bannerRecipes[] = {BannerRecipes::DUPLICATE_UUID, BannerRecipes::SHIELD_UUID};
    for (size_t index = 0; index < 2; ++index) {
        MultiRecipeEntry multi;
        multi.mUuid = Uuid::fromString(bannerRecipes[index]);
        multi.mRecipeNetId = furnaceRecipeNetId++;
        bannerRecipeIds[index] = (int32_t) multi.mRecipeNetId;
        cached.mMultiRecipes.push_back(multi);
    }
    BannerRecipes::setNetworkIds(bannerRecipeIds[0], bannerRecipeIds[1]);

    // the grid's fireworks, book and map copies, repairs and decorated pots, the same way
    for (const auto &recipe: GridRecipes::uuids()) {
        MultiRecipeEntry multi;
        multi.mUuid = Uuid::fromString(recipe.second);
        multi.mRecipeNetId = furnaceRecipeNetId++;
        GridRecipes::setNetworkId(recipe.first, (int32_t) multi.mRecipeNetId);
        cached.mMultiRecipes.push_back(multi);
    }

    // after every other recipe: their network ids stay put
    const StonecutterRecipeData *stonecutterRecipes = CraftingRecipeTable::getStonecutterRecipes();
    std::unordered_map<int32_t, uint32_t> &stonecutterIndices = owner.getStonecutterRecipeIndicesMutable();
    for (size_t index = 0; index < CraftingRecipeTable::getStonecutterRecipeCount(); ++index) {
        const StonecutterRecipeData &source = stonecutterRecipes[index];
        const ItemNetworkIdEntry *outputNetwork = ItemNetworkIdTable::find(source.mOutputItemId);
        if (outputNetwork == nullptr)
            continue;

        CraftingRecipeEntry entry;
        entry.mRecipeNetId = furnaceRecipeNetId++;
        entry.mRecipeId = packRecipeId((uint32_t) entry.mRecipeNetId);
        entry.mUuid = Uuid::fromString(source.mUuid);
        entry.mBlockName = "stonecutter";
        entry.mPriority = source.mPriority;

        RecipeIngredientEntry input;
        input.mHasItem = true;
        input.mItemId = source.mInputItemId;
        input.mAuxValue = source.mInputAuxValue < 0 ? 0x7fff : source.mInputAuxValue;
        input.mCount = 1;
        entry.mInputs.push_back(std::move(input));

        RecipeOutputEntry output;
        output.mRuntimeId = outputNetwork->mNetworkId;
        output.mCount = source.mOutputCount;
        const auto blockDefinition = owner.getBlockDefinitions().getDefinition(source.mOutputItemId);
        output.mBlockRuntimeId = blockDefinition == nullptr ? 0 : blockDefinition->getRuntimeId();
        entry.mOutputs.push_back(output);

        owner.getVanillaRecipeIdsMutable()[entry.mRecipeNetId] = source.mRecipeId;
        addUnlocking(owner, entry, CraftingRecipeTable::baseRecipeId(source.mRecipeId),
                     CraftingRecipeTable::getUnlockRequirement(source.mRecipeId));
        stonecutterIndices[entry.mRecipeNetId] = (uint32_t) index;
        cached.mShapelessRecipes.push_back(std::move(entry));
    }

    for (const bool trim: {false, true}) {
        auto &target = trim ? cached.mSmithingTrimRecipes : cached.mSmithingTransformRecipes;
        for (SmithingRecipeEntry entry: CraftingRecipeTable::getSmithingRecipes(trim)) {
            if (disabled.contains(entry.mRecipeId))
                continue;
            entry.mRecipeNetId = furnaceRecipeNetId++;
            owner.getVanillaRecipeIdsMutable()[entry.mRecipeNetId] = entry.mRecipeId;
            target.push_back(std::move(entry));
        }
    }

    // with the chemistry recipes: the client's material reducer shows what each input breaks into
    for (const MaterialReductionData &reduction: CraftingRecipeTable::getMaterialReductions()) {
        const ItemNetworkIdEntry *input = chemistry ? ItemNetworkIdTable::find(reduction.mInputId) : nullptr;
        if (input == nullptr)
            continue;
        MaterialReducerEntry entry;
        entry.mInputId = input->mNetworkId;
        entry.mInputMeta = reduction.mInputMeta;
        for (const MaterialReductionData::Output &output: reduction.mOutputs) {
            const ItemNetworkIdEntry *item = ItemNetworkIdTable::find(output.mItemId);
            if (item != nullptr)
                entry.mOutputs.push_back({item->mNetworkId, output.mCount});
        }
        cached.mMaterialReducers.push_back(std::move(entry));
    }

    cached.mCleanRecipes = true;
}

void LoginHandler::sendCraftingData(ServerNetworkHandler &owner, ServerPlayer &player) {
    sendSharedLoginPacket(
            owner, player, ServerNetworkHandler::SharedLoginPacket::CraftingData,
            [&owner](const PacketCodecContext &context) {
                buildCraftingData(owner);

                const int protocol = context.getCodec().getProtocolVersion();
                const std::unordered_map<int32_t, std::string> &vanillaIds = owner.getVanillaRecipeIdsMutable();
                auto unknown = [&](const CraftingRecipeEntry &recipe) {
                    const auto it = vanillaIds.find(recipe.mRecipeNetId);
                    return it != vanillaIds.end() && !CraftingRecipeTable::isKnownBy(it->second, protocol);
                };

                CraftingDataPacket crafting = owner.getCachedCraftingData();
                crafting.mShapedRecipes.erase(
                        std::remove_if(crafting.mShapedRecipes.begin(), crafting.mShapedRecipes.end(), unknown),
                        crafting.mShapedRecipes.end());
                crafting.mShapelessRecipes.erase(
                        std::remove_if(crafting.mShapelessRecipes.begin(), crafting.mShapelessRecipes.end(), unknown),
                        crafting.mShapelessRecipes.end());

                const auto unknownSmithing = [&](const SmithingRecipeEntry &recipe) {
                    return !CraftingRecipeTable::isKnownBy(recipe.mRecipeId, protocol);
                };
                std::erase_if(crafting.mSmithingTransformRecipes, unknownSmithing);
                std::erase_if(crafting.mSmithingTrimRecipes, unknownSmithing);

                BinaryStream stream;
                crafting.writeWithHeader(stream, context);
                return stream.getBuffer();
            });
}

namespace {
    bool isEducationGroup(const char *name) {
        if (name == nullptr)
            return false;

        static const char *const EDUCATION_GROUPS[] = {
                "itemGroup.name.element",
                "itemGroup.name.chemistrytable",
                "itemGroup.name.compounds",
                "itemGroup.name.products",
        };

        for (const char *group: EDUCATION_GROUPS) {
            if (std::strcmp(name, group) == 0)
                return true;
        }

        return false;
    }
}

namespace {
    struct CatalogItem {
        std::string mIdentifier;
        std::string mCategory;
        std::string mGroup;
        std::string mIcon;
    };

    std::vector<CatalogItem> loadCreativeCatalog(const std::vector<BehaviorPack> &packs) {
        std::vector<CatalogItem> items;
        std::unordered_set<std::string> seen;
        for (const BehaviorPack &pack: packs) {
            const auto path = std::filesystem::path(pack.mPath) / "item_catalog" / "crafting_item_catalog.json";
            std::ifstream file(path, std::ios::binary);
            if (!file)
                continue;
            const std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            const auto document = json::parsePackFile(contents);
            const json::Value *catalog = document != nullptr ? document->get("minecraft:crafting_items_catalog") : nullptr;
            const json::Value *categories = catalog != nullptr ? catalog->get("categories") : nullptr;
            if (categories == nullptr || !categories->isArray()) {
                LOG_WARN(LogAreaID::Server, "Invalid item catalog in %s", path.string().c_str());
                continue;
            }
            for (const auto &category: categories->mArray) {
                const json::Value *name = category->get("category_name");
                const json::Value *groups = category->get("groups");
                if (name == nullptr || !name->isString() || groups == nullptr || !groups->isArray())
                    continue;
                const std::string &categoryName = name->mString;
                if (categoryName != "construction" && categoryName != "nature" && categoryName != "equipment"
                    && categoryName != "items")
                    continue;
                for (const auto &group: groups->mArray) {
                    const json::Value *groupId = group->get("group_identifier");
                    const json::Value *groupName = groupId != nullptr ? groupId->get("name") : nullptr;
                    const json::Value *icon = groupId != nullptr ? groupId->get("icon") : nullptr;
                    const json::Value *entries = group->get("items");
                    if (entries == nullptr || !entries->isArray())
                        continue;
                    for (const auto &item: entries->mArray) {
                        if (!item->isString() || item->mString.empty() || !seen.insert(item->mString).second)
                            continue;
                        items.push_back({item->mString, categoryName, groupName != nullptr ? groupName->string() : "",
                                         icon != nullptr ? icon->string() : ""});
                    }
                }
            }
        }
        return items;
    }

    std::string creativeGroupKey(uint8_t category, const std::string &group) {
        const std::string name = group.starts_with("minecraft:itemGroup.") ? group.substr(10) : group;
        return std::to_string(category) + "\x1f" + name;
    }
}

void LoginHandler::buildCreativeContent(ServerNetworkHandler &owner) {
    if (!owner.getCreativeItemsMutable().empty())
        return;

    std::vector<int32_t> groupRemap(CreativeContentTable::getGroupCount(), -1);

    for (size_t index = 0; index < CreativeContentTable::getGroupCount(); ++index) {
        const CreativeGroupEntry &source = CreativeContentTable::getGroups()[index];

        if (isEducationGroup(source.mName))
            continue;

        groupRemap[index] = (int32_t) owner.getCreativeGroups().size();

        CreativeItemGroup group;
        group.mCategory = source.mCategory;
        group.mName = source.mName;
        group.mIcon = ItemStack::air();

        std::shared_ptr<ItemDefinition> icon = owner.getItemDefinitions().getDefinition(source.mIconIdentifier);
        if (icon != nullptr) {
            group.mIcon.mDefinition = icon;
            group.mIcon.mBlockDefinition = owner.getBlockDefinitions().getDefinition(source.mIconIdentifier);
            group.mIcon.mCount = 1;
        }

        owner.getCreativeGroups().push_back(group);
    }

    int32_t netId = 1;

    for (size_t index = 0; index < CreativeContentTable::getEntryCount(); ++index) {
        const CreativeEntry &source = CreativeContentTable::getEntries()[index];

        std::shared_ptr<ItemDefinition> definition = owner.getItemDefinitions().getDefinition(source.mIdentifier);
        if (definition == nullptr)
            continue;

        int32_t groupIndex = source.mGroupIndex;
        if (groupIndex >= 0) {
            if (groupIndex >= (int32_t) groupRemap.size() || groupRemap[groupIndex] < 0)
                continue;

            groupIndex = groupRemap[groupIndex];
        }

        CreativeItemData entry;
        entry.mNetId = netId++;
        entry.mGroupIndex = groupIndex;
        entry.mItem.mDefinition = definition;
        entry.mItem.mCount = 1;
        entry.mItem.mDamage = source.mDamage;

        if (source.mNbt != nullptr) {
            ReadOnlyBinaryStream stream(std::string((const char *) source.mNbt, source.mNbtSize));
            entry.mItem.mTag = NbtIo::readTag(stream, NbtVariant::LittleEndian);
        }

        entry.mItem.mBlockDefinition = owner.getBlockDefinitions().getDefinition(source.mIdentifier);

        owner.getCreativeItemsMutable().push_back(entry);
        owner.getCreativeSourceIndicesMutable().push_back((int32_t) index);
    }

    CustomContentRegistry &content = CustomContentRegistry::getInstance();
    std::unordered_map<std::string, int32_t> customGroupIndices;

    auto categoryId = [](const std::string &category) -> uint8_t {
        if (category == "construction")
            return 1;
        if (category == "nature")
            return 2;
        if (category == "equipment")
            return 3;
        return 4;
    };

    const std::vector<CatalogItem> catalog = loadCreativeCatalog(owner.getBehaviorPacks());
    std::unordered_set<std::string> catalogItems;
    for (const CatalogItem &item: catalog)
        catalogItems.insert(item.mIdentifier);

    auto resolveGroupIndex = [&](const std::string &category, const std::string &group,
                                 const std::shared_ptr<ItemDefinition> &icon,
                                 const std::shared_ptr<BlockDefinition> &iconBlock) -> int32_t {
        const std::string key = creativeGroupKey(categoryId(category), group);
        auto it = customGroupIndices.find(key);
        if (it != customGroupIndices.end())
            return it->second;

        CreativeItemGroup created;
        created.mCategory = categoryId(category);
        created.mName = group;
        created.mIcon = ItemStack::air();
        if (!group.empty() && icon != nullptr) {
            created.mIcon.mDefinition = icon;
            created.mIcon.mBlockDefinition = iconBlock;
            created.mIcon.mCount = 1;
        }

        const int32_t index = (int32_t) owner.getCreativeGroups().size();
        owner.getCreativeGroups().push_back(created);
        customGroupIndices[key] = index;
        return index;
    };

    for (const CustomItemDefinition &item: content.getItems()) {
        if (catalogItems.contains(item.mIdentifier))
            continue;
        std::shared_ptr<ItemDefinition> definition = owner.getItemDefinitions().getDefinition(item.mIdentifier);
        if (definition == nullptr)
            continue;

        CreativeItemData entry;
        entry.mNetId = netId++;
        entry.mGroupIndex = resolveGroupIndex(item.mCreativeCategory, item.mCreativeGroup, definition, nullptr);
        entry.mItem.mDefinition = definition;
        entry.mItem.mCount = 1;
        owner.getCreativeItemsMutable().push_back(entry);
        owner.getCreativeSourceIndicesMutable().push_back(-1);
    }

    for (const std::string &egg: content.getSpawnEggs()) {
        if (catalogItems.contains(egg))
            continue;
        std::shared_ptr<ItemDefinition> definition = owner.getItemDefinitions().getDefinition(egg);
        if (definition == nullptr)
            continue;

        CreativeItemData entry;
        entry.mNetId = netId++;
        entry.mGroupIndex = resolveGroupIndex("nature", "", definition, nullptr);
        entry.mItem.mDefinition = definition;
        entry.mItem.mCount = 1;
        owner.getCreativeItemsMutable().push_back(entry);
        owner.getCreativeSourceIndicesMutable().push_back(-1);
    }

    for (const CustomBlockDefinition &block: content.getBlocks()) {
        if (catalogItems.contains(block.mIdentifier))
            continue;
        std::shared_ptr<ItemDefinition> definition = owner.getItemDefinitions().getDefinition(block.mIdentifier);
        if (definition == nullptr)
            continue;

        std::shared_ptr<BlockDefinition> blockDefinition = owner.getBlockDefinitions().getDefinition(block.mIdentifier);

        CreativeItemData entry;
        entry.mNetId = netId++;
        entry.mGroupIndex = resolveGroupIndex(block.mMenuCategory, block.mCreativeGroup, definition, blockDefinition);
        entry.mItem.mDefinition = definition;
        entry.mItem.mBlockDefinition = blockDefinition;
        entry.mItem.mCount = 1;
        owner.getCreativeItemsMutable().push_back(entry);
        owner.getCreativeSourceIndicesMutable().push_back(-1);
    }

    if (!catalog.empty()) {
        customGroupIndices.clear();
        for (size_t index = 0; index < owner.getCreativeGroups().size(); ++index) {
            const CreativeItemGroup &group = owner.getCreativeGroups()[index];
            customGroupIndices.try_emplace(creativeGroupKey(group.mCategory, group.mName), (int32_t) index);
        }
    }

    for (const CatalogItem &item: catalog) {
        if (content.findItem(item.mIdentifier) == nullptr && content.findBlock(item.mIdentifier) == nullptr
            && !content.isSpawnEgg(item.mIdentifier))
            continue;
        const auto definition = owner.getItemDefinitions().getDefinition(item.mIdentifier);
        if (definition == nullptr)
            continue;

        const std::string &iconName = item.mIcon.empty() ? item.mIdentifier : item.mIcon;
        CreativeItemData entry;
        entry.mNetId = netId++;
        entry.mGroupIndex = resolveGroupIndex(item.mCategory, item.mGroup,
                                             owner.getItemDefinitions().getDefinition(iconName),
                                             owner.getBlockDefinitions().getDefinition(iconName));
        entry.mItem.mDefinition = definition;
        entry.mItem.mBlockDefinition = owner.getBlockDefinitions().getDefinition(item.mIdentifier);
        entry.mItem.mCount = 1;
        owner.getCreativeItemsMutable().push_back(std::move(entry));
        owner.getCreativeSourceIndicesMutable().push_back(-1);
    }
}

void LoginHandler::sendCreativeContent(ServerNetworkHandler &owner, ServerPlayer &player) {
    sendSharedLoginPacket(owner, player, ServerNetworkHandler::SharedLoginPacket::CreativeContent,
                          [&owner](const PacketCodecContext &context) {
                              buildCreativeContent(owner);

                              const int protocol = context.getCodec().getProtocolVersion();
                              const std::vector<CreativeItemData> &items = owner.getCreativeItemsMutable();
                              const std::vector<int32_t> &sources = owner.getCreativeSourceIndicesMutable();
                              const std::vector<CreativeItemGroup> &groups = owner.getCreativeGroups();

                              CreativeContentPacket creative;
                              std::vector<bool> groupUsed(groups.size(), false);
                              for (size_t index = 0; index < items.size(); ++index) {
                                  if (sources[index] >= 0
                                      && !CreativeContentTable::isKnownBy((size_t) sources[index], protocol))
                                      continue;

                                  creative.mItems.push_back(items[index]);
                                  if (items[index].mGroupIndex >= 0)
                                      groupUsed[items[index].mGroupIndex] = true;
                              }

                              std::vector<int32_t> groupRemap(groups.size(), -1);
                              for (size_t index = 0; index < groups.size(); ++index) {
                                  if (!groupUsed[index])
                                      continue;

                                  groupRemap[index] = (int32_t) creative.mGroups.size();
                                  creative.mGroups.push_back(groups[index]);
                              }

                              for (CreativeItemData &item: creative.mItems) {
                                  if (item.mGroupIndex >= 0)
                                      item.mGroupIndex = groupRemap[item.mGroupIndex];
                              }

                              BinaryStream stream;
                              creative.writeWithHeader(stream, context);
                              return stream.getBuffer();
                          });
}

void LoginHandler::sendAvailableCommands(ServerNetworkHandler &owner, ServerPlayer &player) {
    AvailableCommandsPacket availableCommands;
    const PluginPermissions &permissions = owner.getPluginManager().getPermissions();
    const Localization &localization = Localization::getInstance();
    const Localization::LocaleId locale = localization.resolveLocale(player.getLocale());

    for (Command *command: owner.getCommands().getCommands()) {
        if (!owner.getCommandLists().shows(player, *command))
            continue;

        CommandData data;
        data.mName = command->getName();
        data.mDescription = localization.translateAdded(locale, command->getDescription());
        data.mPermission = permissions.commandPermission(player, *command) == true ? CommandPermission::Any
                                                                                   : command->getRequiredPermission();
        // <name>CommandAliases, the name then its aliases
        if (!command->getAliases().empty()) {
            data.mHasAliases = true;
            data.mAliases.mName = command->getName() + "CommandAliases";
            data.mAliases.mValues.push_back(command->getName());
            for (const std::string &alias: command->getAliases())
                data.mAliases.mValues.push_back(alias);
        }

        data.mOverloads = command->getVisibleOverloads(
                [&](const std::string &node) { return permissions.hasPermission(player, node); });

        availableCommands.mCommands.push_back(data);
    }

    owner.getNetworkHandler().send(player.getNetworkIdentifier(), availableCommands, owner.getCodecContext());
    owner.getCommandLists().sent(player);
}

void LoginHandler::sendAttributes(ServerNetworkHandler &owner, ServerPlayer &player, bool movementChange) {
    UpdateAttributesPacket attributes;
    attributes.mRuntimeActorId = (int64_t) player.getRuntimeId();
    attributes.mTick = std::max<int64_t>(0, player.getMovementInputs().lastProcessedTick());
    attributes.mAttributes = player.getAttributes().getPlayerUpdate(player.getFlags().get(ActorFlag::Sprinting));

    owner.getNetworkHandler().send(player.getNetworkIdentifier(), attributes, owner.getCodecContext());
    if (movementChange)
        player.awaitMovementChange();
}

void LoginHandler::addToPlayerList(ServerNetworkHandler &owner, ServerPlayer &player) {
    // an entry carries a skin: encoded once a player, not once a pair of players
    const auto entryOf = [&owner](ServerPlayer &listed, const NetworkIdentifier &recipient) {
        const PacketCodecContext &context = owner.getCodecContext(recipient);
        std::shared_ptr<const SharedPacket> &cached =
                listed.getListEntryPacket(context.getCodec().getProtocolVersion());
        if (cached == nullptr) {
            PlayerListPacket::Entry entry(listUuidFor(listed));
            entry.mActorId = listed.getUniqueId();
            entry.mName = listed.getName();
            entry.mXuid = listed.getXuid();
            entry.mPlayFabId = listed.getPlayFabId();
            entry.mSkin = listed.getSkin();
            entry.mBuildPlatform = listed.getBuildPlatform();

            PlayerListPacket packet;
            packet.mEntries.push_back(std::move(entry));
            cached = std::make_shared<const SharedPacket>(encodePacket(packet, context));
        }
        return cached;
    };

    // name, platform and identifiers are final by now: what an earlier login of this session cached is stale
    player.clearListEntryPackets();
    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &other = entry.second;
        if (!other.isSpawned() && &other != &player)
            continue;

        owner.getNetworkHandler().sendShared(other.getNetworkIdentifier(), entryOf(player, other.getNetworkIdentifier()));
        if (&other != &player)
            owner.getNetworkHandler().sendShared(player.getNetworkIdentifier(), entryOf(other, player.getNetworkIdentifier()));
    }
}

void LoginHandler::removeFromPlayerList(ServerNetworkHandler &owner, ServerPlayer &player) {
    PlayerListPacket::Entry removalEntry(listUuidFor(player));
    removalEntry.mAction = PlayerListPacket::Action::Remove;

    PlayerListPacket removal;
    removal.mEntries.push_back(removalEntry);

    for (auto &entry: owner.getPlayers()) {
        if (entry.second.isSpawned() && &entry.second != &player)
            owner.getNetworkHandler().send(entry.second.getNetworkIdentifier(), removal, owner.getCodecContext());
    }
}

void LoginHandler::handleSetLocalPlayerAsInitialized(ServerNetworkHandler &owner, ServerPlayer &player) {
    player.setLoginState(ServerPlayer::LoginState::Spawned);
    owner.getScriptEngine().trackPlayerItems(&player);
    owner.getChannels().refresh();
    player.markActive(owner.getCurrentTick());
    player.grantSpawnInvulnerability();
    player.waitForRide();
    BonusChest::placeIfPending(owner, owner.getWorldFor(player).getOverworld());
    LOG_INFO(LogAreaID::Server, "Player %s spawned", player.getName().c_str());

    sendAvailableCommands(owner, player);

    player.setEffectsNetworkReady(true);
    player.syncEffects();

    owner._sendInventory(player);
    player.syncItemCooldowns(owner.getCurrentTick());
    owner._sendAttributes(player);
    ItemActorHandler::sendItemActorsTo(owner, player);
    owner.sendActorsTo(player);
    owner.sendWeatherTo(player);
    owner.getScriptEngine().sendGraphicsOverrides(player);
    owner._updateSleepingPlayerList(owner.getWorldFor(player));
    // the fog the player kept from /fog before it left
    if (!player.getFogStack().empty())
        FogStack::send(owner, player);

    PlayerJoinMessageBeforeEvent message(player, "§e" + player.getName() + " joined the game");
    owner.getEventBus().before().mPlayerJoinMessage.emit(message);
    if (message.mDefault)
        owner.broadcastTranslation("multiplayer.player.joined", {player.getName()});
    else if (!message.mMessage.empty())
        owner.broadcastSystemMessage(message.mMessage);
}

void LoginHandler::checkTerrainReady(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (player.hasSpawnChunksReady())
        return;

    if (player.getSentChunkCount() < ChunkStreamHandler::SPAWN_CHUNK_COUNT)
        return;

    player.setSpawnChunksReady(true);

    // before the spawn status: the client starts at full health, and a lower value once it plays reads as a hit
    owner._sendHealth(player);

    // a change of dimension comes here too: only the join waits
    if (player.mayEnterWorld())
        sendPlayerSpawn(owner, player.getNetworkIdentifier(), player);
    else
        holdAtStep(owner, PacketMiddlewares::Step::Spawn, player.getNetworkIdentifier(), player,
                   &LoginHandler::sendPlayerSpawn);
}

void LoginHandler::sendPlayerSpawn(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player) {
    player.allowEntry();
    PlayStatusPacket spawn;
    spawn.mStatus = PlayStatusPacket::Status::PlayerSpawn;
    owner.getNetworkHandler().send(id, spawn, owner.getCodecContext());
}
