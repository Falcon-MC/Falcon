#include "Scripting/Binding/ScriptApi.h"
#include "Scripting/Binding/ScriptVanillaBlocks.h"
#include "Scripting/Binding/ScriptBlockActions.h"

#include "World/Actor/ServerActor.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Core/Debug/BedrockLog.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "Core/Event/EventBus.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Item/StringToItemParser.h"
#include "World/Level/Level.h"
#include "World/Level/WorldManager.h"
#include "Scripting/Binding/ScriptBootstraps.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/GraphicsOverrideParameterPacket.h"
#include "Scripting/Binding/ScriptAdminBinding.h"
#include "Scripting/Binding/ScriptNetBinding.h"
#include "Scripting/Net/ScriptNetService.h"
#include "Scripting/ScriptEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

using namespace ScriptValues;

namespace {
    // what an event not yet given to a script keeps its class under
    const char *const DRAFT_CLASS = "\x01class";

    const char *bindingLabel(ScriptApi::Binding::Kind kind) {
        switch (kind) {
            case ScriptApi::Binding::Kind::Getter:
                return "Native property getter";
            case ScriptApi::Binding::Kind::Setter:
                return "Native property setter";
            case ScriptApi::Binding::Kind::Constructor:
                return "Native constructor for";
            default:
                return "Native function";
        }
    }

    const char *bindingAction(ScriptApi::Binding::Kind kind) {
        switch (kind) {
            case ScriptApi::Binding::Kind::Getter:
                return "get property";
            case ScriptApi::Binding::Kind::Setter:
                return "set property";
            default:
                return "call function";
        }
    }

    void logException(JSContext *ctx, const std::string &pack, const std::string &where) {
        JSValue exception = JS_GetException(ctx);
        const std::string message = toString(ctx, exception);
        LOG_ERROR(LogAreaID::Script, "[%s] %s: %s", pack.c_str(), where.c_str(), message.c_str());

        JSValue stack = JS_GetPropertyStr(ctx, exception, "stack");
        if (JS_IsString(stack)) {
            const std::string trace = toString(ctx, stack);
            if (!trace.empty())
                LOG_ERROR(LogAreaID::Script, "%s", trace.c_str());
        }
        JS_FreeValue(ctx, stack);
        JS_FreeValue(ctx, exception);
    }

    template <typename T>
    bool accepts(const ScriptNative *native) {
        return dynamic_cast<const T *>(native) != nullptr;
    }

    bool acceptsPlayer(const ScriptNative *native) {
        const ScriptEntityRef *ref = dynamic_cast<const ScriptEntityRef *>(native);
        return ref != nullptr && ref->mKind == ScriptEntityRef::Kind::Player;
    }

    bool acceptsComponent(const ScriptNative *native) {
        return accepts<ScriptEntityPart>(native) || accepts<ScriptPlayerPart>(native) || accepts<ScriptItemRef>(native)
               || accepts<ScriptBlockPart>(native);
    }

    bool acceptsAny(const ScriptNative *) {
        return true;
    }


    bool hasSuffix(const std::string &text, const char *suffix) {
        const size_t length = std::strlen(suffix);
        return text.size() >= length && text.compare(text.size() - length, length, suffix) == 0;
    }

    bool (*acceptorFor(const std::string &cls))(const ScriptNative *) {
        if (hasSuffix(cls, "Signal"))
            return accepts<ScriptSignalRef>;
        if (hasSuffix(cls, "Registry"))
            return accepts<ScriptRegistryRef>;
        if (cls == "Entity")
            return accepts<ScriptEntityRef>;
        if (cls == "Player")
            return acceptsPlayer;
        if (cls == "Block")
            return accepts<ScriptBlockRef>;
        if (cls == "Dimension")
            return accepts<ScriptDimensionRef>;
        if (cls == "Component")
            return acceptsComponent;
        if (cls == "EnchantmentType" || cls == "PotionEffectType" || cls == "PotionDeliveryType")
            return accepts<ScriptNamedRef>;
        if (cls == "ItemStack" || cls.compare(0, 4, "Item") == 0)
            return accepts<ScriptItemRef>;
        if (cls == "Container" || cls == "ContainerSlot" || cls == "EntityInventoryComponent"
            || cls == "EntityEquippableComponent" || cls == "EntityEnderInventoryComponent"
            || cls == "PlayerCursorInventoryComponent")
            return accepts<ScriptContainerRef>;
        if (cls == "ScreenDisplay" || cls == "Camera" || cls == "PlayerInputPermissions" || cls == "LocatorBar")
            return accepts<ScriptPlayerPart>;
        if (cls == "EntityComponent")
            return acceptsComponent;
        if (cls.compare(0, 5, "Block") == 0 && hasSuffix(cls, "Component"))
            return accepts<ScriptBlockPart>;
        if (cls == "Structure")
            return accepts<ScriptStructureRef>;
        if (cls == "BiomeType")
            return accepts<ScriptNamedRef>;
        if (cls.compare(0, 6, "Entity") == 0 && hasSuffix(cls, "Component"))
            return accepts<ScriptEntityPart>;
        if (cls == "Effect")
            return accepts<ScriptEffectRef>;
        if (cls == "EffectType" || cls == "EntityType" || cls == "EntityHealSource" || cls == "Trigger"
            || cls == "DimensionType")
            return accepts<ScriptNamedRef>;
        if (cls == "MolangVariableMap")
            return accepts<ScriptMolangMap>;
        if (cls == "BlockCustomComponentInstance")
            return accepts<ScriptBlockPart>;
        if (cls == "BlockComponentNamedTickEvent")
            return accepts<ScriptNamedTickEvent>;
        if (cls == "BlockComponentNeighborChangedAfterEvent")
            return accepts<ScriptNeighborChangedEvent>;
        if (cls == "InputInfo")
            return accepts<ScriptInputInfoRef>;
        if (hasSuffix(cls, "Waypoint"))
            return accepts<ScriptWaypointRef>;
        if (cls == "SoundInstance" || cls == "SoundDurationInfo")
            return accepts<ScriptSoundRef>;
        if (cls == "SoundDefinition")
            return accepts<ScriptSoundDefinitionRef>;
        return acceptsAny;
    }

    // a Dimension or a Block kept by a script after its world went away would read and change the default one
    bool isWorldLoaded(ScriptApi &api, const ScriptNative *native) {
        uint32_t worldId = 0;
        if (const auto *dimension = dynamic_cast<const ScriptDimensionRef *>(native))
            worldId = dimension->mWorldId;
        else if (const auto *block = dynamic_cast<const ScriptBlockRef *>(native))
            worldId = block->mWorldId;
        else
            return true;
        return api.host().getWorlds().find(worldId) != nullptr;
    }

    // native dispatch: private constructor, privilege, bound object, live entity, then the native
    // false with the game's error thrown when a function gets too few or too many arguments
    bool takesArguments(JSContext *ctx, const ScriptMemberShape *shape, const ScriptParameters *parameters, int argc) {
        if (shape == nullptr || shape->mKind != ScriptMemberKind::Function)
            return true;
        // the shape is the one of the stable version, the beta may take more
        const auto [least, most] = parameters == nullptr
                                           ? std::pair<int, int>(shape->mLeastArguments, shape->mMostArguments)
                                           : ScriptTypes::countOf(*parameters);
        if (argc >= least && (most == 255 || argc <= most))
            return true;
        if (least == most)
            JS_ThrowTypeError(ctx, "Incorrect number of arguments to function. Expected %d, received %d", least, argc);
        else
            JS_ThrowTypeError(ctx, "Incorrect number of arguments to function. Expected %d-%d, received %d", least, most,
                              argc);
        return false;
    }

    // the converted arguments of one call
    struct ScriptArguments {
        explicit ScriptArguments(JSContext *context) : mContext(context) {}

        ScriptArguments(const ScriptArguments &) = delete;

        ScriptArguments &operator=(const ScriptArguments &) = delete;

        ~ScriptArguments() {
            for (JSValue value: mValues)
                JS_FreeValue(mContext, value);
        }

        JSContext *mContext;
        std::vector<JSValue> mValues;
    };

    JSValue bindingTrampoline(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv, int magic) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const ScriptApi::Binding &binding = api->binding(magic);
        const char *label = bindingLabel(binding.mKind);

        if (binding.mKind == ScriptApi::Binding::Kind::Constructor && binding.mFunction == nullptr) {
            const std::string className = binding.mName.substr(0, binding.mName.find(':'));
            return JS_ThrowReferenceError(ctx, "No constructor for native class '%s'.", className.c_str());
        }
        if (api->privilege() == ScriptPrivilege::Early && !binding.mEarly)
            return JS_ThrowReferenceError(ctx, "%s [%s] cannot be used in early execution.", label,
                                          binding.mName.c_str());
        if (api->privilege() == ScriptPrivilege::Restricted && binding.mBlocked)
            return JS_ThrowReferenceError(ctx, "%s [%s] cannot be used in restricted execution.", label,
                                          binding.mName.c_str());

        if (binding.mKind == ScriptApi::Binding::Kind::Constructor) {
            if (JS_IsUndefined(thisVal))
                return JS_ThrowTypeError(ctx, "must be called with new");
            if (!takesArguments(ctx, binding.mShape, binding.mParameters, argc))
                return JS_EXCEPTION;
            if (binding.mParameters == nullptr)
                return binding.mFunction(ctx, thisVal, argc, argv);
            ScriptArguments arguments(ctx);
            if (!ScriptTypes::convertArguments(*api, *binding.mParameters,
                                               binding.mName.substr(0, binding.mName.find(':')), argc, argv,
                                               arguments.mValues))
                return JS_EXCEPTION;
            return binding.mFunction(ctx, thisVal, argc, arguments.mValues.data());
        }

        const ScriptNative *native = api->native<ScriptNative>(thisVal);
        if (!binding.mStatic && (native == nullptr || !binding.mAccepts(native)))
            return JS_ThrowReferenceError(ctx, "%s [%s] object bound to prototype does not exist.", label,
                                          binding.mName.c_str());

        // an entity told of before the server lists it has its id and type already
        if (binding.mEntity && !api->isFixingConstants()) {
            const ScriptEntityRef *ref = api->native<ScriptEntityRef>(thisVal);
            const std::string member = binding.mName.substr(binding.mName.rfind(':') + 1);
            if (api->resolveEntity(*ref) == nullptr && member != "isValid")
                return api->throwInvalidEntity(bindingAction(binding.mKind), member, *ref);
        }

        if (binding.mPlace && !binding.mStatic && !isWorldLoaded(*api, native)) {
            const std::string member = binding.mName.substr(binding.mName.rfind(':') + 1);
            if (member != "isValid" && member != "id")
                return api->throwError("LocationInUnloadedChunkError", std::string("Failed to ")
                                       + bindingAction(binding.mKind) + " '" + member
                                       + "' because its world has been unloaded.");
        }

        if (!takesArguments(ctx, binding.mShape, binding.mParameters, argc))
            return JS_EXCEPTION;
        ScriptArguments arguments(ctx);
        if (binding.mParameters != nullptr) {
            if (binding.mKind == ScriptApi::Binding::Kind::Setter) {
                arguments.mValues.assign(1, JS_UNDEFINED);
                if (!ScriptTypes::convertValue(*api, *binding.mParameters, binding.mName,
                                               argc > 0 ? argv[0] : JS_UNDEFINED, arguments.mValues[0]))
                    return JS_EXCEPTION;
                argc = 1;
            } else if (!ScriptTypes::convertArguments(*api, *binding.mParameters, binding.mName, argc, argv,
                                                      arguments.mValues)) {
                return JS_EXCEPTION;
            }
            argv = arguments.mValues.data();
        }

        // Component members stay readable on a dead component, as isValid reports it
        ScriptItemRef *item = binding.mStatic ? nullptr : api->native<ScriptItemRef>(thisVal);
        if (item != nullptr && item->mWeak && binding.mName.compare(0, 11, "Component::") != 0) {
            std::shared_ptr<ScriptItemData> stack = item->mStack.lock();
            if (stack == nullptr) {
                const std::string member = binding.mName.substr(binding.mName.rfind(':') + 1);
                return api->throwInvalidItemStack(bindingAction(binding.mKind), member, item->mStackTypeId);
            }
            std::shared_ptr<ScriptItemData> placeholder = std::move(item->mItem);
            item->mItem = std::move(stack);
            JSValue result = binding.mMagicFunction != nullptr
                                     ? binding.mMagicFunction(ctx, thisVal, argc, argv, binding.mMagic)
                                     : binding.mFunction(ctx, thisVal, argc, argv);
            item->mItem = std::move(placeholder);
            return result;
        }

