#include "World/Actor/Definition/Molang.h"

#include "World/Actor/ActorPropertyStore.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

namespace {
    const char *const QUERY_PREFIX = "query.";
    const char *const QUERY_SHORT_PREFIX = "q.";

    std::mt19937 &molangRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    std::string lower(std::string value) {
        for (char &c: value)
            c = (char) std::tolower((unsigned char) c);
        return value;
    }

    bool equals(const MolangValue &left, const MolangValue &right) {
        if (left.mIsString || right.mIsString)
            return left.mIsString == right.mIsString && left.mString == right.mString;
        return left.mNumber == right.mNumber;
    }

    class Parser {
    public:
        Parser(const std::string &source, const Actor *actor, const MolangContext &context)
                : mSource(source), mActor(actor), mContext(context) {}

        MolangValue parse() {
            if (mContext.mVariables == nullptr)
                return _ternary();

            MolangValue value;
            do {
                _skipWhitespace();
                if (_accept("return "))
                    return _ternary();

                const size_t begin = mPosition;
                std::string name = _readName();
                _skipWhitespace();
                const std::string variable = _variableName(name);
                if ((!variable.empty() || name.starts_with("temp.") || name.starts_with("t."))
                    && mSource.compare(mPosition, 2, "==") != 0 && _accept("=")) {
                    value = _ternary();
                    if (!variable.empty())
                        (*mContext.mVariables)[variable] = value;
                    else
                        mTemporary[_temporaryName(name)] = value;
                } else {
                    mPosition = begin;
                    value = _ternary();
                }
            } while (_accept(";") && mPosition < mSource.size());
            return value;
        }

    private:
        void _skipWhitespace() {
            while (mPosition < mSource.size() && std::isspace((unsigned char) mSource[mPosition]))
                mPosition++;
        }

        bool _accept(const char *token) {
            _skipWhitespace();
            const size_t length = std::char_traits<char>::length(token);
            if (mSource.compare(mPosition, length, token) != 0)
                return false;

            mPosition += length;
            return true;
        }

        bool _peek(char token) {
            _skipWhitespace();
            return mPosition < mSource.size() && mSource[mPosition] == token;
        }

        MolangValue _branch(bool active, MolangValue (Parser::*parse)()) {
            const bool saved = mEvaluate;
            mEvaluate = saved && active;
            MolangValue value = (this->*parse)();
            mEvaluate = saved;
            return value;
        }

        MolangValue _ternary() {
            MolangValue condition = _or();
            if (!_accept("?"))
                return condition;

            const bool takeTrue = condition.isTrue();
            MolangValue whenTrue = _branch(takeTrue, &Parser::_ternary);
            MolangValue whenFalse;
            if (_accept(":"))
                whenFalse = _branch(!takeTrue, &Parser::_ternary);
            return takeTrue ? whenTrue : whenFalse;
        }

        MolangValue _or() {
            MolangValue left = _and();
            while (_accept("||")) {
                const bool value = left.isTrue();
                const MolangValue right = _branch(!value, &Parser::_and);
                left = MolangValue::ofNumber(value || right.isTrue());
            }
            return left;
        }

        MolangValue _and() {
            MolangValue left = _equality();
            while (_accept("&&")) {
                const bool value = left.isTrue();
                const MolangValue right = _branch(value, &Parser::_equality);
                left = MolangValue::ofNumber(value && right.isTrue());
            }
            return left;
        }

        MolangValue _equality() {
            MolangValue left = _comparison();
            while (true) {
                if (_accept("==")) {
                    left = MolangValue::ofNumber(equals(left, _comparison()) ? 1.0 : 0.0);
                } else if (_accept("!=")) {
                    left = MolangValue::ofNumber(equals(left, _comparison()) ? 0.0 : 1.0);
                } else {
                    return left;
                }
            }
        }

        MolangValue _comparison() {
            MolangValue left = _additive();
            while (true) {
                if (_accept("<=")) {
                    left = MolangValue::ofNumber(left.mNumber <= _additive().mNumber ? 1.0 : 0.0);
                } else if (_accept(">=")) {
                    left = MolangValue::ofNumber(left.mNumber >= _additive().mNumber ? 1.0 : 0.0);
                } else if (_accept("<")) {
                    left = MolangValue::ofNumber(left.mNumber < _additive().mNumber ? 1.0 : 0.0);
                } else if (_accept(">")) {
                    left = MolangValue::ofNumber(left.mNumber > _additive().mNumber ? 1.0 : 0.0);
                } else {
                    return left;
                }
            }
        }

