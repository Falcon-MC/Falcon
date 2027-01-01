#include "Core/Json/Json.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/InventoryContentPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/VirtualContainerClosePacket.h"
#include "Protocol/Packets/VirtualContainerOpenPacket.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void writeFile(const std::filesystem::path &path, const std::string &contents) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << contents;
    }

    void writePack(const std::filesystem::path &root, const std::string &script) {
        writeFile(root / "virtual" / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"virtual\","
                  " \"uuid\": \"00000000-0000-4000-8000-900000002670\", \"version\": [1, 0, 0],"
                  " \"min_engine_version\": [1, 21, 0]},"
                  " \"modules\": [{\"type\": \"script\", \"language\": \"javascript\","
                  " \"uuid\": \"00000000-0000-4000-9000-900000002670\", \"entry\": \"scripts/main.js\","
                  " \"version\": [1, 0, 0]}],"
                  " \"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \"beta\"}]}\n");
        writeFile(root / "virtual" / "scripts" / "main.js", script);
    }

    const char *const SCRIPT = R"JS(
import { world, system, ItemStack, VirtualContainer, VirtualContainerCloseReason,
    VirtualContainerOpenErrorReason } from "@minecraft/server";

const r = {};
const save = () => world.setDynamicProperty("virtual", JSON.stringify(r));
const fail = (f) => { try { f(); return "ok"; } catch (e) { return e.name + ":" + e.reason + ":" + e.message; } };
let crate;
let other;

world.afterEvents.playerCursorItemGrab.subscribe((e) => {
    r.cursor = (r.cursor || "") + "grab:" + e.item.amount + ";";
    save();
});
world.afterEvents.playerCursorItemRelease.subscribe((e) => {
    r.cursor = (r.cursor || "") + "release:" + e.item.amount + ";";
    save();
});

world.afterEvents.virtualContainerClose.subscribe((e) => {
    r.closed = (r.closed || "") + e.reason + ":" + e.player.name + ":" + (e.container === crate) + ":"
        + e.items.length + ":" + (e.items[0] === undefined ? "none" : e.items[0].typeId + "x" + e.items[0].amount)
        + ":" + (e.items[1] === undefined) + ";";
    save();
});

