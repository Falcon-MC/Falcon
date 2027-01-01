#include "PluginApiWasmGuest.h"

#include <map>

// the cases of every event once more with a guest that listens to all of them: what it reads from an event is what the
// C table reads, and what it writes is there to read
namespace PluginApiTests {
    namespace {
        using Value = WitValue;

        const Value NOTHING;
        const float KNOCKBACK = 0.375f;

        // the functions of `event` that gave or changed something, in every case so far
        std::set<std::string> &useful() {
            static std::set<std::string> names;
            return names;
        }

        const FalconServerApi &api() {
            return PluginServerApi::get();
        }

        Value text(const char *value) {
            return value == nullptr ? "" : value;
        }

        Value optional(const char *value) {
            return value == nullptr ? NOTHING : Value(value);
        }

        Value vec(const FalconVec3 &value) {
            return Value::of(value.x, value.y, value.z);
        }

        Value position(const FalconBlockPos &value) {
            return Value::of(value.x, value.y, value.z);
        }

        Value idOf(FalconEntity *entity) {
            return entity == nullptr ? NOTHING : Value(api().entityRuntimeId(entity));
        }

        Value idOf(FalconPlayer *player) {
            return player == nullptr ? NOTHING : idOf(api().playerEntity(player));
        }

        Value stack(FalconItem *item) {
            if (item == nullptr || api().itemIsEmpty(item) != 0)
                return NOTHING;
            return Value::of(api().itemIdentifier(item), api().itemCount(item), api().itemDamage(item));
        }

        Value effect(FalconEvent *event) {
            FalconEffect value{};
            if (api().eventEffect(event, &value) == 0)
                return NOTHING;
            return Value::of(value.type, value.duration, value.amplifier, value.showParticles != 0, value.ambient != 0);
        }

        Value knockback(FalconEvent *event) {
            float horizontal = 0;
            float vertical = 0;
            if (api().eventKnockback(event, &horizontal, &vertical) == 0)
                return NOTHING;
            return Value::of((double) horizontal, (double) vertical);
        }

        Value packetData(FalconEvent *event) {
            uint32_t length = 0;
            const uint8_t *data = api().eventPacketData(event, &length);
            return data == nullptr ? std::vector<uint8_t>() : std::vector<uint8_t>(data, data + length);
        }

        Value pack(FalconEvent *event) {
            FalconOfferedResourcePack pack{};
            if (api().eventResourcePackAt(event, 0, &pack) == 0)
                return NOTHING;
            return Value::of(pack.id, pack.name, pack.version, pack.contentKey, pack.sha256, pack.size,
                             std::string(reinterpret_cast<const char *>(pack.data), pack.dataSize));
        }

        struct Reader {
            const char *mName;
            Value (*mRead)(FalconEvent *event);
        };