        MolangValue _additive() {
            MolangValue left = _multiplicative();
            while (true) {
                if (_accept("+")) {
                    left = MolangValue::ofNumber(left.mNumber + _multiplicative().mNumber);
                } else if (_accept("-")) {
                    left = MolangValue::ofNumber(left.mNumber - _multiplicative().mNumber);
                } else {
                    return left;
                }
            }
        }

        MolangValue _multiplicative() {
            MolangValue left = _unary();
            while (true) {
                if (_accept("*")) {
                    left = MolangValue::ofNumber(left.mNumber * _unary().mNumber);
                } else if (_accept("/")) {
                    const double divisor = _unary().mNumber;
                    left = MolangValue::ofNumber(divisor == 0.0 ? 0.0 : left.mNumber / divisor);
                } else {
                    return left;
                }
            }
        }

        MolangValue _unary() {
            if (_accept("!"))
                return MolangValue::ofNumber(_unary().isTrue() ? 0.0 : 1.0);
            if (_accept("-"))
                return MolangValue::ofNumber(-_unary().mNumber);
            return _primary();
        }

        MolangValue _primary() {
            _skipWhitespace();
            if (mPosition >= mSource.size())
                return MolangValue::ofNumber(0.0);

            if (_accept("(")) {
                MolangValue value = _ternary();
                _accept(")");
                return value;
            }

            const char current = mSource[mPosition];
            if (current == '\'')
                return _string();
            if (std::isdigit((unsigned char) current) || current == '.')
                return _number();
            if (std::isalpha((unsigned char) current) || current == '_')
                return _identifier();

            mPosition++;
            return MolangValue::ofNumber(0.0);
        }

        MolangValue _string() {
            const size_t start = ++mPosition;
            while (mPosition < mSource.size() && mSource[mPosition] != '\'')
                mPosition++;

            std::string value = mSource.substr(start, mPosition - start);
            if (mPosition < mSource.size())
                mPosition++;
            return MolangValue::ofString(std::move(value));
        }

        MolangValue _number() {
            const size_t start = mPosition;
            while (mPosition < mSource.size()
                   && (std::isdigit((unsigned char) mSource[mPosition]) || mSource[mPosition] == '.'))
                mPosition++;

            const double value = std::strtod(mSource.substr(start, mPosition - start).c_str(), nullptr);
            if (mPosition < mSource.size() && (mSource[mPosition] == 'f' || mSource[mPosition] == 'F'))
                mPosition++;
            return MolangValue::ofNumber(value);
        }

        static std::string _variableName(const std::string &name) {
            if (name.starts_with("variable."))
                return name.substr(9);
            return name.starts_with("v.") ? name.substr(2) : std::string();
        }

        static std::string _temporaryName(const std::string &name) {
            return name.starts_with("temp.") ? name.substr(5) : name.substr(2);
        }

        std::string _readName() {
            const size_t start = mPosition;
            while (mPosition < mSource.size()
                   && (std::isalnum((unsigned char) mSource[mPosition]) || mSource[mPosition] == '_'
                       || mSource[mPosition] == '.'))
                mPosition++;

            return lower(mSource.substr(start, mPosition - start));
        }

        MolangValue _identifier() {
            const std::string name = _readName();
            if (name == "true")
                return MolangValue::ofNumber(1.0);
            if (name == "false")
                return MolangValue::ofNumber(0.0);

            std::vector<MolangValue> arguments;
            if (_accept("(")) {
                if (!_accept(")")) {
                    do {
                        arguments.push_back(_ternary());
                    } while (_accept(","));
                    _accept(")");
                }
            }

            return _call(name, arguments);
        }

        static double _argument(const std::vector<MolangValue> &arguments, size_t index) {
            return index < arguments.size() ? arguments[index].mNumber : 0.0;
        }

