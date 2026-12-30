#include "Server/Commands/EffectCommand.h"

#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>

namespace {
    const char *const FOREVER = "infinite";
    const char *const CLEAR = "clear";
    const int MAX_SECONDS = 1000000;

    // these three last as many ticks as the command names seconds
    bool lastsTicks(MobEffectId id) {
        return id == MobEffectId::InstantHealth || id == MobEffectId::InstantDamage || id == MobEffectId::Saturation;
    }

    bool parseInteger(const std::string &value, int &out) {
        if (value.empty())
            return false;
        char *end = nullptr;
        const long parsed = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str() || *end != '\0' || parsed < INT_MIN || parsed > INT_MAX)
            return false;
        out = (int) parsed;
        return true;
    }

    bool parseBoolean(const std::string &value, bool &out) {
        std::string lowered = value;
        for (char &c: lowered)
            c = (char) std::tolower((unsigned char) c);
        if (lowered == "true" || lowered == "1") {
            out = true;
            return true;
        }
        if (lowered == "false" || lowered == "0") {
            out = false;
            return true;
        }
        return false;
    }
}

EffectCommand::EffectCommand(ServerNetworkHandler &handler)
        : Command("effect", "commands.effect.description",
                  "/effect <player> <effect|clear> [seconds|infinite] [amplifier] [hideParticles]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> EffectCommand::getOverloads() const {
    std::vector<std::string> effects;
    for (int id = 1; id <= MAX_MOB_EFFECT_ID; id++) {
        if (isKnownMobEffect(id))
            effects.push_back(getMobEffectName((MobEffectId) id));
    }
    const CommandParamData player = makePlayerParameter("player");
    const CommandParamData effect = makeEnumParameter("effect", "MobEffect", effects);
    const CommandParamData seconds = makeTypedParameter("seconds", CommandParamType::Int, true);
    const CommandParamData infinite = makeEnumParameter("infinite", "InfiniteEffectDuration", {FOREVER});
    const CommandParamData amplifier = makeTypedParameter("amplifier", CommandParamType::Int, true);
    const CommandParamData hideParticles = makeEnumParameter("hideParticles", "Boolean", {"true", "false"}, true);
    const CommandParamData clear = makeEnumParameter("clear", "ClearEffects", {CLEAR});
    CommandParamData cleared = effect;
    cleared.mOptional = true;

    std::vector<CommandOverloadData> overloads(3);
    overloads[0].mParameters = {player, effect, seconds, amplifier, hideParticles};
    overloads[1].mParameters = {player, effect, infinite, amplifier, hideParticles};
    overloads[2].mParameters = {player, clear, cleared};
    return overloads;
}

bool EffectCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.size() < 2) {
        sendUsageError(sender);
        return false;
    }

    // any entity the selector names, as the game's target parameter takes: players first
    std::vector<Actor *> targets;
    for (ServerPlayer *player: mHandler.resolveTargets(sender, arguments[0]))
        targets.push_back(player);
    for (ServerActor *actor: mHandler.resolveActorTargets(sender, arguments[0]))
        targets.push_back(actor);
    if (targets.empty()) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    // zero seconds of an effect take it away
    int asked = 0;
    const bool zeroSeconds = arguments[1] != CLEAR && arguments.size() > 2 && parseInteger(arguments[2], asked)
                             && asked == 0;
    if (arguments[1] == CLEAR || zeroSeconds) {
        MobEffectId only;
        const std::string &named = zeroSeconds ? arguments[1] : arguments.size() > 2 ? arguments[2] : arguments[1];
        const bool clearOne = (zeroSeconds || arguments.size() > 2) && parseMobEffect(named, only);
        if ((zeroSeconds || arguments.size() > 2) && !clearOne) {
            sender.sendTranslation("commands.effect.notFound", {named});
            return false;
        }

        int removed = 0;
        for (Actor *target: targets) {
            if (clearOne) {
                removed += target->removeEffect(only) ? 1 : 0;
            } else {
                for (int id = 1; id <= MAX_MOB_EFFECT_ID; id++)
                    removed += target->removeEffect((MobEffectId) id) ? 1 : 0;
            }
        }
        if (removed == 0) {
            sender.sendTranslation(
                    clearOne ? "commands.effect.failure.notActive" : "commands.effect.failure.notActive.all",
                    clearOne ? std::vector<std::string>{getMobEffectName(only), targets.front()->getName()}
                             : std::vector<std::string>{targets.front()->getName()});
        } else {
            sender.sendTranslation(
                    clearOne ? "commands.effect.success.removed" : "commands.effect.success.removed.all",
                    clearOne ? std::vector<std::string>{getMobEffectName(only), targets.front()->getName()}
                             : std::vector<std::string>{targets.front()->getName()});
        }
        return removed != 0;
    }

    MobEffectId id;
    if (!parseMobEffect(arguments[1], id)) {
        sender.sendTranslation("commands.effect.notFound", {arguments[1]});
        return false;
    }

    int seconds = 30;
    int amplifier = 0;
    bool hidden = false;
    bool infinite = false;
    if (arguments.size() > 2) {
        if (arguments[2] == FOREVER) {
            infinite = true;
        } else if (!parseInteger(arguments[2], seconds) || seconds < 1) {
            sendUsageError(sender);
            return false;
        }
    }
    if (arguments.size() > 3 && (!parseInteger(arguments[3], amplifier) || amplifier < 0 || amplifier > 255)) {
        sendUsageError(sender);
        return false;
    }
    if (arguments.size() > 4 && !parseBoolean(arguments[4], hidden)) {
        sendUsageError(sender);
        return false;
    }

    MobEffectInstance instance;
    instance.mId = id;
    seconds = std::min(seconds, MAX_SECONDS);
    instance.mDuration = infinite ? -1 : lastsTicks(id) ? seconds : seconds * 20;
    instance.mInfinite = infinite;
    instance.mAmplifier = amplifier;
    instance.mParticles = !hidden;

    int applied = 0;
    for (Actor *target: targets)
        applied += target->addEffect(instance) ? 1 : 0;

    if (applied == 0) {
        sender.sendTranslation("commands.effect.failure.notActive", {getMobEffectName(id), targets.front()->getName()});
    } else if (infinite) {
        sender.sendTranslation("commands.effect.success.infinite",
                               {getMobEffectName(id), std::to_string(amplifier), targets.front()->getName()});
    } else {
        sender.sendTranslation("commands.effect.success", {getMobEffectName(id), std::to_string(amplifier),
                                                           targets.front()->getName(), std::to_string(seconds)});
    }
    return applied != 0;
}