        if (binding.mMagicFunction != nullptr)
            return binding.mMagicFunction(ctx, thisVal, argc, argv, binding.mMagic);
        return binding.mFunction(ctx, thisVal, argc, argv);
    }

    bool isPlayerItemSignal(const std::string &key) {
        return key == "after.playerInventoryItemChange" || key == "after.playerCursorItemGrab"
               || key == "after.playerCursorItemRelease";
    }

    JSValue signalSubscribe(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const ScriptSignalRef *signal = api->native<ScriptSignalRef>(thisVal);
        if (signal == nullptr || argc < 1 || !JS_IsFunction(ctx, argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        JSValue result = api->addSubscriber(signal->mKey, argv[0], argc >= 2 ? argv[1] : JS_UNDEFINED);
        if (!JS_IsException(result) && isPlayerItemSignal(signal->mKey))
            api->host().getScriptEngine().trackPlayerItems();
        return result;
    }

    JSValue signalUnsubscribe(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const ScriptSignalRef *signal = api->native<ScriptSignalRef>(thisVal);
        if (signal != nullptr && argc >= 1) {
            api->removeSubscriber(signal->mKey, argv[0]);
            if (isPlayerItemSignal(signal->mKey))
                api->host().getScriptEngine().trackPlayerItems();
        }
        return JS_UNDEFINED;
    }

    JSValue registryRegister(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        const ScriptRegistryRef *registry = api->native<ScriptRegistryRef>(thisVal);
        if (registry == nullptr || argc < 2 || !JS_IsString(argv[0]) || !JS_IsObject(argv[1]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return api->registerCustomComponent(registry->mBlocks, toString(ctx, argv[0]), argv[1]);
    }

    JSValue triggerConstructor(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 1 || !JS_IsString(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        auto ref = std::make_unique<ScriptNamedRef>();
        ref->mName = toString(ctx, argv[0]);
        return ScriptApi::fromContext(ctx)->makeInstance("Trigger", std::move(ref));
    }

    JSValue triggerGetEventName(JSContext *ctx, JSValueConst thisVal, int, JSValueConst *) {
        const ScriptNamedRef *ref = ScriptApi::fromContext(ctx)->native<ScriptNamedRef>(thisVal);
        return ref == nullptr ? JS_UNDEFINED : string(ctx, ref->mName);
    }

    JSValue triggerSetEventName(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv) {
        ScriptNamedRef *ref = ScriptApi::fromContext(ctx)->native<ScriptNamedRef>(thisVal);
        if (ref == nullptr || argc < 1 || !JS_IsString(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        ref->mName = toString(ctx, argv[0]);
        return JS_UNDEFINED;
    }

    JSValue registryRegisterDimension(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 1 || !JS_IsString(argv[0]))
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return ScriptApi::fromContext(ctx)->registerCustomDimension(toString(ctx, argv[0]));
    }

    JSValue paletteBlockNames(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        JSValue names = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::string &name: BlockPaletteRegistry::getInstance().getBlockNames())
            JS_SetPropertyUint32(ctx, names, index++, string(ctx, name));
        for (const CustomBlockDefinition &block: CustomContentRegistry::getInstance().getBlocks())
            JS_SetPropertyUint32(ctx, names, index++, string(ctx, block.mIdentifier));
        return names;
    }

    JSValue palettePermutations(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc < 1)
            return JS_UNDEFINED;

        const std::string identifier = toString(ctx, argv[0]);
        const std::vector<Tag> *palette = BlockPaletteRegistry::getInstance().getPermutations(identifier);
        const CustomBlockDefinition *custom = palette == nullptr
                                                      ? CustomContentRegistry::getInstance().findBlock(identifier)
                                                      : nullptr;
        if (palette == nullptr && custom == nullptr)
            return JS_UNDEFINED;

        const std::vector<Tag> permutations = palette != nullptr ? *palette
                                                                 : CustomContentRegistry::permutationsOf(*custom);
        JSValue list = JS_NewArray(ctx);
        uint32_t index = 0;
        // the one a script gets without giving states comes first
        const BlockState first = ScriptApi::defaultBlockState(identifier);
        JS_SetPropertyUint32(ctx, list, index++, statesToJs(ctx, first.mStates));
        for (const Tag &states: permutations) {
            if (!(states == first.mStates))
                JS_SetPropertyUint32(ctx, list, index++, statesToJs(ctx, states));
        }
        return list;
    }

    JSValue itemTypeNames(JSContext *ctx, JSValueConst, int, JSValueConst *) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        JSValue names = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const std::shared_ptr<ItemDefinition> &definition: api->host().getItemDefinitions().getAll())
            if (!ScriptVanillaBlocks::isHiddenItem(definition->getIdentifier()))
                JS_SetPropertyUint32(ctx, names, index++, string(ctx, definition->getIdentifier()));
        return names;
    }

    JSValue currentItemType(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        return argc < 1 ? JS_UNDEFINED : string(ctx, ScriptVanillaBlocks::itemTypeOf(toString(ctx, argv[0])));
    }

    JSValue currentBlockType(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        return argc < 1 ? JS_UNDEFINED : string(ctx, ScriptVanillaBlocks::blockTypeOf(toString(ctx, argv[0])));
    }

    JSValue uiShowForm(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 2)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return api->showForm(argv[0], toString(ctx, argv[1]));
    }

    JSValue uiCloseAllForms(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc >= 1)
            api->closeAllForms(argv[0]);
        return JS_UNDEFINED;
    }

    JSValue uiShowScreen(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 7)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return api->showScreen(argv[0], toString(ctx, argv[1]), toString(ctx, argv[2]), argv[3], argv[4], argv[5],
                               argv[6]);
    }

    JSValue uiUpdateScreen(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        int32_t formId = 0;
        if (argc < 4 || JS_ToInt32(ctx, &formId, argv[1]) != 0)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return api->updateScreen(argv[0], formId, argv[2], argv[3]);
    }

    JSValue uiCloseScreen(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        int32_t formId = 0;
        if (argc >= 2 && JS_ToInt32(ctx, &formId, argv[1]) == 0)
            api->closeScreen(argv[0], formId);
        return JS_UNDEFINED;
    }

    JSValue uiReportObservableError(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        if (argc != 0) {
            JS_Throw(ctx, JS_DupValue(ctx, argv[0]));
            ScriptApi::fromContext(ctx)->logPendingException("Observable subscriber");
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        return JS_UNDEFINED;
    }

    JSValue uiHas(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        return JS_NewBool(ctx, argc >= 1 && api->uiSurface().has(toString(ctx, argv[0])));
    }

    // a bootstrap class carries every version's methods: drop the ones this module version lacks
    void pruneMembers(JSContext *ctx, JSValueConst cls, const std::string &name, const ScriptSurface &surface) {
        JSValue prototype = JS_GetPropertyStr(ctx, cls, "prototype");
        JSPropertyEnum *members = nullptr;
        uint32_t count = 0;
        if (JS_IsObject(prototype)
            && JS_GetOwnPropertyNames(ctx, &members, &count, prototype, JS_GPN_STRING_MASK) == 0) {
            for (uint32_t index = 0; index < count; ++index) {
                const char *member = JS_AtomToCString(ctx, members[index].atom);
                if (member != nullptr && std::strcmp(member, "constructor") != 0 && !surface.has(name + "." + member))
                    JS_DeleteProperty(ctx, prototype, members[index].atom, 0);
                if (member != nullptr)
                    JS_FreeCString(ctx, member);
            }
            JS_FreePropertyEnum(ctx, members, count);
        }
        JS_FreeValue(ctx, prototype);
    }

    JSValue uiFilterText(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 2)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        return api->filterText(argv[0], toString(ctx, argv[1]));
    }

    JSValue graphicsIsBiome(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        return JS_NewBool(ctx, argc >= 1 && JS_IsObject(argv[0]) && api->native<ScriptNamedRef>(argv[0]) != nullptr);
    }

    float floatAt(JSContext *ctx, JSValueConst array, uint32_t index) {
        JSValue value = JS_GetPropertyUint32(ctx, array, index);
        double number = 0.0;
        JS_ToFloat64(ctx, &number, value);
        JS_FreeValue(ctx, value);
        return (float) number;
    }

    // (biome, player | undefined, parameter, reset, mode, data): mode 0 keyframes [[time, [x, y, z]]...],
    // 1 a float, 2 a vector; a player override goes to that player only, a biome one to everyone
    JSValue graphicsSend(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (argc < 6)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");
        const ScriptNamedRef *biome = api->native<ScriptNamedRef>(argv[0]);
        int32_t parameter = 0, mode = 0;
        if (biome == nullptr || JS_ToInt32(ctx, &parameter, argv[2]) != 0 || JS_ToInt32(ctx, &mode, argv[4]) != 0)
            return JS_ThrowTypeError(ctx, "Native type conversion failed.");

        GraphicsOverrideParameterPacket packet;
        packet.mBiomeIdentifier = biome->mName;
        packet.mParameterType = (GraphicsOverrideParameterType) parameter;
        packet.mReset = JS_ToBool(ctx, argv[3]) == 1;
        ServerPlayer *target = nullptr;
        if (!JS_IsUndefined(argv[1])) {
            target = api->resolvePlayer(argv[1]);
            if (target == nullptr)
                return JS_UNDEFINED;
            packet.mHasPlayerIdentifier = true;
            packet.mPlayerIdentifier = target->getName();
        }
        if (!packet.mReset && mode == 1) {
            packet.mHasFloatValue = true;
            packet.mFloatValue = floatAt(ctx, argv[5], 0);
        } else if (!packet.mReset && mode == 2) {
            packet.mHasVec3Value = true;
            packet.mVec3Value = Vector3f(floatAt(ctx, argv[5], 0), floatAt(ctx, argv[5], 1), floatAt(ctx, argv[5], 2));
        } else if (!packet.mReset) {
            JSValue length = JS_GetPropertyStr(ctx, argv[5], "length");
            uint32_t count = 0;
            JS_ToUint32(ctx, &count, length);
            JS_FreeValue(ctx, length);
            for (uint32_t index = 0; index < count; ++index) {
                JSValue frame = JS_GetPropertyUint32(ctx, argv[5], index);
                JSValue value = JS_GetPropertyUint32(ctx, frame, 1);
                GraphicsOverrideValueEntry entry;
                entry.mKey = floatAt(ctx, frame, 0);
                entry.mValue = Vector3f(floatAt(ctx, value, 0), floatAt(ctx, value, 1), floatAt(ctx, value, 2));
                packet.mValues.push_back(entry);
                JS_FreeValue(ctx, value);
                JS_FreeValue(ctx, frame);
            }
        }

        api->host().getScriptEngine().setGraphicsOverride(packet, target);
        return JS_UNDEFINED;
    }

    // true for a player still on the server: DDUI constructors and show() throw for any other
    JSValue uiIsPlayer(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        return JS_NewBool(ctx, argc >= 1 && api->resolvePlayer(argv[0]) != nullptr);
    }

    JSValue runBootstrap(JSContext *ctx, const std::string &pack, const char *source, const char *name,
                         JSValue argument) {
        JSValue factory = JS_Eval(ctx, source, std::strlen(source), name, JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(factory)) {
            logException(ctx, pack, name);
            JS_FreeValue(ctx, argument);
            return JS_UNDEFINED;
        }

        JSValue result = JS_Call(ctx, factory, JS_UNDEFINED, 1, &argument);
        JS_FreeValue(ctx, factory);
        JS_FreeValue(ctx, argument);
        if (JS_IsException(result)) {
            logException(ctx, pack, name);
            return JS_UNDEFINED;
        }
        return result;
    }

    // whether the pack's server version declares a name: bootstraps drop the members it lacks
    JSValue surfaceHas(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        return JS_NewBool(ctx, argc >= 1 && ScriptApi::fromContext(ctx)->surface().has(toString(ctx, argv[0])));
    }

    void addFunction(JSContext *ctx, JSValue object, const char *name, JSCFunction *function, int length) {
        JS_SetPropertyStr(ctx, object, name, JS_NewCFunction(ctx, function, name, length));
    }

    int moduleInit(JSContext *ctx, JSModuleDef *module);

    const char *const SERVER_ENUMS[] = {"DisplaySlotId",
                                        "ObjectiveSortOrder",
                                        "ScoreboardIdentityType",
                                        "EntityDamageCause",
                                        "EntityInitializationCause",
                                        "EntityHealCause",
                                        "EntitySwingSource",
                                        "InputButton",
                                        "ButtonState",
                                        "InputMode",
                                        "CommandPermissionLevel",
                                        "PlayerPermissionLevel",
                                        "TickingAreaErrorReason",
                                        "PaletteColor",
                                        "EquipmentSlot",
                                        "GameMode",
                                        "InputPermissionCategory",
                                        "Direction",
                                        "PlayerInventoryType",
                                        "PlayerDimensionChangeSource",
                                        "EntityComponentTypes",
                                        "ItemComponentTypes",
                                        "BlockComponentTypes",
                                        "Difficulty",
                                        "TimeOfDay",
                                        "MoonPhase",
                                        "HudElement",
                                        "HudVisibility",
                                        "EasingType",
                                        "CameraShakeType",
                                        "EntityAttachPoint",
                                        "WaypointTexture",
                                        "VirtualContainerCloseReason",
                                        "VirtualContainerOpenErrorReason",
                                        "LocatorBarErrorReason",
                                        "WeatherType",
                                        "ScriptEventSource",
                                        "GameRule",
                                        "MemoryTier",
                                        "HeldItemOption",
                                        "LiquidSettings",
                                        "PlayerSplitScreenSlot",
                                        "PlatformType",
                                        "GraphicsMode",
                                        "ControlScheme",
                                        "AimAssistTargetMode",
                                        "CustomComponentNameErrorReason",
                                        "NamespaceNameErrorReason",
                                        "EnchantmentSlot",
                                        "ItemLockMode",
                                        "BookErrorReason",
                                        "ContainerRulesErrorReason",
                                        "CustomCommandErrorReason",
                                        "CustomCommandParamType",
                                        "CustomCommandSource",
                                        "CustomCommandStatus",
                                        "BlockPistonState",
                                        "BlockVolumeIntersection",
                                        "FluidType",
                                        "LiquidType",
                                        "SignSide",
                                        "StructureAnimationMode",
                                        "StructureMirrorAxis",
                                        "StructureRotation",
                                        "StructureSaveMode",
                                        "DyeColor",
                                        "TintMethod",
                                        "ItemFrameRotation",
                                        "MovementType",
                                        "StickyType",
                                        "CloneMode",
                                        "PlayerWaypointsMode",
                                        "PoiBlockOccupancyFilter",
                                        "WatchdogTerminateReason"};

    const char *const CUSTOM_COMPONENT_CLASSES[] = {"CustomComponentParameters",
                                                    "BlockComponentBlockBreakEvent",
                                                    "BlockComponentBlockStateChangeEvent",
                                                    "BlockComponentEntityEvent",
                                                    "BlockComponentEntityFallOnEvent",
                                                    "BlockComponentNamedTickEvent",
                                                    "BlockComponentNeighborChangedAfterEvent",
                                                    "BlockComponentOnPlaceEvent",
                                                    "BlockComponentPlayerBreakEvent",
                                                    "BlockComponentPlayerDestroyEvent",
                                                    "BlockComponentPlayerInteractEvent",
                                                    "BlockComponentPlayerPlaceBeforeEvent",
                                                    "BlockComponentRandomTickEvent",
                                                    "BlockComponentRedstoneUpdateEvent",
                                                    "BlockComponentStepOffEvent",
                                                    "BlockComponentStepOnEvent",
                                                    "BlockComponentTickEvent",
                                                    "ItemComponentBeforeDurabilityDamageEvent",
                                                    "ItemComponentCompleteUseEvent",
                                                    "ItemComponentConsumeEvent",
                                                    "ItemComponentHitEntityEvent",
                                                    "ItemComponentMineBlockEvent",
                                                    "ItemComponentReleaseUseEvent",
                                                    "ItemComponentUseEvent",
                                                    "ItemComponentUseOnEvent"};

    const char *const COMPONENT_IDS[][2] = {
            {"ItemDurabilityComponent", "minecraft:durability"},
            {"ItemEnchantableComponent", "minecraft:enchantable"},
            {"ItemCooldownComponent", "minecraft:cooldown"},
            {"ItemBookComponent", "minecraft:book"},
            {"ItemCompostableComponent", "minecraft:compostable"},
            {"ItemDyeableComponent", "minecraft:dyeable"},
            {"ItemFoodComponent", "minecraft:food"},
            {"ItemInventoryComponent", "minecraft:inventory"},
            {"ItemPotionComponent", "minecraft:potion"},
            {"ItemBlockDynamicPropertiesComponent", "minecraft:block_dynamic_properties"},
            {"ItemBlockEntityStorageComponent", "minecraft:block_entity_storage"},
            {"EntityInventoryComponent", "minecraft:inventory"},
            {"EntityEquippableComponent", "minecraft:equippable"},
            {"EntityEnderInventoryComponent", "minecraft:ender_inventory"},
            {"PlayerCursorInventoryComponent", "minecraft:cursor_inventory"},
    };

    bool isNumber(const std::string &text) {
        if (text.empty())
            return false;
        for (const char character: text) {
            if (character < '0' || character > '9')
                return false;
        }
        return true;
    }

    ScriptModuleVersion moduleOrDefault(const ScriptModuleSet &modules, const char *name) {
        const ScriptModuleVersion *found = modules.find(name);
        if (found != nullptr)
            return *found;

        // every server version depends on common ^1.x: an unpinned common is the newest 1.x of 1.26.70, 1.3
        ScriptModuleVersion fallback;
        if (std::strcmp(name, "@minecraft/common") == 0) {
            fallback.mTrack = ScriptApiTrack::Stable1;
            fallback.mMinor = 3;
            return fallback;
        }

        // ui follows the server's major when a pack does not pin it
        const ScriptModuleVersion *server = modules.find("@minecraft/server");
        if (server != nullptr)
            fallback.mTrack = server->mTrack;
        fallback.mMinor = 0;
        return fallback;
    }
}