        MolangValue _call(const std::string &name, const std::vector<MolangValue> &arguments) const {
            if (!mEvaluate)
                return {};
            if (mContext.mVariables != nullptr) {
                const std::string variable = _variableName(name);
                if (!variable.empty()) {
                    const auto found = mContext.mVariables->find(variable);
                    return found == mContext.mVariables->end() ? MolangValue{} : found->second;
                }
                if (name.starts_with("temp.") || name.starts_with("t.")) {
                    const auto found = mTemporary.find(_temporaryName(name));
                    return found == mTemporary.end() ? MolangValue{} : found->second;
                }
            }
            std::string query;
            if (name.rfind(QUERY_PREFIX, 0) == 0)
                query = name.substr(std::char_traits<char>::length(QUERY_PREFIX));
            else if (name.rfind(QUERY_SHORT_PREFIX, 0) == 0)
                query = name.substr(std::char_traits<char>::length(QUERY_SHORT_PREFIX));

            if (!query.empty())
                return _query(query, arguments);

            if (name.starts_with("math.")) {
                constexpr double RADIANS = std::numbers::pi / 180.0;
                const double a = _argument(arguments, 0);
                const double b = _argument(arguments, 1);
                const double t = _argument(arguments, 2);
                const auto minAngle = [](double value) {
                    const double wrapped = std::fmod(value, 360.0);
                    return wrapped >= 180.0 ? wrapped - 360.0 : wrapped < -180.0 ? wrapped + 360.0 : wrapped;
                };
                if (name == "math.pi")
                    return MolangValue::ofNumber(std::numbers::pi);
                if (name == "math.sin")
                    return MolangValue::ofNumber(std::sin(a * RADIANS));
                if (name == "math.cos")
                    return MolangValue::ofNumber(std::cos(a * RADIANS));
                if (name == "math.atan2")
                    return MolangValue::ofNumber(std::atan2(a, b) / RADIANS);
                if (name == "math.min_angle")
                    return MolangValue::ofNumber(minAngle(a));
                if (name == "math.sqrt")
                    return MolangValue::ofNumber(a >= 0.0 ? std::sqrt(a) : 0.0);
                if (name == "math.pow")
                    return MolangValue::ofNumber(std::pow(a, b));
                if (name == "math.exp")
                    return MolangValue::ofNumber(std::exp(a));
                if (name == "math.ln")
                    return MolangValue::ofNumber(a > 0.0 ? std::log(a) : 0.0);
                if (name == "math.lerp")
                    return MolangValue::ofNumber(std::lerp(a, b, t));
                if (name == "math.lerprotate")
                    return MolangValue::ofNumber(a + minAngle(b - a) * t);
                if (name == "math.hermite_blend")
                    return MolangValue::ofNumber(a * a * (3.0 - 2.0 * a));
            }
            if (name == "math.clamp")
                return MolangValue::ofNumber(
                        std::min(std::max(_argument(arguments, 0), _argument(arguments, 1)), _argument(arguments, 2)));
            if (name == "math.min")
                return MolangValue::ofNumber(std::min(_argument(arguments, 0), _argument(arguments, 1)));
            if (name == "math.max")
                return MolangValue::ofNumber(std::max(_argument(arguments, 0), _argument(arguments, 1)));
            if (name == "math.abs")
                return MolangValue::ofNumber(std::fabs(_argument(arguments, 0)));
            if (name == "math.floor")
                return MolangValue::ofNumber(std::floor(_argument(arguments, 0)));
            if (name == "math.ceil")
                return MolangValue::ofNumber(std::ceil(_argument(arguments, 0)));
            if (name == "math.round")
                return MolangValue::ofNumber(std::round(_argument(arguments, 0)));
            if (name == "math.trunc")
                return MolangValue::ofNumber(std::trunc(_argument(arguments, 0)));
            if (name == "math.mod") {
                const double divisor = _argument(arguments, 1);
                return MolangValue::ofNumber(divisor == 0.0 ? 0.0 : std::fmod(_argument(arguments, 0), divisor));
            }
            if (name == "math.random") {
                const double low = _argument(arguments, 0);
                const double high = _argument(arguments, 1);
                return MolangValue::ofNumber(
                        high <= low ? low : std::uniform_real_distribution<double>(low, high)(molangRandom()));
            }
            if (name == "math.die_roll") {
                const double count = std::round(_argument(arguments, 0));
                const int64_t rolls = std::isfinite(count) ? (int64_t) std::clamp(count, 0.0, 4096.0) : 0;
                const double low = _argument(arguments, 1);
                const double high = _argument(arguments, 2);
                double total = 0.0;
                for (int64_t roll = 0; roll < rolls; ++roll)
                    total += high <= low ? low : std::uniform_real_distribution<double>(low, high)(molangRandom());
                return MolangValue::ofNumber(total);
            }
            if (name == "math.random_integer") {
                const int64_t low = (int64_t) std::round(_argument(arguments, 0));
                const int64_t high = (int64_t) std::round(_argument(arguments, 1));
                return MolangValue::ofNumber(
                        high <= low ? (double) low
                                    : (double) std::uniform_int_distribution<int64_t>(low, high)(molangRandom()));
            }

            return MolangValue::ofNumber(0.0);
        }

