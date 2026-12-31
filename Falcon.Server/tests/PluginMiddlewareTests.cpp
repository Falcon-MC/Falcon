#include "Core/Event/EventBus.h"
#include "Core/Event/GameEvents.h"
#include "Core/Utility/BinaryStream.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/PacketMiddlewares.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/TextPacket.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <wasmtime.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
    using LoginState = ServerPlayer::LoginState;

    const uint32_t CHAT = (uint32_t) MinecraftPacketIds::Text;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ServerPlayer &connect(ServerNetworkHandler &owner, const std::string &name, uint64_t runtimeId, LoginState state) {
        const NetworkIdentifier id(name, 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, runtimeId).first->second;
        player.setName(name);
        player.setLoginState(state);
        return player;
    }

    void chat(ServerNetworkHandler &owner, const ServerPlayer &player, const std::string &message) {
        TextPacket packet;
        packet.mType = TextPacket::Type::Chat;
        packet.mSourceName = player.getName();
        packet.mMessage = message;
        BinaryStream stream;
        packet.writeWithHeader(stream, owner.getCodecContext());
        static_cast<NetworkHandler::Listener &>(owner).onDataReceived(player.getNetworkIdentifier(),
                                                                      stream.getBuffer());
    }

    struct Seen {
        std::vector<uint64_t> mTokens;
        std::string mPlayer;
        uint32_t mSize = 0;
        int mReleased = 0;
        bool mThrow = false;
    };

    void hold(const FalconMiddlewareCall *call, void *userData) {
        Seen &seen = *static_cast<Seen *>(userData);
        if (seen.mThrow)
            throw std::runtime_error("broken");
        seen.mTokens.push_back(call->token);
        seen.mPlayer = PluginServerApi::get().playerName(call->player);
        seen.mSize = call->size;
    }

    FalconMiddlewareDescriptor descriptorOf(FalconMiddlewareStep step, Seen &seen) {
        FalconMiddlewareDescriptor descriptor{};
        descriptor.name = "test";
        descriptor.step = step;
        if (step == FALCON_MIDDLEWARE_PACKET) {
            descriptor.packets = &CHAT;
            descriptor.packetCount = 1;
        }
        descriptor.priority = FALCON_PRIORITY_NORMAL;
        descriptor.handler = &hold;
        descriptor.release = [](void *userData) { static_cast<Seen *>(userData)->mReleased++; };
        descriptor.userData = &seen;
        return descriptor;
    }

    void refusedDescriptors(FalconPlugin *handle) {
        const FalconServerApi &api = PluginServerApi::get();
        Seen seen;
        const auto refused = [&](const FalconMiddlewareDescriptor &descriptor, const std::string &what) {
            require(api.registerMiddleware(handle, &descriptor) == 0, what + " was accepted");
        };
        FalconMiddlewareDescriptor descriptor = descriptorOf(FALCON_MIDDLEWARE_LOGIN, seen);
        descriptor.step = 3;
        refused(descriptor, "an unknown step");
        descriptor = descriptorOf(FALCON_MIDDLEWARE_LOGIN, seen);
        descriptor.priority = 6;
        refused(descriptor, "an unknown priority");
        descriptor = descriptorOf(FALCON_MIDDLEWARE_LOGIN, seen);
        descriptor.handler = nullptr;
        refused(descriptor, "a middleware without a handler");
        descriptor = descriptorOf(FALCON_MIDDLEWARE_PACKET, seen);
        descriptor.states = 4;
        refused(descriptor, "an unknown state");
        descriptor = descriptorOf(FALCON_MIDDLEWARE_PACKET, seen);
        descriptor.packetCount = 0;
        refused(descriptor, "a packet middleware without packets");
        const uint32_t movement = (uint32_t) MinecraftPacketIds::PlayerAuthInput;
        descriptor = descriptorOf(FALCON_MIDDLEWARE_PACKET, seen);
        descriptor.packets = &movement;
        refused(descriptor, "a middleware on the movement");
        require(seen.mReleased == 0, "a refused middleware was released");
    }

    void nativeMiddlewares(ServerNetworkHandler &owner, std::string &heard) {
        const FalconServerApi &api = PluginServerApi::get();
        LoadedPlugin plugin;
        plugin.mDescription.mName = "Native";
        plugin.mEnabled = true;
        LoadedPlugin stranger;
        FalconPlugin *handle = PluginManager::toHandle(plugin);
        FalconPlugin *other = PluginManager::toHandle(stranger);

        Seen login;
        const FalconMiddlewareDescriptor atLogin = descriptorOf(FALCON_MIDDLEWARE_LOGIN, login);
        const uint64_t loginId = api.registerMiddleware(handle, &atLogin);
        require(loginId != 0, "a login middleware was refused");
        ServerPlayer &joining = connect(owner, "joining", 8001, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, joining.getNetworkIdentifier(), joining);
        require(login.mTokens.size() == 1 && login.mPlayer == "joining" && login.mSize == 0,
                "a login middleware got the wrong call");
        require(api.middlewareSettle(other, login.mTokens[0], FALCON_MIDDLEWARE_NEXT, nullptr) == 0,
                "another plugin let the player in");
        require(api.middlewareSettle(handle, login.mTokens[0], FALCON_MIDDLEWARE_NEXT, nullptr) == 1
                        && joining.getLoginState() == LoginState::ResourcePacksSent,
                "the login did not go on");
        require(api.middlewareSettle(handle, login.mTokens[0], FALCON_MIDDLEWARE_NEXT, nullptr) == 0,
                "a token was answered twice");

        login.mThrow = true;
        ServerPlayer &unlucky = connect(owner, "unlucky", 8002, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, unlucky.getNetworkIdentifier(), unlucky);
        require(owner.isLeaving(unlucky.getNetworkIdentifier()), "an exception let the player in");
        login.mThrow = false;
        require(api.removeMiddleware(other, loginId) == 0 && login.mReleased == 0, "another plugin removed it");
        require(api.removeMiddleware(handle, loginId) == 1 && login.mReleased == 1, "a removed middleware leaks");

        ServerPlayer &talker = connect(owner, "talker", 8003, LoginState::Spawned);
        ServerPlayer &bystander = connect(owner, "bystander", 8004, LoginState::Spawned);
        Seen packets;
        const FalconMiddlewareDescriptor onChat = descriptorOf(FALCON_MIDDLEWARE_PACKET, packets);
        FalconPlayer *talkerHandle = reinterpret_cast<FalconPlayer *>(&talker);
        require(api.playerRegisterMiddleware(handle, talkerHandle, &onChat) != 0, "a player middleware was refused");
        heard.clear();
        chat(owner, bystander, "b");
        chat(owner, talker, "a");
        require(heard == "b" && packets.mPlayer == "talker" && packets.mSize > 0, "the wrong packet waits");
        api.middlewareSettle(handle, packets.mTokens.at(0), FALCON_MIDDLEWARE_NEXT, nullptr);
        require(heard == "ba", "a released packet was not handled");
        chat(owner, talker, "c");
        api.middlewareSettle(handle, packets.mTokens.at(1), 99, nullptr);
        require(heard == "ba" && !owner.isLeaving(talker.getNetworkIdentifier()), "an unknown result is a yes");
        owner.erasePlayer(talker.getNetworkIdentifier());
        require(packets.mReleased == 1, "a middleware outlived its player");
    }

    // 5 lets a chat go on, 6 refuses a login, 7 traps
    const char *const MODULE = R"((module
  (import "falcon:plugin/middlewares@1.2.0" "register-middleware"
    (func $register (param i32 i32 i32 i32 i32 i32 i32 i32 i32) (result i64)))
  (import "falcon:plugin/middlewares@1.2.0" "middleware-settle"
    (func $settle (param i64 i32 i32 i32 i32) (result i32)))
  (memory (export "memory") 1)
  (data (i32.const 16) "wasm")
  (data (i32.const 32) "closed")
  (data (i32.const 48) "\09\00\00\00")
  (func $assert (param i32)
    (if (i32.eqz (local.get 0)) (then unreachable)))
  (func (export "cabi_realloc") (param i32 i32 i32 i32) (result i32)
    (i32.const 1024))
  (func (export "falcon:plugin/plugin@1.2.0#on-enable") (result i32)
    (call $assert (i64.ne (i64.const 0) (call $register (i32.const 16) (i32.const 4) (i32.const 2) (i32.const 48)
      (i32.const 1) (i32.const 2) (i32.const 0) (i32.const 0) (i32.const 5))))
    (call $assert (i64.ne (i64.const 0) (call $register (i32.const 16) (i32.const 4) (i32.const 0) (i32.const 0)
      (i32.const 0) (i32.const 2) (i32.const 0) (i32.const 0) (i32.const 6))))
    (i64.ne (i64.const 0) (call $register (i32.const 16) (i32.const 4) (i32.const 1) (i32.const 0)
      (i32.const 0) (i32.const 2) (i32.const 0) (i32.const 0) (i32.const 7))))
  (func (export "falcon:plugin/plugin@1.2.0#on-middleware")
    (param $handler i32) (param $token i64) (param $player i64) (param $step i32) (param $packet i32)
    (param $data i32) (param $size i32)
    (if (i32.eq (local.get $handler) (i32.const 7)) (then unreachable))
    (if (i32.eq (local.get $handler) (i32.const 5))
      (then
        (call $assert (i32.eq (local.get $packet) (i32.const 9)))
        (call $assert (i32.gt_u (local.get $size) (i32.const 0)))
        (call $assert (i32.eq (local.get $data) (i32.const 1024)))
        (call $assert (call $settle (local.get $token) (i32.const 0) (i32.const 0) (i32.const 0) (i32.const 0))))
      (else
        (call $assert (i64.eq (local.get $player) (i64.const 8102)))
        (call $assert (call $settle (local.get $token) (i32.const 2) (i32.const 1) (i32.const 32) (i32.const 6))))))
))";

    void wasmMiddlewares(ServerNetworkHandler &owner, std::string &heard, const fs::path &root) {
        const fs::path plugins = root / "wasm-middlewares";
        const fs::path directory = plugins / "Wasm";
        fs::create_directories(directory);
        std::ofstream(directory / "plugin.json")
                << R"({"name": "Wasm", "version": "1.0.0", "runtime": "wasm", "main": "wasm.wasm"})";
        wasm_byte_vec_t wasm;
        require(wasmtime_wat2wasm(MODULE, std::char_traits<char>::length(MODULE), &wasm) == nullptr,
                "the test module does not assemble");
        std::ofstream(directory / "wasm.wasm", std::ios::binary).write(wasm.data, (std::streamsize) wasm.size);
        wasm_byte_vec_delete(&wasm);

        PluginManager &manager = owner.getPluginManager();
        manager.loadAll(plugins.string());
        manager.enableAll();
        PacketMiddlewares &middlewares = owner.getMiddlewares();
        require(middlewares.watches(PacketMiddlewares::Step::Login, 0), "the Wasm plugin is not enabled");

        ServerPlayer &talker = connect(owner, "wasm talker", 8101, LoginState::Spawned);
        heard.clear();
        chat(owner, talker, "w");
        require(heard == "w", "Wasm did not let the packet go on");

        ServerPlayer &joining = connect(owner, "wasm login", 8102, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, joining.getNetworkIdentifier(), joining);
        require(owner.isLeaving(joining.getNetworkIdentifier()), "Wasm did not refuse the login");

        PacketMiddlewares::Answer answer = PacketMiddlewares::Answer::Next;
        middlewares.hold(PacketMiddlewares::Step::Spawn, talker.getRuntimeId(),
                         [&answer](PacketMiddlewares::Answer given, const std::string &) { answer = given; });
        require(answer == PacketMiddlewares::Answer::Drop, "a trap let the player in");
        require(!middlewares.watches(PacketMiddlewares::Step::Login, 0), "a trapped plugin still holds the players");
        manager.disableAll();
    }

    void disabledPluginsLetNobodyIn(ServerNetworkHandler &owner) {
        PacketMiddlewares &middlewares = owner.getMiddlewares();
        LoadedPlugin plugin;
        plugin.mDescription.mName = "Gone";
        plugin.mEnabled = true;
        Seen seen;
        const FalconMiddlewareDescriptor atLogin = descriptorOf(FALCON_MIDDLEWARE_LOGIN, seen);
        require(PluginServerApi::get().registerMiddleware(PluginManager::toHandle(plugin), &atLogin) != 0,
                "the middleware was refused");
        ServerPlayer &waiting = connect(owner, "waiting", 8201, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, waiting.getNetworkIdentifier(), waiting);
        middlewares.removeOwner(&plugin);
        require(owner.isLeaving(waiting.getNetworkIdentifier()) && seen.mReleased == 1,
                "a disabled plugin let its player in");
        plugin.mStopping = true;
        require(PluginServerApi::get().registerMiddleware(PluginManager::toHandle(plugin), &atLogin) == 0,
                "a plugin being disabled registered a middleware");
    }

    void run(const fs::path &root) {
        ServerNetworkHandler owner("Plugin middlewares", "", 32);
        std::string heard;
        owner.getEventBus().before().mChatSend.subscribe([&heard](PlayerChatBeforeEvent &event) {
            heard += event.mMessage;
            event.setCancelled(true);
        });
        {
            LoadedPlugin plugin;
            plugin.mDescription.mName = "Refused";
            refusedDescriptors(PluginManager::toHandle(plugin));
        }
        nativeMiddlewares(owner, heard);
        disabledPluginsLetNobodyIn(owner);
        wasmMiddlewares(owner, heard, root);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const fs::path root = fs::temp_directory_path()
                          / ("falcon-middlewares-"
                             + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        fs::create_directories(root);
        ServerPaths::setRoot(root);
        run(root);
        std::cout << "plugin middleware checks passed\n";
    } catch (const std::exception &error) {
        std::cout << "plugin middleware regression: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    fs::remove_all(root, ignored);
    return result;
}
