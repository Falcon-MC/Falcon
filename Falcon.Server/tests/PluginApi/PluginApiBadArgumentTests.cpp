#include "PluginApiTestSupport.h"

#include "Falcon/Plugin/PluginEvent.h"
#include "Server/Commands/ServerCommandOrigin.h"

#include <climits>
#include <cstring>
#include <iostream>
#include <map>
#include <type_traits>

// every function of the table, whatever a plugin passes: a documented refusal, never a crash
namespace PluginApiTests {
    namespace {
        enum class Mode {
            // nothing but zeros
            Null,
            // handles to something that never was, or is gone
            Stale,
            // what a plugin thread passes: good handles
            OffThread,
            // good handles, no pointers and numbers at their ends
            Extreme,
            // good handles, text that is no text and blank memory behind every pointer
            Blank,
        };

        // what a refused call answers where 0 would be a real answer
        const std::map<std::string, double> REFUSALS = {
                {"channelSendMessage", -1},
                {"channelSendTranslated", -1},
                {"entityDistanceSquared", -1},
                {"entityExecuteCommand", -1},
                {"entityState", -1},
                {"eventImmunityTicks", -1},
                {"levelFillBlocks", -1},
                {"levelHighestBlockY", INT32_MIN},
                {"levelLightLevel", -1},
                {"mapCreateImage", -1},
                {"playerInputPermission", -1},
                {"playerOpenContainer", FALCON_CONTAINER_INVALID},
                {"playerPing", -1},
                {"playerPushFog", -1},
        };

        struct Handles {
            Mode mMode = Mode::Null;
            FalconPlugin *mPlugin = nullptr;
            FalconPlayer *mPlayer = nullptr;
            FalconEntity *mEntity = nullptr;
            FalconLevel *mLevel = nullptr;
            FalconEvent *mEvent = nullptr;
            FalconItem *mItem = nullptr;
            FalconCommandSender *mSender = nullptr;
            int mTurn = 0;
        };

        alignas(16) unsigned char gBlank[1 << 20];
        alignas(16) unsigned char gGone[4096];

        template <typename T>
        constexpr bool IS_REQUIRED_HANDLE = std::is_same_v<T, FalconPlugin *> || std::is_same_v<T, FalconPlayer *>
                                            || std::is_same_v<T, FalconEntity *> || std::is_same_v<T, FalconLevel *>
                                            || std::is_same_v<T, FalconEvent *>
                                            || std::is_same_v<T, FalconCommandSender *>;

        template <typename T>
        T handleOr(Handles &handles, T real) {
            if (handles.mMode == Mode::Null)
                return nullptr;
            return handles.mMode == Mode::Stale ? reinterpret_cast<T>(gGone) : real;
        }

        template <typename T>
        T make(Handles &handles) {
            const bool odd = (handles.mTurn++ & 1) != 0;
            if constexpr (std::is_same_v<T, FalconPlugin *>) {
                return handleOr(handles, handles.mPlugin);
            } else if constexpr (std::is_same_v<T, FalconPlayer *>) {
                return handleOr(handles, handles.mPlayer);
            } else if constexpr (std::is_same_v<T, FalconEntity *>) {
                return handleOr(handles, handles.mEntity);
            } else if constexpr (std::is_same_v<T, FalconLevel *>) {
                return handleOr(handles, handles.mLevel);
            } else if constexpr (std::is_same_v<T, FalconEvent *>) {
                return handleOr(handles, handles.mEvent);
            } else if constexpr (std::is_same_v<T, FalconCommandSender *>) {
                return handleOr(handles, handles.mSender);
            } else if constexpr (std::is_same_v<T, FalconItem *>) {
                return handleOr(handles, handles.mItem);
            } else if constexpr (std::is_same_v<T, const char *>) {
                return handles.mMode == Mode::Blank ? (odd ? "\xff\xfe\"%s%n\n:" : "") : nullptr;
            } else if constexpr (std::is_pointer_v<T>) {
                if constexpr (std::is_function_v<std::remove_pointer_t<T>>)
                    return nullptr;
                else
                    return handles.mMode == Mode::Blank ? reinterpret_cast<T>(gBlank) : nullptr;
            } else if constexpr (std::is_floating_point_v<T>) {
                if (handles.mMode == Mode::Extreme)
                    return odd ? std::numeric_limits<T>::quiet_NaN() : std::numeric_limits<T>::infinity();
                return handles.mMode == Mode::Blank ? (T) 1.5 : (T) 0;
            } else if constexpr (std::is_integral_v<T>) {
                if (handles.mMode == Mode::Extreme)
                    return odd ? std::numeric_limits<T>::max() : std::numeric_limits<T>::min();
                return handles.mMode == Mode::Blank ? (T) 3 : (T) 0;
            } else if constexpr (std::is_same_v<T, FalconVec3>) {
                return FalconVec3{make<double>(handles), make<double>(handles), make<double>(handles)};
            } else if constexpr (std::is_same_v<T, FalconBlockPos>) {
                const int32_t side = make<int32_t>(handles);
                return FalconBlockPos{side, side, side};
            } else {
                static_assert(std::is_void_v<T>, "an argument of a new type");
            }
        }