        MolangValue _query(const std::string &query, const std::vector<MolangValue> &arguments) const {
            const std::string argument = arguments.empty() ? std::string() : arguments.front().mString;

            if (query == "block_state")
                return _blockState(argument);
            if (mContext.mHasTag && (query == "any_tag" || query == "all_tags")) {
                const bool all = query == "all_tags";
                for (const MolangValue &tag: arguments) {
                    if ((tag.mIsString && mContext.mHasTag(tag.mString)) != all)
                        return MolangValue::ofNumber(!all);
                }
                return MolangValue::ofNumber(all && !arguments.empty());
            }
            if (mActor == nullptr)
                return MolangValue::ofNumber(0.0);

            if (query == "anim_time")
                return MolangValue::ofNumber(mContext.mAnimationTime);
            if (query == "delta_time")
                return MolangValue::ofNumber(1.0 / 20.0);
            if (query == "state_time")
                return MolangValue::ofNumber(mContext.mStateTime);
            if (query == "any_animation_finished")
                return MolangValue::ofNumber(mContext.mAnyAnimationFinished);
            if (query == "all_animations_finished")
                return MolangValue::ofNumber(mContext.mAllAnimationsFinished);
            if (query == "life_time") {
                const auto *serverActor = dynamic_cast<const ServerActor *>(mActor);
                return MolangValue::ofNumber(serverActor == nullptr ? 0.0 : serverActor->getLifetimeTicks() / 20.0);
            }
            if (query == "is_on_ground")
                return MolangValue::ofNumber(mActor->isOnGround());
            if (query == "is_alive")
                return MolangValue::ofNumber(mActor->isAlive());
            if (query == "health")
                return MolangValue::ofNumber(mActor->getHealth());
            if (query == "max_health")
                return MolangValue::ofNumber(mActor->getMaxHealth());
            if (query == "ground_speed" || query == "is_moving") {
                const auto &motion = mActor->getMotion();
                const double speed = std::hypot(motion.x, motion.z) * 20.0;
                return MolangValue::ofNumber(query == "ground_speed" ? speed : speed > 0.0);
            }
            if (query == "property")
                return _property(argument);

            if (query == "has_property")
                return MolangValue::ofNumber(ActorPropertyStore::of(*mActor).find(argument) != nullptr ? 1.0 : 0.0);

            const MobActor *mob = dynamic_cast<const MobActor *>(mActor);
            const ServerPlayer *player = dynamic_cast<const ServerPlayer *>(mActor);
            if (query == "has_any_family") {
                static const std::vector<std::string> PLAYER_FAMILIES = {"player"};
                static const std::vector<std::string> NO_FAMILIES;
                const std::vector<std::string> &families = player != nullptr ? PLAYER_FAMILIES
                                                           : mob != nullptr  ? mob->getTypeFamilies()
                                                                             : NO_FAMILIES;
                for (const MolangValue &family: arguments) {
                    if (std::find(families.begin(), families.end(), family.mString) != families.end())
                        return MolangValue::ofNumber(1.0);
                }
                return MolangValue::ofNumber(0.0);
            }

            if (query == "had_component_group")
                return MolangValue::ofNumber((mob != nullptr && mob->hasComponentGroup(argument))
                                                             || (player != nullptr
                                                                 && player->getDefinition().hasComponentGroup(argument))
                                                     ? 1.0
                                                     : 0.0);

            if (query == "last_hit_by_player")
                return MolangValue::ofNumber(mContext.mLastHitByPlayer ? 1.0 : 0.0);

            if (query == "player_level")
                return MolangValue::ofNumber(player != nullptr ? (double) player->getExperience().getXpLevel()
                                                               : (double) mContext.mPlayerLevel);

            if (query == "is_baby")
                return MolangValue::ofNumber(mob != nullptr && mob->getComponent("minecraft:is_baby") != nullptr ? 1.0
                                                                                                                 : 0.0);

            if (query == "anger_level")
                return MolangValue::ofNumber(mob == nullptr ? 0.0 : (double) mob->getAngerLevel().getLevel());

            if (query == "variant")
                return MolangValue::ofNumber(mob == nullptr ? 0.0 : (double) mob->getVariant());

            if (query == "equipment_count")
                return MolangValue::ofNumber(mob == nullptr ? 0.0 : (double) mob->getEquipment().getArmorCount());

            return MolangValue::ofNumber(0.0);
        }