ScriptApi::ScriptApi(JSContext *context, ServerNetworkHandler &host, PlayerHandleRegistry &players,
                     JSClassID nativeClassId, std::string packName, std::string packRoot, ScriptModuleSet modules)
        : mContext(context), mHost(host), mNativeClassId(nativeClassId), mPackName(std::move(packName)),
          mPackRoot(std::move(packRoot)), mModules(std::move(modules)),
          mTrack(moduleOrDefault(mModules, "@minecraft/server").mTrack),
          mSurface("@minecraft/server", moduleOrDefault(mModules, "@minecraft/server")),
          mUiSurface("@minecraft/server-ui", moduleOrDefault(mModules, "@minecraft/server-ui")),
          mCommonSurface("@minecraft/common", moduleOrDefault(mModules, "@minecraft/common")),
          mGraphicsSurface("@minecraft/server-graphics", moduleOrDefault(mModules, "@minecraft/server-graphics")),
          mAdminSurface("@minecraft/server-admin", moduleOrDefault(mModules, "@minecraft/server-admin")),
          mNetSurface("@minecraft/server-net", moduleOrDefault(mModules, "@minecraft/server-net")),
          mDebugSurface("@minecraft/debug-utilities", moduleOrDefault(mModules, "@minecraft/debug-utilities")),
          mDiagnosticsSurface("@minecraft/diagnostics", moduleOrDefault(mModules, "@minecraft/diagnostics")),
          mGameTestSurface("@minecraft/server-gametest", moduleOrDefault(mModules, "@minecraft/server-gametest")),
          mScheduler(context), mPlayers(players) {
    JS_SetContextOpaque(mContext, this);
}

ScriptApi::~ScriptApi() {
    for (const auto &entry: mUnfixedObjects)
        JS_FreeValue(mContext, entry.second);
    JS_FreeValue(mContext, mSealObject);
    JS_FreeValue(mContext, mFixConstants);
    mScheduler.clearAll();
    unregisterCustomCommands();
    mTickJobs.clear();
    JS_FreeValue(mContext, mDebugTick);

    mSubscribers.clear();
    for (auto &entry: mBlockComponents)
        JS_FreeValue(mContext, entry.second);
    for (auto &entry: mItemComponents)
        JS_FreeValue(mContext, entry.second);
    for (auto &entry: mFormResolvers)
        JS_FreeValue(mContext, entry.second);
    for (PendingTickingArea &pending: mPendingTickingAreas) {
        JS_FreeValue(mContext, pending.mResolve);
        JS_FreeValue(mContext, pending.mReject);
    }
    for (PendingFilteredText &pending: mPendingFilteredTexts) {
        JS_FreeValue(mContext, pending.mResolve);
        JS_FreeValue(mContext, pending.mValue);
    }
    for (auto &entry: mActorObjects)
        JS_FreeValue(mContext, entry.second);
    for (auto &entry: mPlayerObjects)
        JS_FreeValue(mContext, entry.second);
    for (auto &entry: mDimensionObjects)
        JS_FreeValue(mContext, entry.second);
    for (auto &bar: mLocatorBars) {
        for (LocatorEntry &entry: bar.second)
            JS_FreeValue(mContext, entry.mObject);
    }
    for (auto &entry: mClockObjects)
        JS_FreeValue(mContext, entry.second);
    JS_FreeValue(mContext, mAdminHooks);
    JS_FreeValue(mContext, mGameTestHooks);
    JS_FreeValue(mContext, mSimulatedPlayerPrototype);
    JS_FreeValue(mContext, mNetHooks);
    JS_FreeValue(mContext, mSecretOf);
    for (auto *exports: {&mServerExports, &mUiExports, &mCommonExports, &mGraphicsExports, &mAdminExports, &mNetExports,
                         &mDebugExports, &mGameTestExports, &mDiagnosticsExports}) {
        for (auto &entry: *exports)
            JS_FreeValue(mContext, entry.second);
    }
    for (QueuedCommand &command: mQueuedCommands)
        _freeQueuedCommand(command);
    for (auto &entry: mVirtualContainerObjects)
        JS_FreeValue(mContext, entry.second);
    JS_FreeAtom(mContext, mConstructorAtom);
    for (auto &entry: mClasses) {
        JS_FreeValue(mContext, entry.second.mConstructor);
        JS_FreeValue(mContext, entry.second.mPrototype);
    }

    for (JSValue value: {mWorld,
                         mSystem,
                         mAfterEvents,
                         mBeforeEvents,
                         mSystemAfterEvents,
                         mSystemBeforeEvents,
                         mScoreboard,
                         mTickingAreas,
                         mGameRules,
                         mSystemInfo,
                         mErrors,
                         mBlockRegistry,
                         mItemRegistry,
                         mClockRegistry,
                         mDimensionRegistry,
                         mStructureManager,
                         mListVolume,
                         mCommandRegistry,
                         mLootTableManager,
                         mSoundDefinitionRegistry,
                         mPrimitiveShapes,
                         mVirtualContainerManager})
        JS_FreeValue(mContext, value);
}

void ScriptApi::logPendingException(const std::string &where) {
    logException(mContext, mPackName, where);
}

ScriptApi *ScriptApi::fromContext(JSContext *ctx) {
    return (ScriptApi *) JS_GetContextOpaque(ctx);
}

int ScriptApi::_addBinding(Binding binding) {
    mBindings.push_back(std::move(binding));
    return (int) mBindings.size() - 1;
}

bool ScriptApi::method(JSValueConst target, const char *cls, const char *name, JSCFunction *function, int length) {
    const std::string key = std::string(cls) + "." + name;
    if (!mSurface.has(key))
        return false;

    // the definitions list statics as "static name": they live on the constructor and bind no object
    const bool isStatic = std::strncmp(name, "static ", 7) == 0;
    if (isStatic)
        name += 7;

    Binding binding;
    binding.mName = std::string(cls) + "::" + name;
    binding.mAccepts = acceptorFor(cls);
    binding.mStatic = isStatic;
    binding.mFunction = function;
    binding.mEarly = mSurface.isEarly(key);
    binding.mBlocked = mSurface.isBlocked(key);
    binding.mShape = mSurface.shapeOf(key);
    binding.mParameters = ScriptTypes::argumentsOf(mSurface, key);
    binding.mEntity = std::strcmp(cls, "Entity") == 0 || std::strcmp(cls, "Player") == 0;
    binding.mPlace = std::strcmp(cls, "Dimension") == 0 || std::strcmp(cls, "Block") == 0;
    const int index = _addBinding(binding);
    JS_SetPropertyStr(mContext, target, name,
                      JS_NewCFunctionMagic(mContext, bindingTrampoline, name, length, JS_CFUNC_generic_magic, index));
    return true;
}

bool ScriptApi::methodMagic(JSValueConst target, const char *cls, const char *name, JSCFunctionMagic *function,
                            int length, int magic) {
    const std::string key = std::string(cls) + "." + name;
    if (!mSurface.has(key))
        return false;

    Binding binding;
    binding.mName = std::string(cls) + "::" + name;
    binding.mAccepts = acceptorFor(cls);
    binding.mMagicFunction = function;
    binding.mMagic = magic;
    binding.mEarly = mSurface.isEarly(key);
    binding.mBlocked = mSurface.isBlocked(key);
    binding.mShape = mSurface.shapeOf(key);
    binding.mParameters = ScriptTypes::argumentsOf(mSurface, key);
    binding.mEntity = std::strcmp(cls, "Entity") == 0 || std::strcmp(cls, "Player") == 0;
    binding.mPlace = std::strcmp(cls, "Dimension") == 0 || std::strcmp(cls, "Block") == 0;
    const int index = _addBinding(binding);
    JS_SetPropertyStr(mContext, target, name,
                      JS_NewCFunctionMagic(mContext, bindingTrampoline, name, length, JS_CFUNC_generic_magic, index));
    return true;
}

void ScriptApi::signalMethod(JSValueConst target, const char *cls, const char *name, JSCFunction *function) {
    const std::string key = std::string(cls) + "." + name;

    Binding binding;
    binding.mName = std::string(cls) + "::" + name;
    binding.mAccepts = acceptorFor(cls);
    binding.mFunction = function;
    binding.mEarly = !mSurface.has(key) || mSurface.isEarly(key);
    binding.mBlocked = !mSurface.has(key) || mSurface.isBlocked(key);
    binding.mShape = mSurface.shapeOf(key);
    binding.mParameters = ScriptTypes::argumentsOf(mSurface, key);
    const int index = _addBinding(binding);
    JS_SetPropertyStr(mContext, target, name,
                      JS_NewCFunctionMagic(mContext, bindingTrampoline, name, 1, JS_CFUNC_generic_magic, index));
}