system.afterEvents.scriptEventReceive.subscribe((event) => {
    const player = world.getPlayers()[0];
    if (event.id === "virtual:create") {
        const manager = world.virtualContainerManager;
        r.errors = [fail(() => manager.create({ size: 0 })), fail(() => manager.create({ size: 55 })),
            fail(() => manager.create({ size: 9, title: "x".repeat(257) })), fail(() => manager.create({}))]
            .join("|");
        crate = manager.create({ size: 27.9, title: "Crate" });
        other = manager.create({ size: 1 });
        r.crate = [crate instanceof VirtualContainer, crate.size, crate.title, JSON.stringify(other.title),
            crate.getViewers().length, VirtualContainerCloseReason.UserBusy,
            VirtualContainerOpenErrorReason.PlayerDead].join("|");
        crate.setItem(0, new ItemStack("diamond", 3));
        world.afterEvents.virtualContainerItemChange.subscribe((e) => {
            r.changed = (r.changed || "") + e.slot + ":"
                + (e.beforeItemStack === undefined ? "none" : e.beforeItemStack.typeId) + ">"
                + (e.itemStack === undefined ? "none" : e.itemStack.typeId + "x" + e.itemStack.amount) + ":"
                + (e.container === crate) + ":" + e.player.name + ";";
            save();
        }, { containers: [crate] });
        world.afterEvents.virtualContainerItemChange.subscribe(() => {
            r.otherChanged = true;
            save();
        }, { containers: [other] });
        crate.open(player);
        r.open = [crate.getViewers().map((p) => p.name).join(","), fail(() => other.open(player))].join("|");
        save();
    } else if (event.id === "virtual:edit") {
        // a script's own change shows on the open screen, no event
        crate.setItem(1, new ItemStack("apple", 2));
        crate.setItem(1, undefined);
    } else if (event.id === "virtual:close") {
        r.close = [crate.close(), crate.close(player), crate.getViewers().length, fail(() => other.open(player))]
            .join("|");
        save();
    } else if (event.id === "virtual:open") {
        r.reopen = (r.reopen || "") + fail(() => crate.open(player)) + ";";
        save();
    }
});
)JS";

    std::unique_ptr<json::Value> result(ServerNetworkHandler &owner) {
        const auto it = owner.getWorldDynamicProperties().find("virtual");
        require(it != owner.getWorldDynamicProperties().end(), "no result from the virtual container pack");
        std::unique_ptr<json::Value> parsed = json::parse(it->second.mString);
        require(parsed != nullptr && parsed->isObject(), "the virtual container pack wrote no JSON");
        return parsed;
    }

    void expect(const json::Value &values, const char *key, const std::string &wanted) {
        const json::Value *value = values.get(key);
        require(value != nullptr, std::string("missing result ") + key);
        const std::string actual = value->mType == json::Value::Type::Boolean ? (value->mBoolean ? "true" : "false")
                                                                              : value->string();
        require(actual == wanted, std::string(key) + ": expected \"" + wanted + "\", got \"" + actual + "\"");
    }

    template <typename PacketType>
    std::vector<PacketType> sentOf(ServerNetworkHandler &owner,
                                   const std::vector<std::pair<MinecraftPacketIds, std::string>> &sent) {
        std::vector<PacketType> packets;
        for (const auto &entry: sent) {
            if (entry.first != PacketType::ID)
                continue;
            ReadOnlyBinaryStream stream(entry.second);
            PacketType packet;
            packet.readHeader(stream);
            packet.read(stream, owner.getCodecContext());
            packets.push_back(packet);
        }
        return packets;
    }

    void clientCloses(ServerNetworkHandler &owner, const NetworkIdentifier &id, uint64_t session,
                      VirtualContainerCloseKind kind, VirtualContainerCloseCause cause) {
        VirtualContainerClosePacket close;
        close.mSessionId = session;
        close.mKind = kind;
        close.mCause = cause;
        close.handle(id, owner);
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path packs = directory / "packs";
        writePack(packs, SCRIPT);

        ServerNetworkHandler owner("Script virtual container", "", 1);
        ScriptEngine &engine = owner.getScriptEngine();
        engine.bindHost(owner);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry::getInstance().load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());
        require(engine.loadPacks(manager.getPacks()) == 1, "the virtual container pack did not start");
        engine.startup();

        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 2670).first->second;
        player.setName("Alex");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setSpawnChunksReady(true);
        player.setPosition(Vector3f(5.5f, 101.0f, 5.5f));
        InventoryManager &inventory = player.getInventoryManager();
        inventory.attach(&player, &owner);
        engine.tick(0);

        require(owner.isTransportReady(), "the test server has no network handler to observe");
        std::vector<std::pair<MinecraftPacketIds, std::string>> sent;
        owner.getNetworkHandler().setOutboundFilter([&sent](const NetworkIdentifier &, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            sent.emplace_back(Packet::peekId(header, sender, client), data);
            return false;
        });

        engine.emitScriptEvent("virtual:create", "");
        std::vector<VirtualContainerOpenPacket> opens = sentOf<VirtualContainerOpenPacket>(owner, sent);
        require(opens.size() == 1, "the screen request was not sent once");
        require(opens[0].mSessionId == 1 && opens[0].mTitle == "Crate" && opens[0].mSlots.size() == 27
                        && opens[0].mSlots[0].isAir() && opens[0].mContainerId >= 1
                        && opens[0].mContainerId < 100,
                "the open packet carries the wrong session, title, contents or window");
        // the client refuses a screen that opens with items: they follow
        const std::vector<InventoryContentPacket> shown = sentOf<InventoryContentPacket>(owner, sent);
        require(shown.size() == 1 && shown[0].mContents.size() == 27 && shown[0].mContents[0].mCount == 3,
                "the contents did not follow the screen");

        // the hooks the item stack requests feed: only the subscription naming the container hears it
        const std::shared_ptr<VirtualContainer> crate = inventory.getOpenVirtualContainer();
        require(crate != nullptr && inventory.getContainer() == crate.get(),
                "item stack requests do not reach the open virtual container");
        // two accepted requests in one packet restore the original contents
        ItemStackRequestAction take;
        take.mType = ItemStackRequestActionType::Take;
        take.mCount = 3;
        take.mSource.mContainer = take.mSource.mContainerName.mContainer = ContainerSlotType::VirtualContainer;
        take.mDestination.mContainer = take.mDestination.mContainerName.mContainer = ContainerSlotType::Cursor;
        ItemStackRequestAction place = take;
        place.mType = ItemStackRequestActionType::Place;
        std::swap(place.mSource, place.mDestination);
        ItemStackRequestPacket requests;
        requests.mRequests.resize(3);
        requests.mRequests[0].mRequestId = -1;
        requests.mRequests[0].mActions.push_back(take);
        requests.mRequests[1].mRequestId = -3;
        requests.mRequests[1].mActions.push_back(place);
        requests.mRequests[2].mRequestId = -5;
        requests.mRequests[2].mActions.push_back(take);
        place.mCount = 4;
        requests.mRequests[2].mActions.push_back(place);
        InventoryHandler::handleItemStackRequest(owner, id, player, requests);
        require(crate->getContainerItem(0).mCount == 3 && player.getInventory().getCursor().isAir(),
                "the requests did not restore the contents of the virtual container");
        engine.tick(1);

        sent.clear();
        engine.emitScriptEvent("virtual:edit", "");
        // both edits leave as one packet at the end of the tick
        player.getInventoryManager().flushOpenContainer();
        require(sentOf<InventoryContentPacket>(owner, sent).size() == 1, "a script change did not reach the screen");

        sent.clear();
        engine.emitScriptEvent("virtual:close", "");
        const std::vector<VirtualContainerClosePacket> closes = sentOf<VirtualContainerClosePacket>(owner, sent);
        require(closes.size() == 1 && closes[0].mSessionId == 1
                        && closes[0].mKind == VirtualContainerCloseKind::Request
                        && closes[0].mCause == VirtualContainerCloseCause::ServerRequested,
                "the server close request is wrong");
        require(inventory.getContainer() == nullptr, "a closing screen still takes item stack requests");
        sent.clear();
        clientCloses(owner, id, 2, VirtualContainerCloseKind::Closed, VirtualContainerCloseCause::UserClosed);
        require(sent.empty(), "an unrelated session received a close confirmation");
        require(inventory.getVirtualContainer() != nullptr, "the close of another session was taken");
        sent.clear();
        clientCloses(owner, id, 1, VirtualContainerCloseKind::Closed, VirtualContainerCloseCause::UserClosed);
        const std::vector<VirtualContainerClosePacket> confirmed = sentOf<VirtualContainerClosePacket>(owner, sent);
        require(confirmed.size() == 1 && confirmed[0].mSessionId == 1
                        && confirmed[0].mKind == VirtualContainerCloseKind::Confirmed,
                "the client was not told its close was taken: it stays busy");

        // the device declines: UserBusy, then death, then leaving
        engine.emitScriptEvent("virtual:open", "");
        clientCloses(owner, id, 2, VirtualContainerCloseKind::Closed, VirtualContainerCloseCause::UserBusy);
        engine.emitScriptEvent("virtual:open", "");
        owner.killPlayer(player, "death.attack.generic", {});
        engine.emitScriptEvent("virtual:open", "");
        clientCloses(owner, id, 3, VirtualContainerCloseKind::Confirmed, VirtualContainerCloseCause::ServerRequested);
        player.setDead(false);
        player.setHealth(20.0f);
        engine.emitScriptEvent("virtual:open", "");
        inventory.closeAllWindows();
        owner.getNetworkHandler().setOutboundFilter(nullptr);

        const std::unique_ptr<json::Value> r = result(owner);
        const std::string bounds =
                "PropertyOutOfBoundsError:undefined:Unsupported or out of bounds value set on Property: ";
        expect(*r, "errors",
               bounds + "size, Value: 0, Property bounds: [1, 54]|" + bounds
                       + "size, Value: 55, Property bounds: [1, 54]|" + bounds
                       + "title length, Value: 257, Property bounds: [0, 256]|"
                         "TypeError:undefined:Native setter cannot be assigned null or undefined.\nInterface "
                         "property ['size'] in interface 'VirtualContainerOptions' expected type: number.\nFailed "
                         "parsing interface to Function argument [0] ('options') in function "
                         "'VirtualContainerManager::create' expected type: VirtualContainerOptions.");
        expect(*r, "crate", "true|27|Crate|\"\"|0|UserBusy|PlayerDead");
        expect(*r, "open",
               "Alex|VirtualContainerOpenError:ContainerScreenOpen:Cannot open the virtual container: the player "
               "already has a container screen open.");
        expect(*r, "changed", "0:minecraft:diamond>none:true:Alex;0:none>minecraft:diamondx3:true:Alex;");
        expect(*r, "cursor", "grab:3;release:3;");
        require(r->get("otherChanged") == nullptr, "a subscription naming another container heard the change");
        expect(*r, "close",
               "1|0|1|VirtualContainerOpenError:PreviousScreenClosing:Cannot open the virtual container: the "
               "player's previous container screen is still closing.");
        expect(*r, "reopen",
               "ok;ok;VirtualContainerOpenError:PlayerDead:Cannot open the virtual container: the player is dead.;ok;");
        expect(*r, "closed",
               "ServerClosed:Alex:true:27:minecraft:diamondx3:true;UserBusy:Alex:true:27:minecraft:diamondx3:true;"
               "PlayerDied:Alex:true:27:minecraft:diamondx3:true;PlayerLeft:Alex:true:27:minecraft:diamondx3:true;");
        engine.shutdown();
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-virtual-container-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Script virtual container regression failed: " << error.what() << '\n';
        result = 1;
    }
    CustomContentRegistry::getInstance().reset();
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
