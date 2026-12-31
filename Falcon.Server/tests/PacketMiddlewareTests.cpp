#include "Core/Event/EventBus.h"
#include "Core/Event/GameEvents.h"
#include "Core/Utility/BinaryStream.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/PacketMiddlewares.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/ClientToServerHandshakePacket.h"
#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/SetLocalPlayerAsInitializedPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    using Answer = PacketMiddlewares::Answer;
    using Step = PacketMiddlewares::Step;
    using LoginState = ServerPlayer::LoginState;

    constexpr MinecraftPacketIds CHAT = MinecraftPacketIds::Text;
    const int OWNER = 0;
    const int OTHER_OWNER = 0;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // answers at once, or keeps the token for the test
    struct Recorder {
        std::vector<uint64_t> mTokens;
        std::string mOrder;

        PacketMiddlewares::Middleware middleware(const std::string &name, Step step = Step::Packet) {
            PacketMiddlewares::Middleware middleware;
            middleware.mOwner = &OWNER;
            middleware.mName = name;
            middleware.mStep = step;
            if (step == Step::Packet)
                middleware.mPackets = {CHAT};
            middleware.mHandler = [this, name](const PacketMiddlewares::Call &call) {
                mOrder += name;
                mTokens.push_back(call.mToken);
            };
            return middleware;
        }
    };

    struct Outcome {
        int mCount = 0;
        Answer mAnswer = Answer::Next;
        std::string mReason;

        PacketMiddlewares::Done done() {
            return [this](Answer answer, const std::string &reason) {
                ++mCount;
                mAnswer = answer;
                mReason = reason;
            };
        }
    };

    void middlewaresRunInOrder() {
        PacketMiddlewares middlewares;
        Recorder recorder;
        const auto add = [&](const std::string &name, PacketMiddlewares::Priority priority) {
            PacketMiddlewares::Middleware middleware = recorder.middleware(name);
            middleware.mPriority = priority;
            middlewares.add(std::move(middleware));
        };
        add("d", PacketMiddlewares::Priority::Monitor);
        add("b", PacketMiddlewares::Priority::Normal);
        add("c", PacketMiddlewares::Priority::Normal);
        add("a", PacketMiddlewares::Priority::Lowest);

        Outcome outcome;
        middlewares.holdPacket(1, true, CHAT, "hello", outcome.done());
        for (size_t index = 0; index < 4; ++index) {
            require(recorder.mTokens.size() == index + 1 && outcome.mCount == 0, "two middlewares ran together");
            require(!middlewares.settle(recorder.mTokens[index], &OTHER_OWNER, Answer::Next, ""),
                    "another plugin answered");
            require(middlewares.settle(recorder.mTokens[index], &OWNER, Answer::Next, ""), "an answer was refused");
            require(!middlewares.settle(recorder.mTokens[index], &OWNER, Answer::Next, ""), "a token answered twice");
        }
        require(recorder.mOrder == "abcd", "wrong order: " + recorder.mOrder);
        require(outcome.mCount == 1 && outcome.mAnswer == Answer::Next, "the packet did not go on once");
    }

    void aRefusalStopsTheRest() {
        PacketMiddlewares middlewares;
        Recorder recorder;
        middlewares.add(recorder.middleware("a"));
        middlewares.add(recorder.middleware("b"));
        Outcome outcome;
        middlewares.holdPacket(1, true, CHAT, "", outcome.done());
        middlewares.settle(recorder.mTokens[0], &OWNER, Answer::Disconnect, "no");
        require(recorder.mOrder == "a" && outcome.mCount == 1 && outcome.mAnswer == Answer::Disconnect
                        && outcome.mReason == "no",
                "a refusal did not end the wait");
    }

    void answersAtOnce() {
        PacketMiddlewares middlewares;
        PacketMiddlewares::Middleware middleware;
        middleware.mOwner = &OWNER;
        middleware.mPackets = {CHAT};
        std::string seen;
        middleware.mHandler = [&](const PacketMiddlewares::Call &call) {
            seen += call.mData;
            middlewares.settle(call.mToken, &OWNER, Answer::Next, "");
        };
        middlewares.add(middleware);
        Outcome outcome;
        middlewares.holdPacket(1, true, CHAT, "x", outcome.done());
        middlewares.holdPacket(1, true, CHAT, "y", outcome.done());
        require(outcome.mCount == 2 && seen == "xy", "an immediate answer waited");
    }

    void onceAndSessionAndState() {
        PacketMiddlewares middlewares;
        Recorder recorder;
        PacketMiddlewares::Middleware once = recorder.middleware("o");
        once.mOnce = true;
        PacketMiddlewares::Middleware own = recorder.middleware("s");
        own.mSession = 2;
        PacketMiddlewares::Middleware loading = recorder.middleware("l");
        loading.mWhileLoading = true;
        loading.mWhileSpawned = false;
        middlewares.add(once);
        middlewares.add(own);
        middlewares.add(loading);

        const auto send = [&](uint64_t session, bool spawned) {
            recorder.mOrder.clear();
            Outcome outcome;
            size_t answered = recorder.mTokens.size();
            middlewares.holdPacket(session, spawned, CHAT, "", outcome.done());
            while (answered < recorder.mTokens.size())
                middlewares.settle(recorder.mTokens[answered++], &OWNER, Answer::Next, "");
            require(outcome.mCount == 1, "a packet did not go on");
            return recorder.mOrder;
        };
        require(send(1, false) == "l", "the state filter let another one run");
        require(send(1, true) == "o" && send(1, true).empty(), "once ran again");
        require(send(2, true) == "os" && send(2, true) == "s", "a session middleware is wrong");
        middlewares.forget(2);
        require(send(2, true) == "o", "a middleware outlived its session");
    }

    void packetsQueueInOrder() {
        PacketMiddlewares middlewares;
        Recorder recorder;
        middlewares.add(recorder.middleware("a"));
        std::string handled;
        int dropped = 0;
        const size_t sent = PacketMiddlewares::MAX_QUEUED_PACKETS + 3;
        for (size_t index = 0; index < sent; ++index)
            middlewares.holdPacket(1, true, CHAT, "", [&, index](Answer answer, const std::string &) {
                if (answer == Answer::Next)
                    handled += (char) ('0' + index);
                else
                    ++dropped;
            });
        require(recorder.mTokens.size() == 1 && dropped == 2, "the queue is not bounded");
        for (size_t index = 0; index < recorder.mTokens.size(); ++index)
            middlewares.settle(recorder.mTokens[index], &OWNER, Answer::Next, "");
        std::string expected;
        for (size_t index = 0; index < sent - 2; ++index)
            expected += (char) ('0' + index);
        require(handled == expected, "the packets were reordered");
    }

    void nothingBecomesAYes() {
        PacketMiddlewares middlewares;
        Recorder recorder;
        middlewares.add(recorder.middleware("a", Step::Login));
        Outcome late;
        middlewares.hold(Step::Login, 1, late.done());
        middlewares.expire();
        require(late.mCount == 0, "a wait expired at once");
        middlewares.expire(PacketMiddlewares::Clock::now() + PacketMiddlewares::MAX_WAIT);
        require(late.mCount == 1 && late.mAnswer == Answer::Expired, "a wait has no end");
        require(!middlewares.settle(recorder.mTokens[0], &OWNER, Answer::Next, ""), "a late answer was taken");

        Outcome gone;
        middlewares.hold(Step::Login, 2, gone.done());
        middlewares.forget(2);
        require(!middlewares.settle(recorder.mTokens[1], &OWNER, Answer::Next, "") && gone.mCount == 0,
                "a player who left logged in");

        Outcome disabled;
        middlewares.hold(Step::Login, 3, disabled.done());
        middlewares.removeOwner(&OWNER);
        require(disabled.mCount == 1 && disabled.mAnswer == Answer::Drop, "a disabled plugin let its player in");
        require(!middlewares.watches(Step::Login, 3) && !middlewares.watches(CHAT), "a removed middleware is left");
    }

    void removedInItsOwnHandler() {
        PacketMiddlewares middlewares;
        PacketMiddlewares::Middleware middleware;
        middleware.mOwner = &OWNER;
        middleware.mPackets = {CHAT};
        uint64_t id = 0;
        middleware.mHandler = [&](const PacketMiddlewares::Call &) { middlewares.remove(id, &OWNER); };
        id = middlewares.add(middleware);
        Outcome outcome;
        middlewares.holdPacket(1, true, CHAT, "", outcome.done());
        require(outcome.mCount == 1 && outcome.mAnswer == Answer::Drop, "the wait of a removed middleware goes on");
    }

    // a ban list that goes while the profile before it still loads
    void removedBeforeItsTurn() {
        PacketMiddlewares middlewares;
        Recorder recorder;
        middlewares.add(recorder.middleware("p", Step::Login));
        PacketMiddlewares::Middleware bans = recorder.middleware("b", Step::Login);
        bans.mOwner = &OTHER_OWNER;
        middlewares.add(std::move(bans));
        Outcome login;
        middlewares.hold(Step::Login, 1, login.done());
        middlewares.removeOwner(&OTHER_OWNER);
        require(login.mCount == 0, "a wait ended before the middleware it was on answered");
        middlewares.settle(recorder.mTokens.at(0), &OWNER, Answer::Next, "");
        require(login.mCount == 1 && login.mAnswer == Answer::Drop, "a player went in without a check that is gone");
        Outcome later;
        middlewares.hold(Step::Login, 2, later.done());
        middlewares.settle(recorder.mTokens.at(1), &OWNER, Answer::Next, "");
        require(later.mCount == 1 && later.mAnswer == Answer::Next, "a removed middleware still counts");

        // one that ran for the session already has nothing left to check
        PacketMiddlewares::Middleware once = recorder.middleware("o");
        once.mOnce = true;
        const uint64_t onceId = middlewares.add(std::move(once));
        Outcome first;
        Outcome second;
        middlewares.holdPacket(1, true, CHAT, "", first.done());
        PacketMiddlewares::Middleware before = recorder.middleware("m");
        before.mPriority = PacketMiddlewares::Priority::Lowest;
        middlewares.add(std::move(before));
        middlewares.holdPacket(1, true, CHAT, "", second.done());
        middlewares.settle(recorder.mTokens.at(2), &OWNER, Answer::Next, "");
        middlewares.remove(onceId, &OWNER);
        middlewares.settle(recorder.mTokens.at(3), &OWNER, Answer::Next, "");
        require(first.mAnswer == Answer::Next && second.mCount == 1 && second.mAnswer == Answer::Next,
                "a middleware that already ran dropped the next packet");
    }

    ServerPlayer &connect(ServerNetworkHandler &owner, const NetworkIdentifier &id, uint64_t runtimeId,
                          LoginState state) {
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, runtimeId).first->second;
        player.setName(id.getAddress());
        player.setLoginState(state);
        return player;
    }

    void receive(ServerNetworkHandler &owner, const NetworkIdentifier &id, const Packet &packet) {
        BinaryStream stream;
        packet.writeWithHeader(stream, owner.getCodecContext());
        static_cast<NetworkHandler::Listener &>(owner).onDataReceived(id, stream.getBuffer());
    }

    void loginWaitsInItsOwnState() {
        ServerNetworkHandler owner("Login middlewares", "", 1);
        PacketMiddlewares &middlewares = owner.getMiddlewares();
        Recorder recorder;
        middlewares.add(recorder.middleware("a", Step::Login));

        const NetworkIdentifier id("patient", 1);
        ServerPlayer &player = connect(owner, id, 9001, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, id, player);
        require(player.getLoginState() == LoginState::Authenticated, "a held login is in another state");
        require(owner.isServerFull(NetworkIdentifier("next", 2)), "a held login has no place on the server");
        middlewares.settle(recorder.mTokens.at(0), &OWNER, Answer::Next, "");
        require(player.getLoginState() == LoginState::ResourcePacksSent, "the login did not go on");

        const NetworkIdentifier refused("refused", 3);
        ServerPlayer &second = connect(owner, refused, 9002, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, refused, second);
        middlewares.settle(recorder.mTokens.at(1), &OWNER, Answer::Disconnect, "banned");
        require(owner.isLeaving(refused) && second.getLoginState() == LoginState::Authenticated,
                "a refused login went on");

        const NetworkIdentifier impatient("impatient", 4);
        ServerPlayer &third = connect(owner, impatient, 9003, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, impatient, third);
        receive(owner, impatient, ClientToServerHandshakePacket());
        require(owner.isLeaving(impatient), "a second handshake was taken during the wait");
        middlewares.settle(recorder.mTokens.at(2), &OWNER, Answer::Next, "");
        require(third.getLoginState() == LoginState::Authenticated, "a leaving player logged in");

        const NetworkIdentifier erased("erased", 5);
        ServerPlayer &fourth = connect(owner, erased, 9004, LoginState::EncryptionHandshake);
        LoginHandler::claimSave(owner, erased, fourth);
        owner.erasePlayer(erased);
        ServerPlayer &back = connect(owner, erased, 9005, LoginState::Connecting);
        require(!middlewares.settle(recorder.mTokens.at(3), &OWNER, Answer::Next, "")
                        && back.getLoginState() == LoginState::Connecting,
                "the login of the session before went on");
    }

    void theWorldWaitsForTheSpawnStep() {
        ServerNetworkHandler owner("Spawn middlewares", "", 4);
        PacketMiddlewares &middlewares = owner.getMiddlewares();
        Recorder recorder;
        middlewares.add(recorder.middleware("a", Step::Spawn));
        const NetworkIdentifier id("loading", 1);
        ServerPlayer &player = connect(owner, id, 9001, LoginState::StartGameSent);

        receive(owner, id, SetLocalPlayerAsInitializedPacket());
        require(!player.isSpawned() && !owner.isLeaving(id), "a client spawned before its terrain");
        player.addSentChunkCount(ChunkStreamHandler::SPAWN_CHUNK_COUNT);
        LoginHandler::checkTerrainReady(owner, player);
        LoginHandler::checkTerrainReady(owner, player);
        require(recorder.mTokens.size() == 1 && !player.mayEnterWorld(), "the spawn did not wait");
        receive(owner, id, SetLocalPlayerAsInitializedPacket());
        require(!player.isSpawned(), "a client skipped the middlewares");

        int commands = 0;
        owner.getEventBus().before().mPlayerCommand.subscribe([&commands](PlayerCommandBeforeEvent &event) {
            ++commands;
            event.setCancelled(true);
        });
        CommandRequestPacket command;
        command.mCommand = "/list";
        receive(owner, id, command);
        require(commands == 0 && !owner.isLeaving(id), "a waiting player ran a command");

        middlewares.settle(recorder.mTokens[0], &OWNER, Answer::Next, "");
        require(player.mayEnterWorld(), "the spawn did not go on");
        receive(owner, id, SetLocalPlayerAsInitializedPacket());
        require(player.isSpawned(), "the player could not spawn after the wait");
        receive(owner, id, command);
        require(commands == 1, "a player in the world could not run a command");

        // the terrain of another dimension
        player.setSpawnChunksReady(false);
        LoginHandler::checkTerrainReady(owner, player);
        require(recorder.mTokens.size() == 1, "a change of dimension waited too");
    }

    void aHeldPacketIsHandledOnce() {
        ServerNetworkHandler owner("Packet middlewares", "", 4);
        PacketMiddlewares &middlewares = owner.getMiddlewares();
        const NetworkIdentifier id("talker", 1);
        ServerPlayer &player = connect(owner, id, 9001, LoginState::Spawned);
        std::string heard;
        owner.getEventBus().before().mChatSend.subscribe([&heard](PlayerChatBeforeEvent &event) {
            heard += event.mMessage;
            event.setCancelled(true);
        });

        TextPacket chat;
        chat.mType = TextPacket::Type::Chat;
        chat.mSourceName = player.getName();
        chat.mMessage = "a";
        receive(owner, id, chat);
        require(heard == "a", "the chat of the test is not handled");

        Recorder recorder;
        middlewares.add(recorder.middleware("m"));
        chat.mMessage = "b";
        receive(owner, id, chat);
        chat.mMessage = "c";
        receive(owner, id, chat);
        require(heard == "a" && recorder.mTokens.size() == 1, "a held packet was handled");
        middlewares.settle(recorder.mTokens[0], &OWNER, Answer::Next, "");
        require(heard == "ab", "a released packet was not handled once");
        middlewares.settle(recorder.mTokens.at(1), &OWNER, Answer::Drop, "");
        require(heard == "ab" && !owner.isLeaving(id), "a dropped packet was handled");
        chat.mMessage = "d";
        receive(owner, id, chat);
        middlewares.settle(recorder.mTokens.at(2), &OWNER, Answer::Disconnect, "rude");
        require(heard == "ab" && owner.isLeaving(id), "a refused packet kept its player");

        require(ServerNetworkHandler::canHoldPacket(CHAT)
                        && !ServerNetworkHandler::canHoldPacket(MinecraftPacketIds::PlayerAuthInput)
                        && !ServerNetworkHandler::canHoldPacket(MinecraftPacketIds::Login)
                        && !ServerNetworkHandler::canHoldPacket(MinecraftPacketIds::StartGame),
                "the wrong packets may wait");
    }
}

int main() {
    try {
        middlewaresRunInOrder();
        aRefusalStopsTheRest();
        answersAtOnce();
        onceAndSessionAndState();
        packetsQueueInOrder();
        nothingBecomesAYes();
        removedInItsOwnHandler();
        removedBeforeItsTurn();
        loginWaitsInItsOwnState();
        theWorldWaitsForTheSpawnStep();
        aHeldPacketIsHandledOnce();
        std::cout << "packet middleware checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