bool ScriptApi::property(JSValueConst target, const char *cls, const char *name, JSCFunction *getter,
                         JSCFunction *setter) {
    const std::string key = std::string(cls) + "." + name;
    if (!mSurface.has(key))
        return false;

    const bool entity = std::strcmp(cls, "Entity") == 0 || std::strcmp(cls, "Player") == 0;

    Binding read;
    read.mName = std::string(cls) + "::" + name;
    read.mKind = Binding::Kind::Getter;
    read.mAccepts = acceptorFor(cls);
    read.mFunction = getter;
    read.mEarly = mSurface.isEarly(key);
    read.mEntity = entity;
    read.mPlace = std::strcmp(cls, "Dimension") == 0 || std::strcmp(cls, "Block") == 0;
    JSValue getterValue = JS_NewCFunctionMagic(mContext, bindingTrampoline, name, 0, JS_CFUNC_generic_magic,
                                               _addBinding(read));

    JSValue setterValue = JS_UNDEFINED;
    if (setter != nullptr) {
        Binding write = read;
        write.mKind = Binding::Kind::Setter;
        write.mFunction = setter;
        write.mEarly = false;
        write.mBlocked = mSurface.isBlocked(key);
        write.mParameters = ScriptTypes::setterOf(mSurface, key);
        setterValue = JS_NewCFunctionMagic(mContext, bindingTrampoline, name, 1, JS_CFUNC_generic_magic,
                                           _addBinding(write));
    }

    JSAtom atom = JS_NewAtom(mContext, name);
    JS_DefinePropertyGetSet(mContext, target, atom, getterValue, setterValue,
                            JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(mContext, atom);
    return true;
}

bool ScriptApi::propertyMagic(JSValueConst target, const char *cls, const char *name, JSCFunctionMagic *getter,
                              int magic, JSCFunctionMagic *setter) {
    const std::string key = std::string(cls) + "." + name;
    if (!mSurface.has(key))
        return false;

    Binding read;
    read.mName = std::string(cls) + "::" + name;
    read.mKind = Binding::Kind::Getter;
    read.mAccepts = acceptorFor(cls);
    read.mMagicFunction = getter;
    read.mMagic = magic;
    read.mEarly = mSurface.isEarly(key);
    read.mEntity = std::strcmp(cls, "Entity") == 0 || std::strcmp(cls, "Player") == 0;
    JSValue getterValue = JS_NewCFunctionMagic(mContext, bindingTrampoline, name, 0, JS_CFUNC_generic_magic,
                                               _addBinding(read));

    JSValue setterValue = JS_UNDEFINED;
    if (setter != nullptr) {
        Binding write = read;
        write.mKind = Binding::Kind::Setter;
        write.mMagicFunction = setter;
        write.mEarly = false;
        write.mBlocked = mSurface.isBlocked(key);
        write.mParameters = ScriptTypes::setterOf(mSurface, key);
        setterValue = JS_NewCFunctionMagic(mContext, bindingTrampoline, name, 1, JS_CFUNC_generic_magic,
                                           _addBinding(write));
    }

    JSAtom atom = JS_NewAtom(mContext, name);
    JS_DefinePropertyGetSet(mContext, target, atom, getterValue, setterValue,
                            JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(mContext, atom);
    return true;
}

JSValue ScriptApi::defineClass(const std::string &name, JSCFunction *constructor, int length) {
    const auto existing = mClasses.find(name);
    if (existing != mClasses.end())
        return existing->second.mPrototype;

    JSValue parentPrototype = JS_UNDEFINED;
    JSValue parentConstructor = JS_UNDEFINED;
    const char *parent = ScriptSurface::findParent(name);
    if (parent != nullptr && mSurface.has(parent)) {
        parentPrototype = defineClass(parent);
        parentConstructor = constructorOf(parent);
    }

    Binding binding;
    binding.mName = name + "::constructor";
    binding.mKind = Binding::Kind::Constructor;
    binding.mFunction = mSurface.has(name + ".constructor") ? constructor : nullptr;
    binding.mEarly = mSurface.isEarly(name + ".constructor");
    binding.mBlocked = mSurface.isBlocked(name + ".constructor");
    binding.mShape = mSurface.shapeOf(name + ".constructor");
    binding.mParameters = ScriptTypes::argumentsOf(mSurface, name + ".constructor");
    const int index = _addBinding(binding);

    ScriptClass created;
    created.mConstructor = JS_NewCFunctionMagic(mContext, bindingTrampoline, name.c_str(), length,
                                                JS_CFUNC_constructor_or_func_magic, index);
    created.mPrototype = JS_IsUndefined(parentPrototype) ? JS_NewObject(mContext)
                                                         : JS_NewObjectProto(mContext, parentPrototype);
    JS_SetConstructor(mContext, created.mConstructor, created.mPrototype);
    if (!JS_IsUndefined(parentConstructor))
        JS_SetPrototype(mContext, created.mConstructor, parentConstructor);

    mClasses[name] = created;
    if (mSurface.has(name))
        mServerExports.emplace_back(name, JS_DupValue(mContext, created.mConstructor));
    return created.mPrototype;
}

JSValue ScriptApi::prototypeOf(const std::string &className) const {
    const auto it = mClasses.find(className);
    return it == mClasses.end() ? JS_UNDEFINED : it->second.mPrototype;
}

JSValue ScriptApi::constructorOf(const std::string &className) const {
    const auto it = mClasses.find(className);
    return it == mClasses.end() ? JS_UNDEFINED : it->second.mConstructor;
}

// the values the game reads once and keeps in the object: an entity's id is still there once the entity is gone
void ScriptApi::_fixConstants(const std::string &className, JSValueConst object) {
    if (JS_IsUndefined(mFixConstants)) {
        mUnfixedObjects.emplace_back(className, JS_DupValue(mContext, object));
        return;
    }
    if (!mConstantClasses.contains(className))
        return;

    const ScriptPrivilege previous = mPrivilege;
    mPrivilege = ScriptPrivilege::Normal;
    mFixingConstants = true;
    JSValue result = JS_Call(mContext, mFixConstants, JS_UNDEFINED, 1, &object);
    mFixingConstants = false;
    mPrivilege = previous;
    if (JS_IsException(result))
        logException(mContext, mPackName, className);
    JS_FreeValue(mContext, result);
}

JSValue ScriptApi::makeInstance(const std::string &className, std::unique_ptr<ScriptNative> data) {
    JSValue prototype = prototypeOf(className);
    if (JS_IsUndefined(prototype))
        prototype = defineClass(className);

    JSValue object = JS_NewObjectProtoClass(mContext, prototype, mNativeClassId);
    data->mHandleCounts = mHandleCounts;
    data->mHandleCount = &(*mHandleCounts)[className];
    ++*data->mHandleCount;
    // the finalizer of the class frees it with the object
    JS_SetOpaque(object, data.release());
    _fixConstants(className, object);
    return object;
}

JSValue ScriptApi::makeEvent(const std::string &signalKey) {
    const ScriptSignalEntry *signal = ScriptSurface::findSignal(signalKey);
    if (signal == nullptr || signal->mEventClass[0] == '\0')
        return JS_NewObject(mContext);

    return _draftOf(prototypeOf(signal->mEventClass));
}

// an event is filled as a plain object: the accessors of its class would refuse the values. _seal() then gives it its
// class
JSValue ScriptApi::_draftOf(JSValueConst prototype) {
    JSValue draft = JS_NewObject(mContext);
    if (!JS_IsUndefined(prototype))
        JS_DefinePropertyValueStr(mContext, draft, DRAFT_CLASS, JS_DupValue(mContext, prototype),
                                  JS_PROP_CONFIGURABLE);
    return draft;
}

void ScriptApi::_seal(JSValueConst draft) {
    JSValue prototype = JS_GetPropertyStr(mContext, draft, DRAFT_CLASS);
    if (!JS_IsObject(prototype)) {
        JS_FreeValue(mContext, prototype);
        _sealValues(draft);
        return;
    }
    JSAtom mark = JS_NewAtom(mContext, DRAFT_CLASS);
    JS_DeleteProperty(mContext, draft, mark, 0);
    JS_FreeAtom(mContext, mark);
    JS_SetPrototype(mContext, draft, prototype);
    JS_FreeValue(mContext, prototype);
    _sealValues(draft);
}

// moves the values the server put in an object behind the accessors of its class
void ScriptApi::_sealValues(JSValueConst object) {
    if (!JS_IsFunction(mContext, mSealObject))
        return;
    JSValue result = JS_Call(mContext, mSealObject, JS_UNDEFINED, 1, &object);
    if (JS_IsException(result))
        logException(mContext, mPackName, "event object");
    JS_FreeValue(mContext, result);
}

void ScriptApi::_listPrototypes() {
    mConstructorAtom = JS_NewAtom(mContext, "constructor");
    const auto add = [this](const std::string &name, JSValueConst prototype) {
        if (!JS_IsObject(prototype))
            return;
        void *address = JS_VALUE_GET_PTR(prototype);
        mPrototypeOfClass.emplace(name, address);
        mPrototypes.insert(address);
    };
    for (const auto &[name, created]: mClasses)
        add(name, created.mPrototype);
    for (const auto *exports: {&mServerExports, &mUiExports, &mCommonExports, &mGraphicsExports, &mAdminExports,
                               &mNetExports, &mDebugExports, &mGameTestExports, &mDiagnosticsExports}) {
        for (const auto &[name, exported]: *exports) {
            if (!JS_IsFunction(mContext, exported))
                continue;
            JSValue prototype = JS_GetPropertyStr(mContext, exported, "prototype");
            add(name, prototype);
            JS_FreeValue(mContext, prototype);
        }
    }
}

bool ScriptApi::isOfficialPrototype(JSValueConst value) {
    if (mPrototypes.empty())
        _listPrototypes();
    return JS_IsObject(value) && mPrototypes.count(JS_VALUE_GET_PTR(value)) != 0;
}

bool ScriptApi::isOfficialInstance(JSValueConst value) {
    return isOfficialInstance(value, "");
}

bool ScriptApi::isOfficialInstance(JSValueConst value, const std::string &className) {
    if (!JS_IsObject(value) || isOfficialPrototype(value))
        return false;
    void *wanted = nullptr;
    if (!className.empty()) {
        const auto found = mPrototypeOfClass.find(className);
        if (found == mPrototypeOfClass.end())
            return true;
        wanted = found->second;
    }
    JSValue prototype = JS_GetPrototype(mContext, value);
    bool is = false;
    while (JS_IsObject(prototype) && !is) {
        void *address = JS_VALUE_GET_PTR(prototype);
        is = wanted == nullptr ? mPrototypes.count(address) != 0 : address == wanted;
        // an object made from an instance is not one
        JSValue next = is || mPrototypes.count(address) != 0 || JS_GetOwnProperty(mContext, nullptr, prototype, mConstructorAtom) > 0
                               ? JS_GetPrototype(mContext, prototype)
                               : JS_NULL;
        JS_FreeValue(mContext, prototype);
        prototype = next;
    }
    JS_FreeValue(mContext, prototype);
    return is;
}

JSValue ScriptApi::throwError(const std::string &errorClass, const std::string &message, JSValue fields) {
    JSValue make = JS_GetPropertyStr(mContext, mErrors, "make");
    JSValue args[3] = {string(mContext, errorClass), string(mContext, message), fields};
    JSValue error = JS_Call(mContext, make, JS_UNDEFINED, 3, args);
    for (JSValue arg: args)
        JS_FreeValue(mContext, arg);
    JS_FreeValue(mContext, make);
    if (JS_IsException(error))
        return JS_EXCEPTION;
    return JS_Throw(mContext, error);
}

JSValue ScriptApi::throwOutOfWorld(const Vector3f &position) {
    return _throwLocation("LocationOutOfWorldBoundariesError", position, "outside of the world boundaries.");
}

JSValue ScriptApi::throwOutOfWorld(const Vector3i &position) {
    return throwOutOfWorld(Vector3f((float) position.x, (float) position.y, (float) position.z));
}

JSValue ScriptApi::throwUnloadedChunk(const Vector3f &position) {
    return _throwLocation("LocationInUnloadedChunkError", position,
                          "not in a chunk currently loaded and ticking.");
}

JSValue ScriptApi::throwUnloadedChunk(const Vector3i &position) {
    return throwUnloadedChunk(Vector3f((float) position.x, (float) position.y, (float) position.z));
}

JSValue ScriptApi::_throwLocation(const char *errorClass, const Vector3f &position, const char *where) {
    char message[256];
    std::snprintf(message, sizeof message, "Trying to access location (%.1f, %.1f, %.1f) which is %s",
                  (double) position.x, (double) position.y, (double) position.z, where);
    return throwError(errorClass, message);
}

JSValue ScriptApi::throwInvalidEntity(const char *action, const std::string &member, const ScriptEntityRef &entity) {
    const std::string message = std::string("Failed to ") + action + " '" + member
                                + "' due to Entity being invalid (has the Entity been removed?).";
    JSValue make = JS_GetPropertyStr(mContext, mErrors, "make");
    JSValue fields = JS_NewObject(mContext);
    JS_SetPropertyStr(mContext, fields, "id", string(mContext, entity.mEntityId));
    JS_SetPropertyStr(mContext, fields, "type", string(mContext, entity.mTypeId));
    JSValue args[3] = {string(mContext, "InvalidEntityError"), string(mContext, message), fields};
    JSValue error = JS_Call(mContext, make, JS_UNDEFINED, 3, args);
    for (JSValue arg: args)
        JS_FreeValue(mContext, arg);
    JS_FreeValue(mContext, make);
    if (JS_IsException(error))
        return JS_EXCEPTION;
    return JS_Throw(mContext, error);
}

JSValue ScriptApi::throwInvalidItemStack(const char *action, const std::string &member, const std::string &typeId) {
    const std::string message = std::string("Failed to ") + action + " '" + member
                                + "' due to the ItemStack being invalid (has the ItemStack been removed?).";
    JSValue itemType = JS_UNDEFINED;
    for (const auto &entry: mServerExports) {
        if (entry.first != "ItemTypes")
            continue;
        JSValue get = JS_GetPropertyStr(mContext, entry.second, "get");
        JSValue id = string(mContext, typeId);
        itemType = JS_Call(mContext, get, entry.second, 1, &id);
        JS_FreeValue(mContext, id);
        JS_FreeValue(mContext, get);
        if (JS_IsException(itemType))
            return JS_EXCEPTION;
        break;
    }
    JSValue fields = JS_NewObject(mContext);
    JS_SetPropertyStr(mContext, fields, "itemType", itemType);
    return throwError("InvalidItemStackError", message, fields);
}

ServerPlayer *ScriptApi::resolvePlayerByHandle(uint32_t handle) {
    const NetworkIdentifier *id = mPlayers.lookup(handle);
    if (id == nullptr)
        return nullptr;

    std::unordered_map<NetworkIdentifier, ServerPlayer, NetworkIdentifier::Hasher> &players = mHost.getPlayers();
    auto it = players.find(*id);
    return it == players.end() ? nullptr : &it->second;
}

ServerPlayer *ScriptApi::resolvePlayer(JSValueConst value) {
    const ScriptEntityRef *ref = native<ScriptEntityRef>(value);
    if (ref == nullptr || ref->mKind != ScriptEntityRef::Kind::Player)
        return nullptr;
    return resolvePlayerByHandle((uint32_t) ref->mId);
}

ServerActor *ScriptApi::resolveActor(JSValueConst value) {
    const ScriptEntityRef *ref = native<ScriptEntityRef>(value);
    if (ref == nullptr || ref->mKind != ScriptEntityRef::Kind::Actor)
        return nullptr;
    ServerActor *actor = mHost.getActorByRuntimeId((uint64_t) ref->mId);
    return actor == nullptr || actor->isRemoved() ? nullptr : actor;
}

Actor *ScriptApi::resolveEntity(const ScriptEntityRef &ref) {
    Actor *actor = nullptr;
    switch (ref.mKind) {
        case ScriptEntityRef::Kind::Player:
            actor = resolvePlayerByHandle((uint32_t) ref.mId);
            break;
        case ScriptEntityRef::Kind::Actor: {
            ServerActor *found = mHost.getActorByRuntimeId((uint64_t) ref.mId);
            if (found != nullptr && !found->isRemoved())
                actor = found;
            break;
        }
        case ScriptEntityRef::Kind::Item:
            actor = mHost.getItemEntityByRuntimeId((uint64_t) ref.mId);
            break;
    }
    if (actor != nullptr)
        ref.mEntityId = std::to_string(actor->getUniqueId());
    return actor;
}

Actor *ScriptApi::resolveEntity(JSValueConst value) {
    const ScriptEntityRef *ref = native<ScriptEntityRef>(value);
    return ref == nullptr ? nullptr : resolveEntity(*ref);
}

JSValue ScriptApi::makePlayer(ServerPlayer &player) {
    const uint32_t handle = mPlayers.acquire(player.getNetworkIdentifier());
    const auto cached = mPlayerObjects.find(handle);
    if (cached != mPlayerObjects.end()) {
        // the id is fixed in the object: another one, read from the player's data, needs another object
        const ScriptEntityRef *known = native<ScriptEntityRef>(cached->second);
        if (known != nullptr && known->mEntityId == std::to_string(player.getUniqueId()))
            return JS_DupValue(mContext, cached->second);
        JS_FreeValue(mContext, cached->second);
        mPlayerObjects.erase(cached);
    }

    auto ref = std::make_unique<ScriptEntityRef>();
    ref->mKind = ScriptEntityRef::Kind::Player;
    ref->mId = handle;
    ref->mEntityId = std::to_string(player.getUniqueId());
    ref->mTypeId = "minecraft:player";
    JSValue object = JS_UNDEFINED;
    if (player.isSimulated() && JS_IsObject(mSimulatedPlayerPrototype)) {
        object = JS_NewObjectProtoClass(mContext, mSimulatedPlayerPrototype, mNativeClassId);
        ref->mHandleCounts = mHandleCounts;
        ref->mHandleCount = &(*mHandleCounts)["SimulatedPlayer"];
        ++*ref->mHandleCount;
        JS_SetOpaque(object, ref.release());
        _fixConstants("Player", object);
    } else {
        object = makeInstance("Player", std::move(ref));
    }
    mPlayerObjects[handle] = JS_DupValue(mContext, object);
    return object;
}

JSValue ScriptApi::makeActor(ServerActor &actor) {
    const int64_t runtimeId = (int64_t) actor.getRuntimeId();
    const auto cached = mActorObjects.find(runtimeId);
    if (cached != mActorObjects.end())
        return JS_DupValue(mContext, cached->second);

    auto ref = std::make_unique<ScriptEntityRef>();
    ref->mKind = ScriptEntityRef::Kind::Actor;
    ref->mId = runtimeId;
    ref->mEntityId = std::to_string(actor.getUniqueId());
    ref->mTypeId = actor.getTypeId();
    JSValue object = makeInstance("Entity", std::move(ref));
    mActorObjects[runtimeId] = JS_DupValue(mContext, object);
    return object;
}

JSValue ScriptApi::makeEntity(Actor &actor) {
    ServerPlayer *player = dynamic_cast<ServerPlayer *>(&actor);
    if (player != nullptr)
        return makePlayer(*player);

    ServerActor *serverActor = dynamic_cast<ServerActor *>(&actor);
    if (serverActor != nullptr)
        return makeActor(*serverActor);

    ItemActor *item = dynamic_cast<ItemActor *>(&actor);
    if (item == nullptr)
        return JS_UNDEFINED;

    auto ref = std::make_unique<ScriptEntityRef>();
    ref->mKind = ScriptEntityRef::Kind::Item;
    ref->mId = (int64_t) item->getRuntimeId();
    ref->mEntityId = std::to_string(item->getUniqueId());
    ref->mTypeId = ItemActor::IDENTIFIER;
    return makeInstance("Entity", std::move(ref));
}

void ScriptApi::forgetEntity(uint64_t runtimeId) {
    const auto it = mActorObjects.find((int64_t) runtimeId);
    if (it == mActorObjects.end())
        return;
    JS_FreeValue(mContext, it->second);
    mActorObjects.erase(it);
}

void ScriptApi::forgetPlayer(ServerPlayer &player) {
    const uint32_t handle = mPlayers.acquire(player.getNetworkIdentifier());
    const auto bar = mLocatorBars.find(handle);
    if (bar != mLocatorBars.end()) {
        for (LocatorEntry &entry: bar->second)
            JS_FreeValue(mContext, entry.mObject);
        mLocatorBars.erase(bar);
    }
    const auto it = mPlayerObjects.find(handle);
    if (it == mPlayerObjects.end())
        return;
    JS_FreeValue(mContext, it->second);
    mPlayerObjects.erase(it);
}

Level &ScriptApi::resolveLevel(uint32_t worldId, DimensionType dimension) {
    World *world = mHost.getWorlds().find(worldId);
    return (world == nullptr ? mHost.getWorlds().getDefault() : *world).getLevel(dimension);
}

Level &ScriptApi::levelOf(JSValueConst dimension) {
    const ScriptDimensionRef *ref = native<ScriptDimensionRef>(dimension);
    if (ref == nullptr)
        return mHost.getWorlds().getDefault().getLevel(DimensionType::Overworld);
    return resolveLevel(ref->mWorldId, ref->mDimension);
}

JSValue ScriptApi::makeDimension(const Level &level) {
    const uint64_t key = ((uint64_t) level.getWorldId() << 32) | (uint32_t) level.getDimensionType();
    const auto cached = mDimensionObjects.find(key);
    if (cached != mDimensionObjects.end())
        return JS_DupValue(mContext, cached->second);

    auto ref = std::make_unique<ScriptDimensionRef>();
    ref->mWorldId = level.getWorldId();
    ref->mDimension = level.getDimensionType();
    JSValue object = makeInstance("Dimension", std::move(ref));
    mDimensionObjects[key] = JS_DupValue(mContext, object);
    return object;
}

JSValue ScriptApi::makeBlock(const Level &level, int32_t x, int32_t y, int32_t z) {
    auto ref = std::make_unique<ScriptBlockRef>();
    ref->mDimension = level.getDimensionType();
    ref->mWorldId = level.getWorldId();
    ref->mX = x;
    ref->mY = y;
    ref->mZ = z;
    return makeInstance("Block", std::move(ref));
}

JSValue ScriptApi::makeItemStack(const std::string &typeId, int32_t amount) {
    auto ref = std::make_unique<ScriptItemRef>();
    ref->mItem = std::make_shared<ScriptItemData>();
    ref->mItem->mTypeId = typeId;
    ref->mItem->mAmount = amount;
    return makeInstance("ItemStack", std::move(ref));
}

JSValue ScriptApi::makeItem(const ItemStack &item) {
    if (item.isAir() || item.mDefinition == nullptr)
        return JS_UNDEFINED;
    JSValue jsItem = makeItemStack(item.mDefinition->getIdentifier(), item.mCount);
    readItemStack(item, *native<ScriptItemRef>(jsItem)->mItem);
    return jsItem;
}

void ScriptApi::readItemStack(const ItemStack &item, ScriptItemData &data) {
    data.mTypeId = item.mDefinition == nullptr ? std::string() : item.mDefinition->getIdentifier();
    data.mAmount = item.mCount;
    data.mDamage = item.mDamage;
    data.mCanPlaceOn = item.mCanPlace;
    data.mCanDestroy = item.mCanBreak;
    data.mDynamicProperties.clear();
    data.mTag = item.mTag.isCompound() ? item.mTag : Tag::ofCompound();
    if (const Tag *dynamicProperties = data.mTag.get("DynamicProperties")) {
        deserializeDynamicProperties(*dynamicProperties, data.mDynamicProperties);
        data.mTag.remove("DynamicProperties");
    }
}

bool ScriptApi::toItemStack(const ScriptItemData &data, ItemStack &stack) {
    Item item;
    if (!StringToItemParser::getInstance().parse(data.mTypeId, item))
        return false;

    std::shared_ptr<ItemDefinition> definition = mHost.getItemDefinitions().getDefinition(item.getIdentifier());
    if (definition == nullptr)
        return false;

    stack = ItemStack();
    stack.mDefinition = definition;
    stack.mBlockDefinition = mHost.getBlockDefinitions().getDefinition(item.getIdentifier());
    stack.mCount = data.mAmount < 1 ? 1 : data.mAmount;
    stack.mDamage = data.mDamage;
    stack.mCanPlace = data.mCanPlaceOn;
    stack.mCanBreak = data.mCanDestroy;
    Tag tag = data.mTag.isCompound() ? data.mTag : Tag::ofCompound();
    if (!data.mDynamicProperties.empty())
        tag.put("DynamicProperties", serializeDynamicProperties(data.mDynamicProperties));
    if (!tag.getKeys().empty())
        stack.mTag = std::move(tag);
    return true;
}

void ScriptApi::clampToStackSize(ItemStack &stack) {
    if (!stack.isAir())
        stack.mCount = std::min<int>(stack.mCount, PlayerInventory::getMaxStackSize(stack));
}

bool ScriptApi::giveItem(ServerPlayer &player, const std::string &typeId, int32_t amount) {
    ScriptItemData data;
    data.mTypeId = typeId;
    data.mAmount = amount;
    ItemStack stack;
    if (!toItemStack(data, stack))
        return false;

    std::vector<int> touchedSlots;
    const int remaining = player.getInventory().addItemPartial(stack, touchedSlots);
    for (const int slot: touchedSlots)
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);

    return remaining < stack.mCount;
}

bool ScriptApi::setBlockType(Level &level, int32_t x, int32_t y, int32_t z, const std::string &typeId) {
    return setBlock(level, x, y, z, defaultBlockState(ScriptVanillaBlocks::blockTypeOf(typeId)));
}

bool ScriptApi::setBlock(Level &level, int32_t x, int32_t y, int32_t z, const BlockState &state) {
    return ScriptBlockActions::setBlock(mHost, level, x, y, z, state);
}

ScriptApi::Subscription::Subscription(JSContext *context, JSValueConst callback)
    : mContext(context), mCallback(JS_DupValue(context, callback)) {}

ScriptApi::Subscription::~Subscription() {
    JS_FreeValue(mContext, mCallback);
    JS_FreeValue(mContext, mOptions);
}

JSValue ScriptApi::addSubscriber(const std::string &key, JSValueConst callback, JSValueConst options) {
    auto entry = std::make_shared<Subscription>(mContext, callback);
    if (JS_IsObject(options)) {
        if (key == SCRIPT_EVENT_KEY) {
            JSValue list = JS_GetPropertyStr(mContext, options, "namespaces");
            if (JS_IsArray(list)) {
                auto &namespaces = entry->mNamespaces.emplace();
                uint32_t length = 0;
                JSValue lengthValue = JS_GetPropertyStr(mContext, list, "length");
                const int read = JS_ToUint32(mContext, &length, lengthValue);
                JS_FreeValue(mContext, lengthValue);
                for (uint32_t index = 0; read == 0 && index < length; ++index) {
                    JSValue item = JS_GetPropertyUint32(mContext, list, index);
                    if (!JS_IsException(item))
                        namespaces.push_back(toString(mContext, item));
                    JS_FreeValue(mContext, item);
                    if (JS_HasException(mContext))
                        break;
                }
            }
            JS_FreeValue(mContext, list);
        } else if (key.find(".worldClock") != std::string::npos) {
            JSValue clock = JS_GetPropertyStr(mContext, options, "clock");
            if (JS_IsException(clock))
                return clock;
            entry->mClock = JS_IsString(clock) ? toString(mContext, clock) : std::string();
            JS_FreeValue(mContext, clock);
            if (JS_HasException(mContext))
                return JS_EXCEPTION;
            JSValue marker = JS_GetPropertyStr(mContext, options, "timeMarker");
            entry->mMarker = JS_IsString(marker) ? toString(mContext, marker) : std::string();
            JS_FreeValue(mContext, marker);
        } else if (_keepsSubscribeOptions(key)) {
            entry->mOptions = _snapshotSubscribeOptions(options, 0);
            if (JS_IsException(entry->mOptions))
                return JS_EXCEPTION;
        }
        if (JS_HasException(mContext))
            return JS_EXCEPTION;
    }
    mSubscribers[key].push_back(std::move(entry));
    return JS_DupValue(mContext, callback);
}

void ScriptApi::removeSubscriber(const std::string &key, JSValueConst callback) {
    if (!JS_IsFunction(mContext, callback))
        return;
    const auto it = mSubscribers.find(key);
    if (it == mSubscribers.end())
        return;

    auto &list = it->second;
    const auto entry = std::find_if(list.begin(), list.end(), [callback](const auto &subscription) {
        return JS_VALUE_GET_PTR(subscription->mCallback) == JS_VALUE_GET_PTR(callback);
    });
    if (entry == list.end())
        return;
    list.erase(entry);
    if (list.empty())
        mSubscribers.erase(it);
}

bool ScriptApi::hasSubscribers(const std::string &key) const {
    auto it = mSubscribers.find(key);
    return it != mSubscribers.end() && !it->second.empty();
}

bool ScriptApi::emitClockEvent(const std::string &key, JSValue eventObject, const std::string &clock,
                               const std::string &marker) {
    return _emitEvent(key, eventObject, nullptr, clock, marker);
}

bool ScriptApi::_keepsSubscribeOptions(const std::string &key) {
    return key == "after.playerInventoryItemChange" || key == "after.entityItemPickup"
           || key == "before.entityItemPickup" || key == "after.entityContainerOpened"
           || key == "after.entityContainerClosed" || key == "after.blockContainerOpened"
           || key == "after.blockContainerClosed" || key == "after.playerStartBreakingBlock"
           || key == "after.playerCancelBreakingBlock" || key == "after.entityItemDrop"
           || key == "after.virtualContainerItemChange" || key == "after.virtualContainerClose"
           || _readsEventOptions(key);
}

JSValue ScriptApi::_snapshotSubscribeOptions(JSValueConst options, int depth) {
    JSContext *ctx = mContext;
    if (!JS_IsObject(options) || native<ScriptNative>(options) != nullptr || JS_IsFunction(ctx, options))
        return JS_DupValue(ctx, options);

    // the data bootstrap's value objects carry private fields that a dictionary copy would lose
    const bool array = JS_IsArray(options);
    if (depth > 0 && !array) {
        for (const auto &[name, type]: mServerExports) {
            if (name != "BlockPermutation" && name != "BlockType" && name != "ItemType")
                continue;
            const int instance = JS_IsInstanceOf(ctx, options, type);
            if (instance != 0)
                return instance < 0 ? JS_EXCEPTION : JS_DupValue(ctx, options);
        }
    }
    if (depth == 16)
        return JS_ThrowTypeError(ctx, "Event options are nested too deeply.");

    JSValue copy = array ? JS_NewArray(ctx) : JS_NewObject(ctx);
    if (JS_IsException(copy))
        return copy;
    JSValue base = JS_GetPrototype(ctx, copy);
    bool ok = !JS_IsException(base) && JS_SetPrototype(ctx, copy, JS_NULL) >= 0;
    if (ok && array) {
        JSValue length = JS_GetPropertyStr(ctx, options, "length");
        ok = !JS_IsException(length) && JS_SetPropertyStr(ctx, copy, "length", length) >= 0;
    }

    JSValue object = JS_DupValue(ctx, options);
    while (ok && JS_IsObject(object) && JS_VALUE_GET_PTR(object) != JS_VALUE_GET_PTR(base)) {
        JSPropertyEnum *properties = nullptr;
        uint32_t count = 0;
        ok = JS_GetOwnPropertyNames(ctx, &properties, &count, object, JS_GPN_STRING_MASK) == 0;
        for (uint32_t i = 0; i < count && ok; ++i) {
            const JSAtom name = properties[i].atom;
            if (JS_HasProperty(ctx, copy, name) != 0)
                continue;
            JSValue value = JS_GetProperty(ctx, options, name);
            JSValue captured = JS_IsException(value) ? value : _snapshotSubscribeOptions(value, depth + 1);
            JS_FreeValue(ctx, value);
            ok = !JS_IsException(captured)
                 && JS_DefinePropertyValue(ctx, copy, name, captured, JS_PROP_ENUMERABLE | JS_PROP_THROW) >= 0;
        }
        JS_FreePropertyEnum(ctx, properties, count);
        if (!ok)
            break;

        JSValue next = JS_GetPrototype(ctx, object);
        JS_FreeValue(ctx, object);
        object = next;
        ok = !JS_IsException(object);
    }
    JS_FreeValue(ctx, object);
    JS_FreeValue(ctx, base);
    if (ok)
        return copy;
    JS_FreeValue(ctx, copy);
    return JS_EXCEPTION;
}

bool ScriptApi::emitFiltered(const std::string &key, JSValue eventObject,
                             const std::function<bool(JSValueConst options)> &accepts) {
    return _emitEvent(key, eventObject, &accepts);
}

bool ScriptApi::emit(const std::string &key, JSValue eventObject) {
    return _emitEvent(key, eventObject);
}

bool ScriptApi::_emitEvent(const std::string &key, JSValue eventObject,
                           const std::function<bool(JSValueConst)> *accepts,
                           std::string_view clock, std::string_view marker) {
    auto it = mSubscribers.find(key);
    if (it == mSubscribers.end() || it->second.empty()) {
        JS_FreeValue(mContext, eventObject);
        return false;
    }

    _seal(eventObject);
    // before events and shutdown run their closures restricted, startup runs them early
    ScriptPrivilege privilege = ScriptPrivilege::Normal;
    if (key == "system.before.startup")
        privilege = ScriptPrivilege::Early;
    else if (key.compare(0, 7, "before.") == 0 || key.compare(0, 14, "system.before.") == 0)
        privilege = ScriptPrivilege::Restricted;
    // 1.x registers custom components from this before event
    if (key == "before.worldInitialize")
        privilege = ScriptPrivilege::Normal;

    const ScriptPrivilege previous = mPrivilege;
    mPrivilege = privilege;

    // a handler may unsubscribe itself or a later one: keep the registration and its filters alive
    const auto snapshot = it->second;

    std::string eventNamespace;
    if (key == SCRIPT_EVENT_KEY) {
        JSValue id = JS_GetPropertyStr(mContext, eventObject, "id");
        const std::string text = toString(mContext, id);
        JS_FreeValue(mContext, id);
        eventNamespace = text.substr(0, text.find(':'));
    }

    for (const auto &entry: snapshot) {
        if (entry->mNamespaces && std::find(entry->mNamespaces->begin(), entry->mNamespaces->end(),
                                            eventNamespace) == entry->mNamespaces->end())
            continue;
        if ((!entry->mClock.empty() && entry->mClock != clock) || (!entry->mMarker.empty() && entry->mMarker != marker))
            continue;
        if (!JS_IsUndefined(entry->mOptions)) {
            const bool accepted = accepts != nullptr ? (*accepts)(entry->mOptions)
                                                      : _acceptsEventOptions(key, entry->mOptions, eventObject);
            if (JS_HasException(mContext)) {
                logException(mContext, mPackName, "event filter (" + key + ")");
                continue;
            }
            if (!accepted)
                continue;
        }

        JSValue result = JS_Call(mContext, entry->mCallback, JS_UNDEFINED, 1, &eventObject);
        if (JS_IsException(result))
            logException(mContext, mPackName, "event handler (" + key + ")");
        JS_FreeValue(mContext, result);
    }

    mPrivilege = previous;

    JSValue cancelValue = JS_GetPropertyStr(mContext, eventObject, "cancel");
    const bool cancelled = JS_ToBool(mContext, cancelValue) == 1;
    JS_FreeValue(mContext, cancelValue);
    JS_FreeValue(mContext, eventObject);
    return cancelled;
}

JSValue ScriptApi::registerCustomComponent(bool blocks, const std::string &name, JSValueConst handlers) {
    // only the startup event's registries accept components
    if (!mRegistrationOpen)
        return throwError("CustomComponentInvalidRegistryError",
                          "Cannot register custom component outside of the ModuleStartup event.");

    const size_t colon = name.find(':');
    const char *reason = nullptr;
    if (colon == std::string::npos || colon == 0 || colon + 1 >= name.size())
        reason = "NoNamespace";
    else if (name.compare(0, colon, "minecraft") == 0)
        reason = "DisallowedNamespace";
    if (reason != nullptr) {
        // 1.x throws CustomComponentNameError with a numeric reason, 2.x the shared NamespaceNameError
        const bool legacy = isStable1();
        JSValue fields = JS_NewObject(mContext);
        for (const auto &value:
             mSurface.enumValues(legacy ? "CustomComponentNameErrorReason" : "NamespaceNameErrorReason")) {
            if (value.first == reason)
                JS_SetPropertyStr(mContext, fields, "reason",
                                  legacy ? JS_NewInt32(mContext, std::atoi(value.second.c_str()))
                                         : string(mContext, value.second));
        }
        return throwError(legacy ? "CustomComponentNameError" : "NamespaceNameError", "", fields);
    }

    // one registry per game: a name another pack took is taken
    if (mHost.getScriptEngine().isCustomComponentRegistered(blocks, name))
        return throwError(
                blocks ? "BlockCustomComponentAlreadyRegisteredError" : "ItemCustomComponentAlreadyRegisteredError",
                std::string(blocks ? "Block" : "Item") + " custom component '" + name + "' was already registered.");

    (blocks ? mBlockComponents : mItemComponents)[name] = JS_DupValue(mContext, handlers);
    return JS_UNDEFINED;
}

JSValue ScriptApi::registerCustomDimension(const std::string &name) {
    if (!mRegistrationOpen)
        return throwError("CustomDimensionInvalidRegistryError",
                          "Cannot register custom dimension '" + name + "' outside of StartupEvent.");

    const size_t colon = name.find(':');
    const char *reason = nullptr;
    if (colon == std::string::npos || colon == 0 || colon + 1 >= name.size())
        reason = "NoNamespace";
    else if (name.compare(0, colon, "minecraft") == 0)
        reason = "DisallowedNamespace";
    if (reason != nullptr) {
        JSValue fields = JS_NewObject(mContext);
        JS_SetPropertyStr(mContext, fields, "reason", JS_NewString(mContext, reason));
        return throwError("NamespaceNameError", "", fields);
    }

    // one colon, no space, tab, cr or lf
    if (name.find(':', colon + 1) != std::string::npos || name.find_first_of(" \t\n\r") != std::string::npos)
        return throwError("CustomDimensionNameError", "Custom dimension '" + name + "' has invalid characters.");

    bool taken = mHost.getScriptEngine().isDimensionPending(name);
    for (const auto &entry: Dimension::customDimensions())
        taken = taken || entry.second == name;
    if (taken)
        return throwError("CustomDimensionAlreadyRegisteredError",
                          "Custom dimension '" + name + "' was already registered.");

    mPendingDimensions.push_back(name);
    return JS_UNDEFINED;
}

bool ScriptApi::hasCustomComponent(bool blocks, const std::string &name) const {
    const std::unordered_map<std::string, JSValue> &registry = blocks ? mBlockComponents : mItemComponents;
    return registry.find(name) != registry.end();
}

bool ScriptApi::handlesHook(bool blocks, const std::vector<CustomComponentUse> &uses, const char *hook) const {
    const std::unordered_map<std::string, JSValue> &registry = blocks ? mBlockComponents : mItemComponents;
    for (const CustomComponentUse &use: uses) {
        const auto handler = registry.find(use.mName);
        if (handler == registry.end())
            continue;

        JSValue function = JS_GetPropertyStr(mContext, handler->second, hook);
        const bool callable = JS_IsFunction(mContext, function);
        JS_FreeValue(mContext, function);
        if (callable)
            return true;
    }
    return false;
}

JSValue ScriptApi::makeComponentEvent(const char *eventClass) {
    if (!mSurface.has(eventClass))
        return JS_UNDEFINED;
    return _draftOf(defineClass(eventClass));
}

void ScriptApi::fillBlockEvent(JSValueConst event, const Level &level, const Vector3i &position) {
    JS_DefinePropertyValueStr(mContext, event, "block", makeBlock(level, position.x, position.y, position.z),
                              JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(mContext, event, "dimension", makeDimension(level), JS_PROP_C_W_E);
}

JSValue ScriptApi::makeComponentParameters(const std::string &paramsJson) {
    JSValue params = JS_UNDEFINED;
    if (!paramsJson.empty()) {
        params = JS_ParseJSON(mContext, paramsJson.c_str(), paramsJson.size(), "<params>");
        if (JS_IsException(params)) {
            JS_FreeValue(mContext, JS_GetException(mContext));
            params = JS_UNDEFINED;
        }
    }
    JSValue parameters = makeInstance("CustomComponentParameters", std::make_unique<ScriptNative>());
    JS_DefinePropertyValueStr(mContext, parameters, "params", params, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    _sealValues(parameters);
    return parameters;
}

const CustomComponentUse *ScriptApi::customItemComponent(const std::string &typeId, const std::string &id) const {
    const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(typeId);
    if (custom == nullptr)
        return nullptr;
    for (const CustomComponentUse &use: custom->mCustomComponents) {
        if (use.mName == id)
            return &use;
    }
    return nullptr;
}

void ScriptApi::fireComponents(bool blocks, const std::vector<CustomComponentUse> &uses, const char *hook,
                               JSValueConst event) {
    _seal(event);
    std::unordered_map<std::string, JSValue> &registry = blocks ? mBlockComponents : mItemComponents;
    const bool withParams = mSurface.has("CustomComponentParameters");
    for (const CustomComponentUse &use: uses) {
        const auto handler = registry.find(use.mName);
        if (handler == registry.end())
            continue;

        JSValue function = JS_GetPropertyStr(mContext, handler->second, hook);
        if (!JS_IsFunction(mContext, function)) {
            JS_FreeValue(mContext, function);
            continue;
        }

        JSValue args[2] = {JS_DupValue(mContext, event), JS_UNDEFINED};
        if (withParams) {
            args[1] = makeComponentParameters(use.mParams);
        }

        JSValue result = JS_Call(mContext, function, handler->second, withParams ? 2 : 1, args);
        if (JS_IsException(result))
            logException(mContext, mPackName, "custom component " + use.mName + "." + hook);
        JS_FreeValue(mContext, result);
        for (JSValue arg: args)
            JS_FreeValue(mContext, arg);
        JS_FreeValue(mContext, function);
    }
}

void ScriptApi::startup() {
    mRegistrationOpen = true;

    if (isStable1()) {
        if (hasSubscribers("before.worldInitialize")) {
            JSValue event = makeEvent("WorldBeforeEvents.worldInitialize");
            if (mSurface.has("WorldInitializeBeforeEvent.blockComponentRegistry"))
                JS_SetPropertyStr(mContext, event, "blockComponentRegistry", JS_DupValue(mContext, mBlockRegistry));
            if (mSurface.has("WorldInitializeBeforeEvent.itemComponentRegistry"))
                JS_SetPropertyStr(mContext, event, "itemComponentRegistry", JS_DupValue(mContext, mItemRegistry));
            emit("before.worldInitialize", event);
        }
        mRegistrationOpen = false;
        emit("after.worldInitialize", makeEvent("WorldAfterEvents.worldInitialize"));
        return;
    }

    // ScriptModuleStartup: registries are live only while startup runs, then early execution ends
    if (hasSubscribers("system.before.startup")) {
        JSValue event = makeEvent("SystemBeforeEvents.startup");
        JS_SetPropertyStr(mContext, event, "blockComponentRegistry", JS_DupValue(mContext, mBlockRegistry));
        JS_SetPropertyStr(mContext, event, "itemComponentRegistry", JS_DupValue(mContext, mItemRegistry));
        if (!JS_IsUndefined(mClockRegistry))
            JS_SetPropertyStr(mContext, event, "worldClockRegistry", JS_DupValue(mContext, mClockRegistry));
        if (!JS_IsUndefined(mDimensionRegistry))
            JS_SetPropertyStr(mContext, event, "dimensionRegistry", JS_DupValue(mContext, mDimensionRegistry));
        if (!JS_IsUndefined(mCommandRegistry))
            JS_SetPropertyStr(mContext, event, "customCommandRegistry", JS_DupValue(mContext, mCommandRegistry));
        emit("system.before.startup", event);
    }
    mRegistrationOpen = false;
    mPrivilege = ScriptPrivilege::Normal;
}

void ScriptApi::worldLoad() {
    if (!isStable1())
        emit("after.worldLoad", makeEvent("WorldAfterEvents.worldLoad"));
}

void ScriptApi::watchdogTerminate(const char *reason) {
    if (!hasSubscribers("system.before.watchdogTerminate"))
        return;
    JSValue event = makeEvent("SystemBeforeEvents.watchdogTerminate");
    JS_SetPropertyStr(mContext, event, "terminateReason", JS_NewString(mContext, reason));
    JS_SetPropertyStr(mContext, event, "cancel", JS_FALSE);
    emit("system.before.watchdogTerminate", event);
}

void ScriptApi::shutdown() {
    emit("system.before.shutdown", makeEvent("SystemBeforeEvents.shutdown"));
    // the screens of this pack's virtual containers close without events
    for (auto &entry: mHost.getPlayers()) {
        InventoryManager &manager = entry.second.getInventoryManager();
        VirtualContainer *container = manager.getVirtualContainer();
        if (container == nullptr || container->getOwner() != this)
            continue;
        container->clearOwner();
        manager.closeVirtualContainer(VirtualContainerCloseReason::ServerClosed);
    }
    std::vector<uint32_t> pending;
    for (const auto &entry: mFormResolvers)
        pending.push_back(entry.first);
    for (uint32_t formId: pending)
        _resolveForm(formId, std::string(), "ServerShutdown");
}

JSValue ScriptApi::_makeSignalHolder(const char *className, const char *signalOwner, const char *keyPrefix) {
    JSValue holder = makeInstance(className, std::make_unique<ScriptNative>());
    const std::string prefix = std::string(signalOwner) + ".";

    for (const ScriptSignalEntry *signal: ScriptSurface::signalsOf(signalOwner)) {
        const std::string key = signal->mProperty;
        const char *property = signal->mProperty + prefix.size();
        if (!mSurface.has(key))
            continue;

        if (JS_IsUndefined(prototypeOf(signal->mSignalClass))) {
            JSValue signalPrototype = defineClass(signal->mSignalClass);
            signalMethod(signalPrototype, signal->mSignalClass, "subscribe", signalSubscribe);
            signalMethod(signalPrototype, signal->mSignalClass, "unsubscribe", signalUnsubscribe);
        }
        if (signal->mEventClass[0] != '\0')
            defineClass(signal->mEventClass);

        auto ref = std::make_unique<ScriptSignalRef>();
        ref->mKey = std::string(keyPrefix) + property;
        JS_DefinePropertyValueStr(mContext, holder, property, makeInstance(signal->mSignalClass, std::move(ref)),
                                  JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    }
    return holder;
}

void ScriptApi::_bindEvents() {
    mAfterEvents = _makeSignalHolder("WorldAfterEvents", "WorldAfterEvents", "after.");
    mBeforeEvents = _makeSignalHolder("WorldBeforeEvents", "WorldBeforeEvents", "before.");
    if (mSurface.has("System.afterEvents"))
        mSystemAfterEvents = _makeSignalHolder("SystemAfterEvents", "SystemAfterEvents", "system.after.");
    if (mSurface.has("System.beforeEvents"))
        mSystemBeforeEvents = _makeSignalHolder("SystemBeforeEvents", "SystemBeforeEvents", "system.before.");

    // some versions export signal and event classes no holder carries (1.3 IButtonPushAfterEventSignal, 1.8
    // EffectAddAfterEvent): still classes a script can import and test against
    for (const std::string &name: mSurface.exports()) {
        const bool signal = hasSuffix(name, "Signal");
        if (!signal && !hasSuffix(name, "Event"))
            continue;
        JSValue prototype = defineClass(name);
        if (!signal)
            continue;
        for (const char *member: {"subscribe", "unsubscribe"}) {
            if (mSurface.has(name + "." + member))
                signalMethod(prototype, name.c_str(), member,
                             std::strcmp(member, "subscribe") == 0 ? signalSubscribe : signalUnsubscribe);
        }
    }
}

void ScriptApi::_bindRegistries() {
    for (const char *name: {"BlockComponentRegistry", "ItemComponentRegistry"}) {
        if (!mSurface.has(name))
            continue;

        JSValue prototype = defineClass(name);
        method(prototype, name, "registerCustomComponent", registryRegister, 2);

        const bool blocks = std::strcmp(name, "BlockComponentRegistry") == 0;
        auto ref = std::make_unique<ScriptRegistryRef>();
        ref->mBlocks = blocks;
        (blocks ? mBlockRegistry : mItemRegistry) = makeInstance(name, std::move(ref));
    }
    if (mSurface.has("DimensionRegistry")) {
        JSValue prototype = defineClass("DimensionRegistry");
        method(prototype, "DimensionRegistry", "registerCustomDimension", registryRegisterDimension, 1);
        mDimensionRegistry = makeInstance("DimensionRegistry", std::make_unique<ScriptRegistryRef>());
    }
    // exported classes: packs import them for instanceof
    for (const char *name: CUSTOM_COMPONENT_CLASSES) {
        if (mSurface.has(name))
            defineClass(name);
    }
    if (mSurface.has("Trigger")) {
        JSValue trigger = defineClass("Trigger", triggerConstructor, 1);
        property(trigger, "Trigger", "eventName", triggerGetEventName, triggerSetEventName);
    }
    // the typings fix the fill levels: 0 to 6
    if (mSurface.has("FluidContainer")) {
        defineClass("FluidContainer");
        JSValue fluid = constructorOf("FluidContainer");
        if (mSurface.has("FluidContainer.static maxFillLevel"))
            JS_DefinePropertyValueStr(mContext, fluid, "maxFillLevel", JS_NewInt32(mContext, 6),
                                      JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        if (mSurface.has("FluidContainer.static minFillLevel"))
            JS_DefinePropertyValueStr(mContext, fluid, "minFillLevel", JS_NewInt32(mContext, 0),
                                      JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    }
    if (mSurface.has("ISerializable"))
        defineClass("ISerializable");
    if (mSurface.has("StartupEvent"))
        defineClass("StartupEvent");
    if (mSurface.has("ShutdownEvent"))
        defineClass("ShutdownEvent");
}

void ScriptApi::_installBootstraps() {
    const std::vector<std::string> commonErrors = mCommonSurface.errorClasses();
    const std::vector<std::string> serverErrors = mSurface.errorClasses();
    const std::vector<std::string> uiErrors = mModules.find("@minecraft/server-ui") != nullptr
                                                      ? mUiSurface.errorClasses()
                                                      : std::vector<std::string>();
    const std::vector<std::string> adminErrors = mModules.find("@minecraft/server-admin") != nullptr
                                                         ? mAdminSurface.errorClasses()
                                                         : std::vector<std::string>();
    const std::vector<std::string> netErrors = mModules.find("@minecraft/server-net") != nullptr
                                                       ? mNetSurface.errorClasses()
                                                       : std::vector<std::string>();
    const std::vector<std::string> debugErrors = mModules.find("@minecraft/debug-utilities") != nullptr
                                                         ? mDebugSurface.errorClasses()
                                                         : std::vector<std::string>();
    const std::vector<std::string> gameTestErrors = mModules.find("@minecraft/server-gametest") != nullptr
                                                            ? mGameTestSurface.errorClasses()
                                                            : std::vector<std::string>();
    const std::vector<std::string> diagnosticsErrors = mModules.find("@minecraft/diagnostics") != nullptr
                                                               ? mDiagnosticsSurface.errorClasses()
                                                               : std::vector<std::string>();
    JSValue names = JS_NewArray(mContext);
    uint32_t count = 0;
    for (const std::vector<std::string> *list: {&commonErrors, &serverErrors, &uiErrors, &adminErrors, &netErrors,
                                                &debugErrors, &gameTestErrors, &diagnosticsErrors}) {
        for (const std::string &error: *list)
            JS_SetPropertyUint32(mContext, names, count++, string(mContext, error));
    }

    mErrors = runBootstrap(mContext, mPackName, ScriptBootstraps::errors(), "<errors>", names);
    JSValue classes = JS_GetPropertyStr(mContext, mErrors, "classes");
    for (const std::string &error: commonErrors)
        mCommonExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: serverErrors)
        mServerExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: uiErrors)
        mUiExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: adminErrors)
        mAdminExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: netErrors)
        mNetExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: debugErrors)
        mDebugExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: gameTestErrors)
        mGameTestExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    for (const std::string &error: diagnosticsErrors)
        mDiagnosticsExports.emplace_back(error, JS_GetPropertyStr(mContext, classes, error.c_str()));
    JS_FreeValue(mContext, classes);

    JSValue data = JS_NewObject(mContext);
    addFunction(mContext, data, "blockNames", paletteBlockNames, 0);
    addFunction(mContext, data, "permutations", palettePermutations, 1);
    addFunction(mContext, data, "itemTypeNames", itemTypeNames, 0);
    addFunction(mContext, data, "itemType", currentItemType, 1);
    addFunction(mContext, data, "blockType", currentBlockType, 1);
    addFunction(mContext, data, "legacyStates", ScriptVanillaBlocks::legacyStates, 1);
    addFunction(mContext, data, "knownStates", ScriptVanillaBlocks::knownStates, 0);
    addFunction(mContext, data, "splitBlocks", ScriptVanillaBlocks::splitBlocks, 0);
    addFunction(mContext, data, "blockInfo", ScriptBlockData::blockInfo(), 2);
    addFunction(mContext, data, "blockLocalizationKey", ScriptBlockData::localizationKey(), 1);
    addFunction(mContext, data, "permutationItem", ScriptBlockData::permutationItem(), 3);
    addFunction(mContext, data, "itemLocalizationKey", ScriptItemTypeData::localizationKey(), 1);
    addFunction(mContext, data, "has", surfaceHas, 1);
    JS_SetPropertyStr(mContext, data, "errors", JS_DupValue(mContext, mErrors));
    JSValue dataExports = runBootstrap(mContext, mPackName, ScriptBootstraps::data(), "<data>", data);
    for (const char *name:
         {"BlockPermutation", "BlockType", "BlockTypes", "BlockStateType", "BlockStates", "ItemType", "ItemTypes"}) {
        if (mSurface.has(name))
            mServerExports.emplace_back(name, JS_GetPropertyStr(mContext, dataExports, name));
    }
    JSValue installJobs = JS_GetPropertyStr(mContext, dataExports, "installJobs");
    if (JS_IsFunction(mContext, installJobs) && mSurface.has("System.runJob")) {
        JSValue result = JS_Call(mContext, installJobs, JS_UNDEFINED, 1, &mSystem);
        JS_FreeValue(mContext, result);
    }
    JS_FreeValue(mContext, installJobs);

    JSValue lootExports = runBootstrap(mContext, mPackName, ScriptBootstraps::loot(), "<loot>",
                                       _lootNatives(JS_GetPropertyStr(mContext, dataExports, "ItemTypes")));
    JS_FreeValue(mContext, dataExports);
    JSPropertyEnum *lootNames = nullptr;
    uint32_t lootCount = 0;
    if (JS_IsObject(lootExports)
        && JS_GetOwnPropertyNames(mContext, &lootNames, &lootCount, lootExports, JS_GPN_STRING_MASK) == 0) {
        for (uint32_t index = 0; index < lootCount; ++index) {
            const char *name = JS_AtomToCString(mContext, lootNames[index].atom);
            if (name != nullptr && mSurface.has(name))
                mServerExports.emplace_back(name, JS_GetProperty(mContext, lootExports, lootNames[index].atom));
            if (name != nullptr)
                JS_FreeCString(mContext, name);
        }
        JS_FreePropertyEnum(mContext, lootNames, lootCount);
    }
    mLootTableManager = JS_GetPropertyStr(mContext, lootExports, "manager");
    JS_FreeValue(mContext, lootExports);
    _bindLootTableManager();

    JSValue volumes = JS_NewObject(mContext);
    JS_SetPropertyStr(mContext, volumes, "error", JS_GetPropertyStr(mContext, mErrors, "make"));
    addFunction(mContext, volumes, "has", surfaceHas, 1);
    JSValue volumeExports = runBootstrap(mContext, mPackName, ScriptBootstraps::volumes(), "<volumes>", volumes);
    for (const char *name: {"BlockVolumeBase", "BlockVolume", "ListBlockVolume", "BlockLocationIterator"}) {
        if (mSurface.has(name))
            mServerExports.emplace_back(name, JS_GetPropertyStr(mContext, volumeExports, name));
    }
    mListVolume = JS_GetPropertyStr(mContext, volumeExports, "ListBlockVolume");
    JS_FreeValue(mContext, volumeExports);


    if (mModules.find("@minecraft/server-graphics") != nullptr) {
        JSValue graphics = JS_NewObject(mContext);
        addFunction(mContext, graphics, "send", graphicsSend, 6);
        addFunction(mContext, graphics, "isBiome", graphicsIsBiome, 1);
        addFunction(mContext, graphics, "isPlayer", uiIsPlayer, 1);
        JS_SetPropertyStr(mContext, graphics, "errors", JS_DupValue(mContext, mErrors));
        JSValue graphicsExports =
                runBootstrap(mContext, mPackName, ScriptBootstraps::graphics(), "<graphics>", graphics);
        for (const char *name: {"BiomeAtmospherics", "BiomeColorGrading", "BiomeLighting", "BiomeWater",
                                "getBiomeAtmospherics", "getBiomeColorGrading", "getBiomeLighting", "getBiomeWater",
                                "getPlayerAtmospherics", "getPlayerColorGrading", "getPlayerLighting",
                                "getPlayerWater"}) {
            if (mGraphicsSurface.has(name))
                mGraphicsExports.emplace_back(name, JS_GetPropertyStr(mContext, graphicsExports, name));
        }
        JS_FreeValue(mContext, graphicsExports);
    }

    if (mModules.find("@minecraft/server-admin") != nullptr) {
        JSValue adminExports = ScriptAdminBinding::install(*this);
        for (const char *name: ScriptAdminBinding::exportNames()) {
            if (mAdminSurface.has(name))
                mAdminExports.emplace_back(name, JS_GetPropertyStr(mContext, adminExports, name));
        }
        mAdminHooks = JS_GetPropertyStr(mContext, adminExports, "hooks");
        mSecretOf = JS_GetPropertyStr(mContext, mAdminHooks, "secretOf");
        JS_FreeValue(mContext, adminExports);
    }

    // the server's PrimitiveShapesManager draws through the debug shape stream
    if (mModules.find("@minecraft/debug-utilities") != nullptr || mSurface.has("PrimitiveShapesManager"))
        _installDebugUtilities();

    if (mModules.find("@minecraft/server-gametest") != nullptr)
        _installGameTest();
    if (mModules.find("@minecraft/diagnostics") != nullptr)
        _installDiagnostics();
    if (mModules.find("@minecraft/server-net") != nullptr) {
        refreshNetConfig();
        JSValue secretOf =
                JS_IsObject(mAdminHooks) ? JS_GetPropertyStr(mContext, mAdminHooks, "secretOf") : JS_UNDEFINED;
        JSValue netExports = ScriptNetBinding::install(*this, secretOf);
        JS_FreeValue(mContext, secretOf);
        for (const char *name: ScriptNetBinding::exportNames()) {
            if (mNetSurface.has(name))
                mNetExports.emplace_back(name, JS_GetPropertyStr(mContext, netExports, name));
        }
        mNetHooks = JS_GetPropertyStr(mContext, netExports, "hooks");
        JS_FreeValue(mContext, netExports);
    }

    if (mModules.find("@minecraft/server-ui") == nullptr)
        return;

    JSValue ui = JS_NewObject(mContext);
    addFunction(mContext, ui, "showForm", uiShowForm, 2);
    addFunction(mContext, ui, "closeAllForms", uiCloseAllForms, 1);
    addFunction(mContext, ui, "showScreen", uiShowScreen, 7);
    addFunction(mContext, ui, "updateScreen", uiUpdateScreen, 4);
    addFunction(mContext, ui, "closeScreen", uiCloseScreen, 2);
    addFunction(mContext, ui, "isPlayer", uiIsPlayer, 1);
    addFunction(mContext, ui, "filterText", uiFilterText, 2);
    addFunction(mContext, ui, "has", uiHas, 1);
    addFunction(mContext, ui, "reportObservableError", uiReportObservableError, 1);
    JS_SetPropertyStr(mContext, ui, "errors", JS_DupValue(mContext, mErrors));
    JSValue uiExports = runBootstrap(mContext, mPackName, ScriptBootstraps::ui(), "<ui>", ui);
    for (const char *name:
         {"ActionFormData", "MessageFormData", "ModalFormData", "FormResponse", "ActionFormResponse",
          "MessageFormResponse", "ModalFormResponse", "UIManager", "uiManager", "CustomForm", "MessageBox",
          "ObservableBoolean", "ObservableNumber", "ObservableString", "ObservableUIRawMessage"}) {
        if (!mUiSurface.has(name))
            continue;
        JSValue exported = JS_GetPropertyStr(mContext, uiExports, name);
        if (JS_IsFunction(mContext, exported))
            pruneMembers(mContext, exported, name, mUiSurface);
        mUiExports.emplace_back(name, exported);
    }
    JS_FreeValue(mContext, uiExports);

    for (const char *name: {"FormCancelationReason", "FormRejectReason", "FormVisibilityErrorReason",
                            "TextFilteringError", "DataDrivenScreenClosedReason"}) {
        if (!mUiSurface.has(name))
            continue;

        JSValue object = JS_NewObject(mContext);
        for (const auto &value: mUiSurface.enumValues(name))
            JS_DefinePropertyValueStr(mContext, object, value.first.c_str(), string(mContext, value.second),
                                      JS_PROP_ENUMERABLE);
        mUiExports.emplace_back(name, object);
    }
}