        // a refusal is nothing, or what REFUSALS says
        template <typename R>
        bool isRefusal(const std::string &name, const R &value) {
            if constexpr (std::is_pointer_v<R>) {
                return value == nullptr;
            } else if constexpr (std::is_arithmetic_v<R>) {
                const auto special = REFUSALS.find(name);
                return (double) value == (special == REFUSALS.end() ? 0.0 : special->second);
            } else {
                const R zero{};
                return std::memcmp(&value, &zero, sizeof(R)) == 0;
            }
        }

        template <typename Member>
        struct Call;

        template <typename R, typename... Args>
        struct Call<R (*FalconServerApi::*)(Args...)> {
            static constexpr bool NEEDS_HANDLE = (IS_REQUIRED_HANDLE<Args> || ...);

            static void run(R (*FalconServerApi::*member)(Args...), const std::string &name, Handles handles,
                            std::vector<std::string> &wrong) {
                const auto function = PluginServerApi::get().*member;
                require(function != nullptr, name + " is missing from the table");
                // braces: the arguments are made from left to right
                std::tuple<Args...> args{make<Args>(handles)...};
                if constexpr (std::is_void_v<R>) {
                    std::apply(function, args);
                } else {
                    const R result = std::apply(function, args);
                    const bool refused = handles.mMode == Mode::Null || handles.mMode == Mode::Stale;
                    if (NEEDS_HANDLE && refused && !isRefusal(name, result))
                        wrong.push_back(name);
                }
            }
        };

        void sweep(Server &server, Mode mode) {
            const falcon::Entity zombie = server.spawn("zombie", {6.5, 100, 6.5});
            const falcon::Item sword = *falcon::Item::create("diamond_sword");
            PluginEvent tick;
            tick.mType = FALCON_EVENT_SERVER_TICK;
            ServerCommandOrigin origin(&server.mOwner);
            const CommandOrigin &sender = origin;
            const PluginApiGuard::SenderScope running(sender);

            Handles handles;
            handles.mMode = mode;
            handles.mPlugin = PluginManager::toHandle(server.mLoaded);
            handles.mPlayer = server.player().handle();
            handles.mEntity = zombie.handle();
            handles.mLevel = server.world().handle();
            handles.mEvent = reinterpret_cast<FalconEvent *>(&tick);
            handles.mItem = sword.handle();
            handles.mSender = reinterpret_cast<FalconCommandSender *>(const_cast<CommandOrigin *>(&sender));

            std::vector<std::string> wrong;
            const auto call = [&](auto member, const char *name) {
                // the last name on the screen is the culprit of a crash
                if (std::getenv("FALCON_TEST_TRACE") != nullptr)
                    std::clog << name << std::endl;
                // blank again: what the last function wrote there is no argument
                std::memset(gBlank, 0, sizeof(gBlank));
                Call<decltype(member)>::run(member, name, handles, wrong);
            };
#define PLUGIN_API_FUNCTION(name) call(&FalconServerApi::name, #name);
#define PLUGIN_API_EVENT(name)
#include "PluginApiInventory.inc"
#undef PLUGIN_API_FUNCTION
#undef PLUGIN_API_EVENT
            std::string names;
            for (const std::string &name: wrong)
                names += " " + name;
            require(wrong.empty(), "a refused call was answered as if it worked:" + names);
        }