        const Reader READERS[] = {
                {"event-type", [](FalconEvent *event) { return Value(api().eventType(event)); }},
                {"event-is-cancellable", [](FalconEvent *event) { return Value(api().eventIsCancellable(event)); }},
                {"event-is-cancelled", [](FalconEvent *event) { return Value(api().eventIsCancelled(event)); }},
                {"event-player", [](FalconEvent *event) { return idOf(api().eventPlayer(event)); }},
                {"event-message", [](FalconEvent *event) { return optional(api().eventMessage(event)); }},
                {"event-message-is-default",
                 [](FalconEvent *event) { return Value(api().eventMessageIsDefault(event)); }},
                {"event-chat-channel", [](FalconEvent *event) { return optional(api().eventChatChannel(event)); }},
                {"event-entity", [](FalconEvent *event) { return idOf(api().eventEntity(event)); }},
                {"event-attacker", [](FalconEvent *event) { return idOf(api().eventAttacker(event)); }},
                {"event-target", [](FalconEvent *event) { return idOf(api().eventTarget(event)); }},
                {"event-block-position", [](FalconEvent *event) { return position(api().eventBlockPosition(event)); }},
                {"event-block-face", [](FalconEvent *event) { return Value(api().eventBlockFace(event)); }},
                {"event-block-name", [](FalconEvent *event) { return text(api().eventBlockName(event)); }},
                {"event-previous-block-name",
                 [](FalconEvent *event) { return text(api().eventPreviousBlockName(event)); }},
                {"event-amount", [](FalconEvent *event) { return Value(api().eventAmount(event)); }},
                {"event-previous-amount", [](FalconEvent *event) { return Value(api().eventPreviousAmount(event)); }},
                {"event-cause", [](FalconEvent *event) { return text(api().eventCause(event)); }},
                {"event-from", [](FalconEvent *event) { return vec(api().eventFrom(event)); }},
                {"event-to", [](FalconEvent *event) { return vec(api().eventTo(event)); }},
                {"event-position", [](FalconEvent *event) { return vec(api().eventPosition(event)); }},
                {"event-packet-id", [](FalconEvent *event) { return Value(api().eventPacketId(event)); }},
                {"event-packet-data", &packetData},
                {"event-block-count", [](FalconEvent *event) { return Value(api().eventBlockCount(event)); }},
                {"event-game-mode", [](FalconEvent *event) { return Value(api().eventGameMode(event)); }},
                {"event-previous-game-mode",
                 [](FalconEvent *event) { return Value(api().eventPreviousGameMode(event)); }},
                {"event-dimension", [](FalconEvent *event) { return Value(api().eventDimension(event)); }},
                {"event-previous-dimension",
                 [](FalconEvent *event) { return Value(api().eventPreviousDimension(event)); }},
                {"event-tick", [](FalconEvent *event) { return Value(api().eventTick(event)); }},
                {"event-source-container", [](FalconEvent *event) { return text(api().eventSourceContainer(event)); }},
                {"event-source-slot", [](FalconEvent *event) { return Value(api().eventSourceSlot(event)); }},
                {"event-destination-container",
                 [](FalconEvent *event) { return text(api().eventDestinationContainer(event)); }},
                {"event-destination-slot", [](FalconEvent *event) { return Value(api().eventDestinationSlot(event)); }},
                {"event-name", [](FalconEvent *event) { return text(api().eventName(event)); }},
                {"event-data", [](FalconEvent *event) { return text(api().eventData(event)); }},
                {"event-state", [](FalconEvent *event) { return Value(api().eventState(event) != 0); }},
                {"event-chunk-x", [](FalconEvent *event) { return Value(api().eventChunkX(event)); }},
                {"event-chunk-z", [](FalconEvent *event) { return Value(api().eventChunkZ(event)); }},
                {"event-world-name", [](FalconEvent *event) { return text(api().eventWorldName(event)); }},
                {"event-previous-world-name",
                 [](FalconEvent *event) { return text(api().eventPreviousWorldName(event)); }},
                {"event-address", [](FalconEvent *event) { return text(api().eventAddress(event)); }},
                {"event-transport", [](FalconEvent *event) { return text(api().eventTransport(event)); }},
                {"event-client-guid", [](FalconEvent *event) { return Value(api().eventClientGuid(event)); }},
                {"event-mtu-size", [](FalconEvent *event) { return Value(api().eventMtuSize(event)); }},
                {"event-client-data", [](FalconEvent *event) { return text(api().eventClientData(event)); }},
                {"event-form-id", [](FalconEvent *event) { return Value(api().eventFormId(event)); }},
                {"event-form-response", [](FalconEvent *event) { return text(api().eventFormResponse(event)); }},
                {"event-effect", &effect},
                {"event-knockback", &knockback},
                {"event-immunity-ticks", [](FalconEvent *event) { return Value(api().eventImmunityTicks(event)); }},
                {"event-drop-count", [](FalconEvent *event) { return Value(api().eventDropCount(event)); }},
                {"event-experience", [](FalconEvent *event) { return Value(api().eventExperience(event)); }},
                {"event-keep-inventory", [](FalconEvent *event) { return Value(api().eventKeepInventory(event)); }},
                {"event-keep-experience", [](FalconEvent *event) { return Value(api().eventKeepExperience(event)); }},
                {"event-resource-pack-count",
                 [](FalconEvent *event) { return Value(api().eventResourcePackCount(event)); }}};