namespace {
    // every member of a module: [["Class.member", kind, least, most], ...]
    JSValue memberShapes(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        const ScriptApi &api = *ScriptApi::fromContext(ctx);
        const ScriptSurface &surface = argc > 0 && toString(ctx, argv[0]) == "ui" ? api.uiSurface() : api.surface();
        JSValue all = JS_NewArray(ctx);
        uint32_t index = 0;
        for (const auto &[name, shape]: surface.shapes()) {
            JSValue row = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, row, 0, string(ctx, name));
            JS_SetPropertyUint32(ctx, row, 1, JS_NewInt32(ctx, (int32_t) shape.mKind));
            const ScriptParameters *parameters = ScriptTypes::argumentsOf(surface, name);
            const auto [least, most] = parameters == nullptr
                                               ? std::pair<int, int>(shape.mLeastArguments, shape.mMostArguments)
                                               : ScriptTypes::countOf(*parameters);
            JS_SetPropertyUint32(ctx, row, 2, JS_NewInt32(ctx, least));
            JS_SetPropertyUint32(ctx, row, 3, JS_NewInt32(ctx, most));
            JS_SetPropertyUint32(ctx, all, index++, row);
        }
        return all;
    }

    // convert(module, "Class.member", args): the arguments as the game converts them
    JSValue convertArguments(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        if (argc < 3)
            return JS_UNDEFINED;
        const std::string key = toString(ctx, argv[1]);
        const ScriptParameters *parameters =
                ScriptTypes::argumentsOf(toString(ctx, argv[0]) == "ui" ? api.uiSurface() : api.surface(), key);
        if (parameters == nullptr)
            return JS_DupValue(ctx, argv[2]);

        const size_t dot = key.find('.');
        const std::string member = key.substr(dot + 1);
        const std::string function = member == "constructor" ? key.substr(0, dot)
                                     : key.substr(0, dot) + "::"
                                               + (member.compare(0, 7, "static ") == 0 ? member.substr(7) : member);
        int64_t length = 0;
        JS_GetLength(ctx, argv[2], &length);
        std::vector<JSValue> arguments((size_t) length);
        for (int64_t index = 0; index < length; ++index)
            arguments[(size_t) index] = JS_GetPropertyInt64(ctx, argv[2], index);
        std::vector<JSValue> converted;
        JSValue result = JS_EXCEPTION;
        if (ScriptTypes::convertArguments(api, *parameters, function, (int) length, arguments.data(), converted)) {
            result = JS_NewArray(ctx);
            for (uint32_t index = 0; index < converted.size(); ++index)
                JS_SetPropertyUint32(ctx, result, index, std::exchange(converted[index], JS_UNDEFINED));
        }
        for (JSValue value: converted)
            JS_FreeValue(ctx, value);
        for (JSValue argument: arguments)
            JS_FreeValue(ctx, argument);
        return result;
    }

    // convertValue(module, "Class.member", value)
    JSValue convertValue(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        ScriptApi &api = *ScriptApi::fromContext(ctx);
        if (argc < 3)
            return JS_UNDEFINED;
        std::string key = toString(ctx, argv[1]);
        const ScriptParameters *parameters =
                ScriptTypes::setterOf(toString(ctx, argv[0]) == "ui" ? api.uiSurface() : api.surface(), key);
        if (parameters == nullptr)
            return JS_DupValue(ctx, argv[2]);
        key.replace(key.find('.'), 1, "::");
        JSValue converted = JS_UNDEFINED;
        return ScriptTypes::convertValue(api, *parameters, key, argv[2], converted) ? converted : JS_EXCEPTION;
    }
}