        void nothing(Server &server) {
            sweep(server, Mode::Null);
        }

        void stale(Server &server) {
            sweep(server, Mode::Stale);
        }

        void extremes(Server &server) {
            sweep(server, Mode::Extreme);
            server.flush();
            server.tick(2);
        }

        void blank(Server &server) {
            sweep(server, Mode::Blank);
            server.flush();
            server.tick(2);
        }

        // a plugin's own thread changes nothing in the game
        void offThread(Server &server) {
            server.player().setXpLevel(3);
            const falcon::Entity zombie = server.spawn("zombie", {8.5, 100, 6.5});
            const PluginApiGuard::OffMainScope worker;
            const FalconServerApi &api = PluginServerApi::get();
            api.playerSetXpLevel(server.player().handle(), 9);
            api.entityKill(zombie.handle());
            const auto refused = [&](const std::string &name, double value) {
                same(value, REFUSALS.at(name), name + " off the main thread");
            };
            refused("levelLightLevel", api.levelLightLevel(server.world().handle(), {1, 100, 1}, 0));
            refused("entityState", api.entityState(zombie.handle(), 0));
            refused("playerInputPermission", api.playerInputPermission(server.player().handle(), FALCON_INPUT_JUMP));
            refused("channelSendMessage", api.channelSendMessage("x", "y"));
            require(api.itemDyeColor(nullptr) == -1, "no item is black off the main thread");
            require(api.onlinePlayerCount() == 0 && api.serverItemInfo("stone", nullptr) == 0,
                    "a thread read the game");
            require(api.serverVersion() != nullptr && server.mPlayer.getExperience().getXpLevel() == 3
                            && Server::actorOf(zombie).isAlive(),
                    "a thread changed the game");
        }

        // handles kept past their time
        void kept(Server &server) {
            const FalconServerApi &api = PluginServerApi::get();
            const falcon::Entity zombie = server.spawn("zombie", {6.5, 100, 6.5});
            server.mOwner.removeActor(Server::actorOf(zombie).getUniqueId());
            require(api.entityIsAlive(zombie.handle()) == 0 && api.entityType(zombie.handle()) == nullptr,
                    "a removed zombie");
            FalconEvent *event = nullptr;
            {
                Watch<falcon::PlayerFoodChangeEvent> food;
                const uint64_t id = api.subscribe(
                        PluginManager::toHandle(server.mLoaded), FALCON_EVENT_PLAYER_FOOD_CHANGE,
                        FALCON_PRIORITY_NORMAL, 0,
                        [](FalconEvent *heard, void *data) { *static_cast<FalconEvent **>(data) = heard; }, &event);
                server.mPlayer.setFood(3);
                server.mPlayer.consumeFood(2, 0);
                api.unsubscribe(id);
            }
            require(event != nullptr && api.eventType(event) == 0 && api.eventPlayer(event) == nullptr,
                    "a finished event");
            FalconItem *item = api.itemCreate("stone", 1);
            api.itemDestroy(item);
            api.itemDestroy(item);
            require(api.itemCount(item) == 0 && api.itemIdentifier(item) == nullptr, "a destroyed item");
            ServerPlayer &gone = server.join("Gone", 7009, Vector3f(4.5f, 100, 4.5f));
            FalconPlayer *handle = Server::of(gone).handle();
            server.mOwner.erasePlayer(gone.getNetworkIdentifier());
            require(api.playerName(handle) == nullptr && api.playerXpLevel(handle) == 0, "a player who left");
        }
    }

    std::vector<Case> badArgumentCases() {
        return {{"nothing", &nothing},    {"stale", &stale},          {"extremes", &extremes},
                {"blank-memory", &blank}, {"off-thread", &offThread}, {"kept-handles", &kept}};
    }
}