        class Mirror {
        public:
            Mirror(Server &server) : mGuest(server) {
#define PLUGIN_API_FUNCTION(name)
#define PLUGIN_API_EVENT(NAME) _listen(FALCON_EVENT_##NAME);
#include "PluginApiInventory.inc"
#undef PLUGIN_API_FUNCTION
#undef PLUGIN_API_EVENT
                mGuest.handle([this](const WasmGuest::Callback &callback) -> uint64_t {
                    if (callback.mExport == WasmPlugin::Export::Event) {
                        try {
                            _hear(mGuest.plugin().getEvent(), callback.mArguments[0] == mFirst[_type()]);
                        } catch (const std::exception &error) {
                            if (mProblem.empty())
                                mProblem = "event " + std::to_string(_type()) + ": " + error.what();
                        }
                    }
                    return 0;
                });
            }

            // the next teleport of a player ends in the nether
            void sendToNether() {
                mToNether = true;
            }

            void check() {
                mGuest.handle(nullptr);
                require(mProblem.empty(), mProblem);
                require(!mGuest.plugin().isFaulted(), "the guest was stopped");
            }

        private:
            void _listen(FalconEventType type) {
                const auto subscribe = [&](uint32_t priority) {
                    return (uint64_t) (type == FALCON_EVENT_CUSTOM
                                               ? mGuest("subscribe-custom-event", "surface:news", priority, false)
                                               : mGuest("subscribe", type, priority, false))
                            .integer();
                };
                mFirst[type] = subscribe(FALCON_PRIORITY_LOWEST);
                require(mFirst[type] != 0 && subscribe(FALCON_PRIORITY_MONITOR) != 0, "a subscription was refused");
            }

            FalconEventType _type() {
                return api().eventType(mGuest.plugin().getEvent());
            }

            void _is(const Value &expected, const char *function) {
                mGuest.is(expected, function);
                if (!expected.isBlank())
                    useful().insert(function);
            }

            Value _stackOf(const Value &handle) {
                if (!handle.present())
                    return NOTHING;
                return Value::of(mGuest("item-identifier", handle), mGuest("item-count", handle),
                                 mGuest("item-damage", handle));
            }

            void _hear(FalconEvent *event, bool first) {
                // the packets of a whole server: a few of each case say enough
                const FalconEventType type = api().eventType(event);
                if (++mHeard[type] > 40)
                    return;
                for (const Reader &reader: READERS)
                    _is(reader.mRead(event), reader.mName);

                const auto isStack = [&](FalconItem *expected, const Value &handle, const char *function) {
                    const Value wanted = stack(expected);
                    const Value given = _stackOf(handle);
                    require(given == wanted || (!wanted.present() && given.present() && given[1] == 0),
                            std::string(function) + " gave " + given.describe() + " instead of " + wanted.describe());
                    if (wanted.present())
                        useful().insert(function);
                };
                isStack(api().eventItem(event), mGuest("event-item"), "event-item");
                isStack(api().eventResult(event), mGuest("event-result"), "event-result");
                if (api().eventDropCount(event) > 0) {
                    const Value drop = mGuest("event-drop-at", 0);
                    isStack(api().eventDropAt(event, 0), drop, "event-drop-at");
                    mGuest("[resource-drop]item", drop);
                }
                if (api().eventBlockCount(event) > 0) {
                    mGuest.is(position(api().eventBlockAt(event, 0)), "event-block-at", 0);
                    useful().insert("event-block-at");
                }
                FalconLevel *level = api().eventLevel(event);
                const Value handle = mGuest("event-level");
                require(handle.present() == (level != nullptr), "event-level");
                if (level != nullptr) {
                    mGuest.is(api().levelDimension(level), "level-dimension", handle);
                    mGuest.is(api().levelName(level), "level-name", handle);
                    mGuest("[resource-drop]level", handle);
                    useful().insert("event-level");
                }
                mGuest.is(pack(event), "event-resource-pack-at", 0);
                if (pack(event).present())
                    useful().insert("event-resource-pack-at");
                mGuest.is(text(api().eventClientDataField(event, "ThirdPartyName")), "event-client-data-field",
                          "ThirdPartyName");
                if (api().eventClientDataField(event, "ThirdPartyName") != nullptr)
                    useful().insert("event-client-data-field");
                // what an attempt asks for is not taken back
                if (first && type != FALCON_EVENT_PLAYER_LOGIN_ATTEMPT && type != FALCON_EVENT_PLAYER_PRE_LOGIN)
                    _write(event);
            }