// what a script sees of a class once everything is bound: the attributes and lengths of its members
void ScriptApi::_shapeExports() {
    JSValue argument = JS_NewObject(mContext);
    addFunction(mContext, argument, "members", memberShapes, 1);
    addFunction(mContext, argument, "convert", convertArguments, 3);
    addFunction(mContext, argument, "convertValue", convertValue, 3);
    JS_SetPropertyStr(mContext, argument, "errors", JS_DupValue(mContext, mErrors));
    for (const auto &[module, exports]: {std::pair{"server", &mServerExports}, std::pair{"ui", &mUiExports},
                                          std::pair{"common", &mCommonExports}}) {
        JSValue object = JS_NewObject(mContext);
        for (const auto &entry: *exports)
            JS_SetPropertyStr(mContext, object, entry.first.c_str(), JS_DupValue(mContext, entry.second));
        JS_SetPropertyStr(mContext, argument, module, object);
    }
    const ScriptPrivilege previous = mPrivilege;
    mPrivilege = ScriptPrivilege::Normal;
    JSValue shape = runBootstrap(mContext, mPackName, ScriptBootstraps::shape(), "<shape>", argument);
    mPrivilege = previous;
    if (!JS_IsObject(shape))
        return;
    mSealObject = JS_GetPropertyStr(mContext, shape, "seal");
    mFixConstants = JS_GetPropertyStr(mContext, shape, "fixConstants");
    JSValue classes = JS_GetPropertyStr(mContext, shape, "constantClasses");
    JSValue count = JS_GetPropertyStr(mContext, classes, "length");
    uint32_t size = 0;
    JS_ToUint32(mContext, &size, count);
    JS_FreeValue(mContext, count);
    for (uint32_t index = 0; index < size; ++index) {
        JSValue name = JS_GetPropertyUint32(mContext, classes, index);
        mConstantClasses.insert(toString(mContext, name));
        JS_FreeValue(mContext, name);
    }
    JS_FreeValue(mContext, classes);
    JSValue replaced = JS_GetPropertyStr(mContext, shape, "replaced");
    int64_t replacedCount = 0;
    JS_GetLength(mContext, replaced, &replacedCount);
    for (int64_t index = 0; index < replacedCount; ++index) {
        JSValue row = JS_GetPropertyInt64(mContext, replaced, index);
        JSValue module = JS_GetPropertyUint32(mContext, row, 0), name = JS_GetPropertyUint32(mContext, row, 1);
        JSValue exported = JS_GetPropertyUint32(mContext, row, 2);
        for (auto &entry: toString(mContext, module) == "ui" ? mUiExports : mServerExports) {
            if (entry.first == toString(mContext, name))
                JS_FreeValue(mContext, std::exchange(entry.second, JS_DupValue(mContext, exported)));
        }
        for (JSValue value: {exported, name, module, row})
            JS_FreeValue(mContext, value);
    }
    JS_FreeValue(mContext, replaced);
    JS_FreeValue(mContext, shape);
    // those made while the classes were being bound
    for (const auto &[name, object]: std::exchange(mUnfixedObjects, {})) {
        _fixConstants(name, object);
        JS_FreeValue(mContext, object);
    }
}