        MolangValue _property(const std::string &name) const {
            const ActorPropertyStore properties = ActorPropertyStore::of(*mActor);
            const ActorPropertyDescription *descriptor = properties.find(name);
            if (descriptor == nullptr)
                return MolangValue::ofNumber(0.0);

            if (descriptor->mType == ActorPropertyDescription::Type::Float)
                return MolangValue::ofNumber(properties.mValues->getFloat(name, descriptor->mDefaultFloat));

            const int32_t value = properties.mValues->getInt(name, descriptor->mDefaultInt);
            if (descriptor->mType != ActorPropertyDescription::Type::Enum)
                return MolangValue::ofNumber((double) value);

            if (value >= 0 && value < (int32_t) descriptor->mEnumValues.size())
                return MolangValue::ofString(descriptor->mEnumValues[(size_t) value]);
            return MolangValue::ofString(std::string());
        }

        // booleans read as 1 and 0, like the game's block states
        MolangValue _blockState(const std::string &name) const {
            const Tag *value = mContext.mBlockStates == nullptr ? nullptr : mContext.mBlockStates->get(name);
            if (value == nullptr)
                return MolangValue::ofNumber(0.0);
            switch (value->getType()) {
                case Tag::Type::String:
                    return MolangValue::ofString(value->asString());
                case Tag::Type::Byte:
                    return MolangValue::ofNumber((double) value->asByte());
                case Tag::Type::Int:
                    return MolangValue::ofNumber((double) value->asInt());
                default:
                    return MolangValue::ofNumber(0.0);
            }
        }

        const std::string &mSource;
        const Actor *mActor;
        const MolangContext &mContext;
        bool mEvaluate = true;
        std::unordered_map<std::string, MolangValue> mTemporary;
        size_t mPosition = 0;
    };
}

MolangValue MolangValue::ofNumber(double number) {
    MolangValue value;
    value.mNumber = number;
    return value;
}

MolangValue MolangValue::ofString(std::string string) {
    MolangValue value;
    value.mString = std::move(string);
    value.mIsString = true;
    return value;
}

bool MolangValue::isTrue() const {
    return mIsString ? !mString.empty() : mNumber != 0.0;
}

MolangValue Molang::evaluate(const std::string &expression, const Actor &actor) {
    return evaluate(expression, actor, MolangContext());
}

MolangValue Molang::evaluate(const std::string &expression, const Actor &actor, const MolangContext &context) {
    Parser parser(expression, &actor, context);
    return parser.parse();
}

bool Molang::matchesTags(const std::string &expression, std::function<bool(const std::string &)> hasTag) {
    MolangContext context;
    context.mHasTag = std::move(hasTag);
    return Parser(expression, nullptr, context).parse().isTrue();
}

MolangValue Molang::evaluateForBlock(const std::string &expression, const Tag &states) {
    MolangContext context;
    context.mBlockStates = &states;
    Parser parser(expression, nullptr, context);
    return parser.parse();
}