            // what the event then says, and nothing of it once the case's own listeners come
            void _write(FalconEvent *event) {
                const auto wrote = [&](const char *function, bool changed) {
                    if (changed)
                        useful().insert(function);
                };
                const int cancelled = api().eventIsCancelled(event);
                mGuest("event-set-cancelled", cancelled == 0);
                wrote("event-set-cancelled", api().eventIsCancelled(event) != cancelled);
                mGuest("event-set-cancelled", cancelled != 0);
                same(api().eventIsCancelled(event), cancelled, "an event cancelled for good");

                const double amount = api().eventAmount(event);
                mGuest("event-set-amount", amount + 1);
                wrote("event-set-amount", api().eventAmount(event) != amount);
                mGuest("event-set-amount", amount);

                const char *message = api().eventMessage(event);
                if (message != nullptr && api().eventMessageIsDefault(event) == 0) {
                    const std::string before = message;
                    mGuest("event-set-message", "written by the guest");
                    wrote("event-set-message", std::string(api().eventMessage(event)) == "written by the guest");
                    mGuest("event-set-message", before);
                }

                const FalconVec3 to = api().eventTo(event);
                mGuest("event-set-to", Value::of(to.x + 1, to.y, to.z));
                wrote("event-set-to", api().eventTo(event).x == to.x + 1);
                mGuest("event-set-to", vec(to));

                const Value data = text(api().eventData(event));
                if (!data.text().empty()) {
                    mGuest("event-set-data", "{}");
                    wrote("event-set-data", text(api().eventData(event)) == "{}");
                    mGuest("event-set-data", data);
                    require(text(api().eventData(event)) == data, "the data did not come back");
                }

                const Value packet = packetData(event);
                if (!packet.text().empty()) {
                    mGuest("event-set-packet-data", packet.text() + "x");
                    wrote("event-set-packet-data", packetData(event) == packet.text() + "x");
                    mGuest("event-set-packet-data", packet);
                }

                if (knockback(event).present()) {
                    const Value before = knockback(event);
                    mGuest("event-set-knockback", (double) KNOCKBACK, 0.25);
                    wrote("event-set-knockback", knockback(event) == Value::of((double) KNOCKBACK, 0.25));
                    mGuest("event-set-knockback", before[0], before[1]);
                }
                const int32_t immunity = api().eventImmunityTicks(event);
                if (immunity >= 0) {
                    mGuest("event-set-immunity-ticks", immunity + 3);
                    wrote("event-set-immunity-ticks", api().eventImmunityTicks(event) == immunity + 3);
                    mGuest("event-set-immunity-ticks", immunity);
                }

                const int32_t experience = api().eventExperience(event);
                mGuest("event-set-experience", experience + 4);
                wrote("event-set-experience", api().eventExperience(event) == experience + 4);
                mGuest("event-set-experience", experience);
                const int inventory = api().eventKeepInventory(event);
                mGuest("event-set-keep-inventory", inventory == 0);
                wrote("event-set-keep-inventory", api().eventKeepInventory(event) != inventory);
                mGuest("event-set-keep-inventory", inventory != 0);
                const int kept = api().eventKeepExperience(event);
                mGuest("event-set-keep-experience", kept == 0);
                wrote("event-set-keep-experience", api().eventKeepExperience(event) != kept);
                mGuest("event-set-keep-experience", kept != 0);

                _writeStacks(event, wrote);
                _writePlaces(event, wrote);
            }

            template <typename Wrote>
            void _writeStacks(FalconEvent *event, const Wrote &wrote) {
                const uint32_t drops = api().eventDropCount(event);
                if (drops > 0) {
                    Value before = Value::of();
                    for (uint32_t index = 0; index < drops; ++index)
                        before.add(mGuest("event-drop-at", index));
                    mGuest("event-set-drops",
                           Value::of(mGuest("item-create", "emerald", 2), mGuest("item-create", "stone", 1),
                                     mGuest("item-create", "dirt", 1), mGuest("item-create", "sand", 1)));
                    wrote("event-set-drops", api().eventDropCount(event) == 4);
                    mGuest("event-set-drops", before);
                    same(api().eventDropCount(event), drops, "the drops given back");
                }
                const Value result = stack(api().eventResult(event));
                if (result.present()) {
                    const Value before = mGuest("item-copy", mGuest("event-result"));
                    mGuest("event-set-result", mGuest("item-create", "emerald", 2));
                    wrote("event-set-result", stack(api().eventResult(event)) == Value::of("minecraft:emerald", 2, 0));
                    mGuest("event-set-result", before);
                    require(stack(api().eventResult(event)) == result, "the result did not come back");
                }
            }