void ScriptApi::_defineEnums() {
    for (const char *name: SERVER_ENUMS) {
        if (!mSurface.has(name))
            continue;

        JSValue object = JS_NewObject(mContext);
        for (const auto &value: mSurface.enumValues(name)) {
            const bool number = isNumber(value.second);
            JSValue member = number ? JS_NewInt32(mContext, std::atoi(value.second.c_str()))
                                    : string(mContext, value.second);
            JS_DefinePropertyValueStr(mContext, object, value.first.c_str(), member, JS_PROP_ENUMERABLE);
            // a number leads back to its name: HudVisibility[0] is "Hide"
            if (number)
                JS_DefinePropertyValueStr(mContext, object, value.second.c_str(), string(mContext, value.first),
                                          JS_PROP_ENUMERABLE);
        }
        mServerExports.emplace_back(name, object);
    }

    // the typings declare these as plain constants, with these values
    for (const auto &constant: {std::make_pair("HudElementsCount", ServerPlayer::HUD_ELEMENT_COUNT),
                                std::make_pair("HudVisibilityCount", 2),
                                std::make_pair("TicksPerDay", (int) Level::TICKS_PER_DAY),
                                std::make_pair("TicksPerSecond", 20), std::make_pair("MoonPhaseCount", 8)}) {
        if (mSurface.has(constant.first))
            mServerExports.emplace_back(constant.first, JS_NewInt32(mContext, constant.second));
    }

    if (mCommonSurface.has("InvalidArgumentErrorType")) {
        JSValue object = JS_NewObject(mContext);
        for (const auto &value: mCommonSurface.enumValues("InvalidArgumentErrorType"))
            JS_DefinePropertyValueStr(mContext, object, value.first.c_str(), string(mContext, value.second),
                                      JS_PROP_ENUMERABLE);
        mCommonExports.emplace_back("InvalidArgumentErrorType", object);
    }

    std::vector<std::pair<std::string, std::string>> components;
    for (const auto &component: COMPONENT_IDS)
        components.emplace_back(component[0], component[1]);
    // EntityComponentTypes.Health is EntityHealthComponent.componentId
    for (const auto &value: mSurface.enumValues("EntityComponentTypes"))
        components.emplace_back("Entity" + value.first + "Component", value.second);
    // BlockComponentTypes.Sign is BlockSignComponent.componentId
    for (const auto &value: mSurface.enumValues("BlockComponentTypes"))
        components.emplace_back("Block" + value.first + "Component", value.second);
    for (const auto &component: components) {
        JSValue constructor = constructorOf(component.first);
        if (!JS_IsUndefined(constructor) && mSurface.has(component.first + ".static componentId"))
            JS_DefinePropertyValueStr(mContext, constructor, "componentId", string(mContext, component.second),
                                      JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    }
}

const std::vector<std::pair<std::string, JSValue>> &ScriptApi::moduleExports(const std::string &module) const {
    if (module == "@minecraft/server-ui")
        return mUiExports;
    if (module == "@minecraft/server-graphics")
        return mGraphicsExports;
    if (module == "@minecraft/server-admin")
        return mAdminExports;
    if (module == "@minecraft/server-net")
        return mNetExports;
    if (module == "@minecraft/debug-utilities")
        return mDebugExports;
    if (module == "@minecraft/server-gametest")
        return mGameTestExports;
    if (module == "@minecraft/diagnostics")
        return mDiagnosticsExports;
    if (module == "@minecraft/common")
        return mCommonExports;
    return mServerExports;
}

void ScriptApi::_registerModules() {
    for (const ScriptModuleVersion &module: mModules.getModules()) {
        if (!module.mImplemented)
            continue;
        const std::vector<std::pair<std::string, JSValue>> *exports = &moduleExports(module.mName);

        JSModuleDef *definition = JS_NewCModule(mContext, module.mName.c_str(), moduleInit);
        if (definition == nullptr)
            continue;
        for (const auto &entry: *exports)
            JS_AddModuleExport(mContext, definition, entry.first.c_str());
    }
}

namespace {
    int moduleInit(JSContext *ctx, JSModuleDef *module) {
        ScriptApi *api = ScriptApi::fromContext(ctx);
        if (api == nullptr)
            return -1;

        JSAtom atom = JS_GetModuleName(ctx, module);
        JSValue nameValue = JS_AtomToString(ctx, atom);
        const std::string name = toString(ctx, nameValue);
        JS_FreeValue(ctx, nameValue);
        JS_FreeAtom(ctx, atom);

        for (const auto &entry: api->moduleExports(name))
            JS_SetModuleExport(ctx, module, entry.first.c_str(), JS_DupValue(ctx, entry.second));
        return 0;
    }
}

bool ScriptApi::hasJoinSubscribers() {
    if (!JS_IsObject(mAdminHooks))
        return false;
    JSValue has = JS_GetPropertyStr(mContext, mAdminHooks, "hasJoin");
    JSValue result = JS_Call(mContext, has, mAdminHooks, 0, nullptr);
    JS_FreeValue(mContext, has);
    const bool subscribed = !JS_IsException(result) && JS_ToBool(mContext, result) == 1;
    JS_FreeValue(mContext, result);
    return subscribed;
}

bool ScriptApi::emitPlayerJoin(uint32_t token, const std::string &name, const std::string &persistentId) {
    if (!JS_IsObject(mAdminHooks))
        return false;
    JSValue emit = JS_GetPropertyStr(mContext, mAdminHooks, "emitJoin");
    JSValue args[3] = {JS_NewUint32(mContext, token), JS_NewString(mContext, name.c_str()),
                       JS_NewString(mContext, persistentId.c_str())};
    JSValue result = JS_Call(mContext, emit, mAdminHooks, 3, args);
    for (JSValue arg: args)
        JS_FreeValue(mContext, arg);
    JS_FreeValue(mContext, emit);
    if (JS_IsException(result)) {
        logPendingException("asyncPlayerJoin");
        return false;
    }
    const bool emitted = JS_ToBool(mContext, result) == 1;
    JS_FreeValue(mContext, result);
    return emitted;
}

JSValue ScriptApi::makePackSettingValue(const PackSetting &setting) {
    switch (setting.mType) {
        case PackSetting::Type::Boolean:
            return JS_NewBool(mContext, setting.mBoolean);
        case PackSetting::Type::Number:
            return JS_NewFloat64(mContext, setting.mNumber);
        case PackSetting::Type::String:
            return string(mContext, setting.mString);
        case PackSetting::Type::StringArray: {
            JSValue array = JS_NewArray(mContext);
            uint32_t index = 0;
            for (const std::string &option: setting.mStringArray)
                JS_SetPropertyUint32(mContext, array, index++, string(mContext, option));
            return array;
        }
    }
    return JS_UNDEFINED;
}

const PackSetting *ScriptApi::applyPackSetting(const std::string &name, const PackSettingValue &value) {
    auto setting = std::find_if(mPackSettings.begin(), mPackSettings.end(),
                                [&](const PackSetting &entry) { return entry.mName == name; });
    return setting != mPackSettings.end() && setting->apply(value) ? &*setting : nullptr;
}

void ScriptApi::refreshNetConfig() {
    const ScriptPackConfig &config = mHost.getScriptEngine().packConfigs().get(mScriptModuleUuid);
    if (config.allowsModule("@minecraft/server-net")) {
        mNetConfig = config.netConfig();
    } else {
        mNetConfig = ScriptNetModuleConfig();
        mNetConfig.mAllowedUris.emplace();
    }
}

ScriptNetService &ScriptApi::netService() {
    if (mNetService == nullptr)
        mNetService = std::make_unique<ScriptNetService>();
    return *mNetService;
}

JSValue ScriptApi::makeOpaque(std::unique_ptr<ScriptNative> data) {
    JSValue object = JS_NewObjectClass(mContext, (int) mNativeClassId);
    JS_SetOpaque(object, data.release());
    return object;
}

bool ScriptApi::emitPacketReceive(const char *packetId, size_t size, ServerPlayer *sender) {
    if (!mWantsPacketReceive || !JS_IsObject(mNetHooks))
        return false;
    // the closures run restricted, like every before event
    const ScriptPrivilege previous = mPrivilege;
    mPrivilege = ScriptPrivilege::Restricted;
    JSValue emit = JS_GetPropertyStr(mContext, mNetHooks, "emitReceive");
    JSValue args[3] = {JS_NewString(mContext, packetId), JS_NewFloat64(mContext, (double) size),
                       sender == nullptr ? JS_UNDEFINED : makePlayer(*sender)};
    JSValue result = JS_Call(mContext, emit, mNetHooks, 3, args);
    for (JSValue arg: args)
        JS_FreeValue(mContext, arg);
    JS_FreeValue(mContext, emit);
    mPrivilege = previous;
    if (JS_IsException(result)) {
        logPendingException("packetReceive");
        return false;
    }
    const bool cancelled = JS_ToBool(mContext, result) == 1;
    JS_FreeValue(mContext, result);
    return cancelled;
}

bool ScriptApi::emitPacketSend(const char *packetId, const std::vector<ServerPlayer *> &recipients) {
    if (!mWantsPacketSend || !JS_IsObject(mNetHooks))
        return false;
    const ScriptPrivilege previous = mPrivilege;
    mPrivilege = ScriptPrivilege::Restricted;
    JSValue emit = JS_GetPropertyStr(mContext, mNetHooks, "emitSend");
    JSValue list = JS_NewArray(mContext);
    for (size_t index = 0; index < recipients.size(); ++index)
        JS_SetPropertyUint32(mContext, list, (uint32_t) index,
                             recipients[index] == nullptr ? JS_UNDEFINED : makePlayer(*recipients[index]));
    JSValue args[2] = {JS_NewString(mContext, packetId), list};
    JSValue result = JS_Call(mContext, emit, mNetHooks, 2, args);
    for (JSValue arg: args)
        JS_FreeValue(mContext, arg);
    JS_FreeValue(mContext, emit);
    mPrivilege = previous;
    if (JS_IsException(result)) {
        logPendingException("packetSend");
        return false;
    }
    const bool cancelled = JS_ToBool(mContext, result) == 1;
    JS_FreeValue(mContext, result);
    return cancelled;
}
