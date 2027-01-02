#include "PluginApiTestSupport.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ILogEndPoint.h"
#include "Core/Event/EventBus.h"
#include "BuildInfo.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/AvailableCommandsPacket.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandMap.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace PluginApiTests {
    namespace {
        using falcon::CommandContext;
        using falcon::CommandParameter;
        using falcon::CommandParamType;
        using falcon::CommandPermission;

        class LogRecorder : public ILogEndPoint {
        public:
            void log(const LogDetails &details) override {
                std::lock_guard<std::mutex> lock(mMutex);
                mLines.emplace_back(details.mLevel, details.mMessage);
            }

            bool has(LogLevel level, const std::string &text) {
                std::lock_guard<std::mutex> lock(mMutex);
                return std::any_of(mLines.begin(), mLines.end(), [&](const auto &line) {
                    return line.first == level && line.second.find(text) != std::string::npos;
                });
            }

        private:
            std::mutex mMutex;
            std::vector<std::pair<LogLevel, std::string>> mLines;
        };

        void pluginItself(Server &server) {
            server.mLoaded.mDataFolder = (std::filesystem::temp_directory_path() / "falcon-surface-data").string();
            std::filesystem::create_directories(server.mLoaded.mDataFolder);
            same(server.plugin().name(), std::string("Surface"), "the name");
            same(server.plugin().dataFolder(), server.mLoaded.mDataFolder, "the data folder");
            same(falcon::Server::version(), std::string(FalconBuildInfo::kVersion), "the version");

            std::filesystem::remove_all(server.mLoaded.mDataFolder + "/surface");
            auto settings = server.plugin().openConfig("surface/settings.yml");
            settings->set("limits.players", 5);
            settings.save();
            const std::vector<std::string> names = server.plugin().configNames("surface");
            require(names == std::vector<std::string>{"surface/settings.yml"}
                            && server.plugin().openConfig(names[0])->get<int>("limits.players") == 5,
                    "a configuration file did not come back");

            const auto recorder = std::make_shared<LogRecorder>();
            BedrockLog::addEndPoint(recorder);
            server.plugin().logger().info("an info");
            server.plugin().logger().warning("a warning");
            server.plugin().logger().error("an error");
            BedrockLog::flush();
            const bool logged = recorder->has(LogLevel::Info, "[Surface] an info")
                                && recorder->has(LogLevel::Warning, "[Surface] a warning")
                                && recorder->has(LogLevel::Error, "[Surface] an error");
            BedrockLog::removeEndPoint(recorder);
            require(logged, "the lines were not logged under the plugin's name");
            std::filesystem::remove_all(server.mLoaded.mDataFolder);
        }

        void administration(Server &server) {
            using S = falcon::Server;
            require(S::ban("Griefer", "why") && S::isBanned("griefer") && !S::isBanned("Friend") && !S::ban(""),
                    "the bans");
            require(S::bannedNames() == std::vector<std::string>{"griefer"}, "the banned names");
            require(S::pardon("Griefer") && !S::pardon("Griefer") && S::bannedNames().empty(), "the pardon");
            require(S::banIp("203.0.113.9") && S::isIpBanned("203.0.113.9")
                            && S::bannedIps() == std::vector<std::string>{"203.0.113.9"},
                    "the banned address");
            require(S::pardonIp("203.0.113.9") && !S::pardonIp("203.0.113.9") && S::bannedIps().empty(),
                    "the address pardoned");

            require(S::mute("Loud", 3600, "noise") && S::isMuted("Loud") && !S::isMuted("Quiet") && !S::mute(""),
                    "the mutes");
            require(S::mutedNames().size() == 1, "the muted names");
            require(S::mute("Tester"), "the player was not muted");
            Watch<falcon::PlayerChatAfterEvent> said;
            server.player().chat("anyone?");
            said.expect(0, "what a muted player said");
            require(S::unmute("Tester") && S::unmute("Loud") && !S::unmute("Loud") && S::mutedNames().empty(),
                    "the unmutes");

            require(S::allowListAdd("Friend") && S::allowList() == std::vector<std::string>{"Friend"},
                    "the allow list");
            S::setAllowListEnabled(true);
            require(S::allowListEnabled(), "the allow list is off");
            S::setAllowListEnabled(false);
            require(!S::allowListEnabled() && S::allowListRemove("Friend") && !S::allowListRemove("Friend")
                            && S::allowList().empty(),
                    "the allow list stayed");

            S::setMotd("Surface");
            same(S::motd(), std::string("Surface"), "the message of the day");
            require(S::setMaxPlayers(40) && S::maxPlayers() == 40 && !S::setMaxPlayers(0) && !S::setMaxPlayers(5000),
                    "the limit");
            require(S::setDifficulty(falcon::Difficulty::Hard) && S::difficulty() == falcon::Difficulty::Hard
                            && !S::setDifficulty((falcon::Difficulty) 4),
                    "the difficulty");
            near(S::tps(), 20, "the ticks a second of an idle server");
            require(S::millisecondsPerTick() >= 0, "the time of a tick");

            // a ban of somebody online
            require(S::ban("Tester", "bye"), "the player was not banned");
            server.flush();
            require(server.mOwner.isLeaving(server.mPlayer.getNetworkIdentifier()), "a banned player stays");
            require(S::pardon("Tester"), "the player was not pardoned");

            require(!ServerTickProbe::isStopping(server.mOwner), "the server stops already");
            S::shutdown();
            require(ServerTickProbe::isStopping(server.mOwner), "the server does not stop");
        }

        void plugins(Server &server) {
            require(falcon::Server::plugins().empty() && !falcon::Server::pluginVersion("Surface")
                            && !falcon::Server::isPluginEnabled("Surface"),
                    "a plugin outside the server's folder is listed");
            auto &loaded = const_cast<std::vector<std::unique_ptr<LoadedPlugin>> &>(
                    server.mOwner.getPluginManager().getPlugins());
            loaded.push_back(std::make_unique<LoadedPlugin>());
            loaded.back()->mDescription.mName = "Listed";
            loaded.back()->mDescription.mVersion = "4.5.6";
            loaded.back()->mDescription.mRuntime = "wasm";
            require(falcon::Server::plugins() == std::vector<std::string>{"Listed"}
                            && falcon::Server::pluginVersion("listed") == "4.5.6"
                            && !falcon::Server::isPluginEnabled("Listed"),
                    "the plugin is not listed");
            loaded.back()->mEnabled = true;
            require(falcon::Server::isPluginEnabled("LISTED"), "the plugin is not enabled");
            loaded.back()->mEnabled = false;
        }

        void commands(Server &server) {
            const falcon::Commands &commands = server.plugin().commands();
            std::vector<std::string> arguments;
            std::string sender;
            std::string rest;
            bool player = false;
            bool allowed = false;
            const auto handler = [&](CommandContext &context) {
                arguments = context.arguments();
                sender = context.senderName();
                player = context.player().has_value();
                allowed = context.hasPermission("surface.probe");
                rest = context.rest(1);
                context.reply("answer");
                require(context.replyTranslated(falcon::Translatable::vanilla("commands.generic.syntax")), "the reply");
                return arguments.empty() || arguments[0] != "fail";
            };
            require(commands.add("probe", "Probes", "/probe", handler, CommandPermission::Any),
                    "the command was refused");
            require(!commands.add("", "d", "u", handler) && !commands.add("two words", "d", "u", handler),
                    "a bad name");
            require(commands.addOverload("probe", {{"mode", CommandParamType::Enum, false, {"fast", "slow"}},
                                                   {"count", CommandParamType::Int, true, {}}})
                            && commands.addOverload("probe", {{"text", CommandParamType::RawText, true, {}}})
                            && !commands.addOverload("nothing", {})
                            && !commands.addOverload("probe", {{"mode", CommandParamType::Enum, false, {}}})
                            && !commands.addOverload("probe", {{"", CommandParamType::Int, false, {}}}),
                    "the overloads taken");
            const Command *registered = server.mOwner.getCommands().getCommand("probe");
            require(registered != nullptr && registered->getOverloads().size() == 2
                            && registered->getOverloads()[0].mParameters[0].mEnumData.mValues
                                       == std::vector<std::string>{"fast", "slow"},
                    "the overloads were lost");

            require(server.player().executeCommand("probe fast 3"), "the command failed");
            require(arguments == std::vector<std::string>{"fast", "3"} && player && sender == "Tester" && !allowed
                            && rest == "3",
                    "what the handler was given");
            require(server.sentCount((uint32_t) MinecraftPacketIds::CommandOutput)
                                    + server.sentCount((uint32_t) MinecraftPacketIds::Text)
                            > 0,
                    "the answer was not sent");
            require(commands.execute("probe one  \"two three\" four") && !player
                            && rest.find("two three\" four") != std::string::npos,
                    "the console's line");
            require(!commands.execute("probe fail") && !commands.execute("nosuchcommand") && !commands.execute(""),
                    "a failed command succeeded");

            require(commands.setAliases("probe", {"pr", "pb"}) && !commands.setAliases("nothing", {"x"}),
                    "the aliases");
            arguments.clear();
            require(commands.execute("pb slow") && arguments == std::vector<std::string>{"slow"},
                    "the alias does not run");
            require(commands.setAliases("probe", {}) && !commands.execute("pb slow"), "the alias stayed");

            require(server.plugin().permissions().add("surface.probe", falcon::PermissionDefault::False),
                    "the permission");
            require(commands.setPermission("probe", "surface.probe")
                            && !commands.setPermission("nothing", "surface.probe")
                            && !commands.setPermission("probe", "surface.probe", 7),
                    "the permissions of the command");
            require(!server.player().executeCommand("probe fast"), "a player without the permission ran it");
            server.player().setPermission("surface.probe");
            require(server.player().executeCommand("probe fast") && allowed,
                    "the permission does not open the command");
            require(commands.setPermission("probe", "") && commands.setPermission("probe", "surface.slow", 1),
                    "the overload");
            require(server.player().executeCommand("probe fast")
                            && !server.player().executeCommand("probe something else"),
                    "the permission of one overload");
        }

        void tasks(Server &server) {
            const falcon::Scheduler &scheduler = server.plugin().scheduler();
            PluginManager &plugins = server.mOwner.getPluginManager();
            int later = 0;
            int repeated = 0;
            int cancelled = 0;
            require(scheduler.delay(2, [&] { ++later; }) != 0, "the task was refused");
            const uint64_t every = scheduler.repeat(1, 2, [&] { ++repeated; });
            const uint64_t never = scheduler.delay(1, [&] { ++cancelled; });
            scheduler.cancel(never);
            for (int tick = 0; tick < 6; ++tick)
                plugins.tick();
            same(later, 1, "the delayed task");
            require(repeated == 3, "the repeated task ran " + std::to_string(repeated) + " times in 6 ticks");
            same(cancelled, 0, "the cancelled task");
            scheduler.cancel(every);
            plugins.tick();
            plugins.tick();
            same(repeated, 3, "the repeated task once cancelled");

            std::atomic<std::thread::id> worker{};
            std::thread::id finished;
            require(scheduler.async([&] { worker = std::this_thread::get_id(); },
                                    [&] { finished = std::this_thread::get_id(); })
                            != 0,
                    "the job was refused");
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (finished == std::thread::id() && std::chrono::steady_clock::now() < deadline) {
                plugins.tick();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            require(finished == std::this_thread::get_id() && worker.load() != finished
                            && worker.load() != std::thread::id(),
                    "the job ran on the wrong threads");
        }

        void services(Server &server) {
            const falcon::Services &services = server.plugin().services();
            require(!services.has("surface:add") && !services.provider("surface:add")
                            && !services.call("surface:add", "1"),
                    "a service out of nowhere");
            require(services.provide("surface:echo", [](const std::string &request) { return "<" + request + ">"; }),
                    "the service was refused");
            require(!services.provide("", [](const std::string &) { return std::string(); }),
                    "a service without a name");
            require(services.has("surface:echo") && services.provider("surface:echo") == "Surface"
                            && services.call("surface:echo", "hi") == "<hi>",
                    "the service does not answer");
            LoadedPlugin other;
            other.mDescription.mName = "Other";
            other.mEnabled = true;
            const auto handler = [](const char *, void *) -> const char * { return "stolen"; };
            require(PluginServerApi::get().registerService(PluginManager::toHandle(other), "surface:echo", handler,
                                                           nullptr)
                            == 0,
                    "another plugin took the service");
            services.withdraw("surface:echo");
            require(!services.has("surface:echo") && !services.call("surface:echo"), "the service stayed");
        }

        void serviceValues(Server &server) {
            const falcon::Services &services = server.plugin().services();
            const FalconServerApi &api = PluginServerApi::get();
            const std::vector<int64_t> numbers = {1, 2, 3};
            require(services.provideValues("surface:sum", [&](const falcon::ServiceArguments &arguments) {
                const auto view = arguments.get<falcon::ServiceArray<int64_t>>(0);
                require(!view || view->data() == numbers.data(), "the server copied the array");
                int64_t sum = arguments.get<int64_t>(1).value_or(0);
                for (const int64_t number: view.value_or(falcon::ServiceArray<int64_t>(nullptr, 0)))
                    sum += number;
                return sum;
            }), "the service was refused");
            require(services.has("surface:sum") && services.provider("surface:sum") == "Surface"
                            && services.call<int64_t>("surface:sum", numbers, 10) == 16,
                    "the values were lost");
            require(!services.call<int64_t>("surface:none", 1) && !services.call<void>("surface:none"),
                    "a service out of nowhere");

            // a text call on a service of values, and the other way round
            require(services.call("surface:sum", "text") == "0", "the text call");
            services.provideValues("surface:same", [](const falcon::ServiceArguments &arguments) {
                return arguments.get<std::string>(0);
            });
            require(services.call("surface:same", "a \"text\"") == "a \"text\"" && services.call("surface:same") == "",
                    "the text of a text call");
            services.provide("surface:text", [](const std::string &request) { return request; });
            const auto text = [&](const std::string &expected, const auto &...arguments) {
                const auto answer = services.call<std::string>("surface:text", arguments...);
                require(answer == expected, "the text service got " + answer.value_or("nothing"));
            };
            text("");
            text("plain", "plain");
            text("[7]", 7);
            text(R"(["a\"b",-5,1.5,true,null,[1,2,3],[0.5],["x","y"],[255]])", "a\"b", -5, 1.5, true, nullptr, numbers,
                 std::vector<float>{0.5f}, std::vector<std::string>{"x", "y"}, std::vector<uint8_t>{255});
            text("[null]", std::numeric_limits<double>::infinity());
            require(!services.call<std::string>("surface:text", std::map<int, int>{}), "an object as a text");
            require(services.call<std::string>("falcon:transactions", "{}") == R"({"status":"invalid"})",
                    "the service of the server");

            // what a plugin gets wrong in C
            FalconServiceValue value{99, 0, 0, 0, nullptr};
            require(api.callServiceValues("surface:sum", &value, 1, nullptr, nullptr) == 0, "an unknown type");
            value = {FALCON_SERVICE_VALUE_TEXT, 4, 0, 0, nullptr};
            require(api.callServiceValues("surface:sum", &value, 1, nullptr, nullptr) == 0, "a text at null");
            require(api.callServiceValues("surface:sum", nullptr, 1, nullptr, nullptr) == 0
                            && api.callServiceValues(nullptr, nullptr, 0, nullptr, nullptr) == 0,
                    "arguments at null");
            const std::vector<FalconServiceValue> many(256, FalconServiceValue{});
            require(api.callServiceValues("surface:sum", many.data(), 255, nullptr, nullptr) == 1
                            && api.callServiceValues("surface:sum", many.data(), 256, nullptr, nullptr) == 0,
                    "too many arguments");
            require(api.registerServiceValues(PluginManager::toHandle(*const_cast<LoadedPlugin *>(
                                                      server.mOwner.getPluginManager().getServices().getProvider(
                                                              "surface:sum"))),
                                              "surface:null", nullptr, nullptr)
                            == 0,
                    "a service without a handler");

            LoadedPlugin other;
            other.mDescription.mName = "Other";
            other.mEnabled = true;
            const auto twice = [](const FalconServiceValue *, uint32_t, FalconServiceReply reply, void *replyData,
                                  void *) {
                for (const int64_t number: {1, 2}) {
                    const FalconServiceValue answer{FALCON_SERVICE_VALUE_INTEGER, 0, number, 0, nullptr};
                    reply(&answer, replyData);
                }
            };
            FalconPlugin *handle = PluginManager::toHandle(other);
            require(api.registerServiceValues(handle, "surface:sum", twice, nullptr) == 0,
                    "another plugin took the service");
            PluginServices &registry = server.mOwner.getPluginManager().getServices();
            require(registry.registerValues(other, "other:twice", twice, nullptr)
                            && services.call<int>("other:twice") == 1,
                    "the second answer counted");
            other.mEnabled = false;
            require(!services.call<int>("other:twice"), "a disabled plugin answered");
            registry.removePlugin(other);

            int depth = 0;
            services.provideValues("surface:deep", [&](const falcon::ServiceArguments &) {
                ++depth;
                return services.call<int>("surface:deep").value_or(depth);
            });
            require(services.call<int>("surface:deep") == 16, "a service that calls itself without end");

            for (const char *name: {"surface:sum", "surface:same", "surface:text", "surface:deep"})
                services.withdraw(name);
            require(!services.has("surface:sum") && !services.call<int64_t>("surface:sum", numbers),
                    "the service stayed");
        }

        void customEvents(Server &server) {
            const falcon::Services &services = server.plugin().services();
            std::string order;
            const uint64_t first = services.on(
                    "surface:news",
                    [&](falcon::CustomEvent &event) {
                        require(event.type() == FALCON_EVENT_CUSTOM && event.name() == "surface:news"
                                        && event.source() == "Surface",
                                "another event was heard");
                        order += "1" + event.data();
                        event.setData("b");
                        event.cancel();
                    },
                    falcon::EventPriority::Low);
            const uint64_t skipping = services.on(
                    "surface:news", [&](falcon::CustomEvent &) { order += "never"; }, falcon::EventPriority::Normal,
                    true);
            const uint64_t last = services.on(
                    "surface:news",
                    [&](falcon::CustomEvent &event) {
                        order += "2" + event.data();
                        event.setData("too late");
                        event.setCancelled(false);
                    },
                    falcon::EventPriority::Monitor);
            require(first != 0 && skipping != 0 && last != 0 && services.on("", [](falcon::CustomEvent &) {}) == 0,
                    "the listeners taken");
            const falcon::CustomEventResult result = services.fire("surface:news", "a", true);
            require(order == "1a2b" && result.cancelled && result.data == "b", "what was heard: " + order);
            services.off(first);
            order.clear();
            const falcon::CustomEventResult plain = services.fire("surface:news", "c");
            require(order == "never2c" && !plain.cancelled && plain.data == "c", "after one left: " + order);
            services.off(skipping);
            services.off(last);
            require(services.fire("surface:nobody", "d").data == "d", "an event nobody hears");
        }

        // who hears an event, in which order, and what each of them may still change
        void listeners(Server &server) {
            std::string order;
            using falcon::EventPriority;
            using Food = falcon::PlayerFoodChangeEvent;
            Watch<Food> monitor(
                    [&](Food &event) {
                        order += "M";
                        event.setCancelled(false);
                        event.setFood(1);
                    },
                    EventPriority::Monitor);
            Watch<Food> highest([&](Food &) { order += "5"; }, EventPriority::Highest);
            Watch<Food> polite([&](Food &) { order += "never"; }, EventPriority::High, true);
            Watch<Food> second([&](Food &) { order += "3"; }, EventPriority::Normal);
            Watch<Food> cancelling(
                    [&](Food &event) {
                        order += "2";
                        require(event.isCancellable() && !event.isCancelled(), "the event starts cancelled");
                        event.cancel();
                        require(event.isCancelled(), "the event was not cancelled");
                    },
                    EventPriority::Low);
            Watch<Food> lowest([&](Food &) { order += "1"; }, EventPriority::Lowest);
            server.mPlayer.setFood(10);
            server.mPlayer.consumeFood(4, 0);
            same(order, std::string("1235M"), "the order");
            near(server.player().food(), 10, "the food after a refused change");

            const falcon::Events &events = server.plugin().events();
            uint64_t self = 0;
            int calls = 0;
            self = events.on<falcon::PlayerJumpEvent>([&](falcon::PlayerJumpEvent &event) {
                ++calls;
                require(!event.isCancellable(), "a jump can be cancelled");
                event.cancel();
                require(!event.isCancelled(), "a jump was cancelled");
                events.off(self);
            });
            PlayerJumpAfterEvent jump(server.mPlayer);
            server.mOwner.getEventBus().after().mPlayerJump.emit(jump);
            server.mOwner.getEventBus().after().mPlayerJump.emit(jump);
            same(calls, 1, "a listener that left while it ran");
        }
    }

    std::vector<Case> serverCases() {
        return {{"plugin", &pluginItself},
                {"administration", &administration},
                {"plugins", &plugins},
                {"commands", &commands},
                {"tasks", &tasks},
                {"services", &services},
                {"service-values", &serviceValues},
                {"custom-events", &customEvents},
                {"listeners", &listeners}};
    }
}