            template <typename Wrote>
            void _writePlaces(FalconEvent *event, const Wrote &wrote) {
                const uint32_t blocks = api().eventBlockCount(event);
                if (blocks > 0) {
                    Value before = Value::of();
                    for (uint32_t index = 0; index < blocks; ++index)
                        before.add(position(api().eventBlockAt(event, index)));
                    mGuest("event-set-blocks", Value::of());
                    wrote("event-set-blocks", api().eventBlockCount(event) == 0);
                    mGuest("event-set-blocks", before);
                    same(api().eventBlockCount(event), blocks, "the blocks given back");
                }
                if (mToNether && api().eventType(event) == FALCON_EVENT_PLAYER_TELEPORT) {
                    mToNether = false;
                    wrote("event-set-teleport-level",
                          mGuest("event-set-teleport-level", mGuest("server-level", FALCON_DIMENSION_NETHER)).integer()
                                  == 1);
                }
                const Value offered = pack(event);
                if (offered.present() && api().eventResourcePackCount(event) == 1) {
                    const bool required = api().eventState(event) != 0;
                    const Value kept = Value::of(offered[0], NOTHING);
                    require(mGuest("event-replace-resource-pack-offer", Value::of(kept), !required).integer() == 1,
                            "the offer was refused");
                    wrote("event-replace-resource-pack-offer", (api().eventState(event) != 0) != required);
                    mGuest("event-replace-resource-pack-offer", Value::of(kept), required);
                }
            }

            WasmGuest mGuest;
            std::map<FalconEventType, uint64_t> mFirst;
            std::map<FalconEventType, int> mHeard;
            bool mToNether = false;
            std::string mProblem;
        };

        // what the other cases do not show: a value that is not the first one
        void others(Server &server) {
            Mirror mirror(server);
            server.player().setGameMode(falcon::GameMode::Creative);
            server.player().setGameMode(falcon::GameMode::Survival);
            require(server.plugin().services().fire("surface:news", "fresh", true).data == "fresh", "the news changed");
            mirror.sendToNether();
            const auto nether = *falcon::Server::level(falcon::Dimension::Nether);
            require(nether.loadChunk(0, 0), "no nether");
            server.player().entity().teleport({5.5, 100, 5.5});
            require(server.player().entity().level().dimension() == falcon::Dimension::Nether, "the guest's nether");
            server.player().entity().teleport({2.5, 100, 2.5}, server.world());
            require(server.world().setGameRule("keepinventory", "true"), "the rule was refused");
            server.player().entity().kill();
            mirror.check();
        }

        // the guard: last, once every case above ran
        void everyEventFunction(Server &) {
            std::string missing;
            for (const auto &import: WasmImports::all()) {
                if (std::string(import.mInterface) == "event" && !useful().contains(import.mName))
                    missing += std::string("\n  ") + import.mName;
            }
            require(missing.empty(), "no event gave these functions something to say:" + missing);
        }
    }

    std::vector<Case> wasmEventCases() {
        const std::pair<const char *, std::vector<Case>> areas[] = {{"player-events", playerEventCases()},
                                                                    {"login-events", loginEventCases()},
                                                                    {"entity-events", entityEventCases()},
                                                                    {"block-events", blockEventCases()},
                                                                    {"inventory-events", inventoryEventCases()},
                                                                    {"server-events", serverEventCases()},
                                                                    {"content", contentCases()}};
        std::vector<Case> cases;
        for (const auto &[area, entries]: areas) {
            for (const Case &entry: entries) {
                // not those that stop the guest or freeze the content; of the content, only the packs have an event
                if (entry.mName == "start-and-stop" || entry.mName == "plugins"
                    || (std::string(area) == "content" && entry.mName != "packs"))
                    continue;
                cases.push_back({std::string(area) + "-" + entry.mName, [entry](Server &server) {
                                     Mirror mirror(server);
                                     entry.mRun(server);
                                     mirror.check();
                                 }});
            }
        }
        cases.push_back({"other-events", &others});
        cases.push_back({"every-event-function", &everyEventFunction});
        return cases;
    }
}
