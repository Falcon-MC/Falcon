#include "Scripting/Binding/ScriptTypes.h"

#include "Scripting/Binding/ScriptApi.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>

using ScriptValues::toString;

namespace {
    struct ScriptTypesEntry {
        const char *mName;
        const char *mStable1;
        const char *mStable2;
        // nullptr: as in 2.x
        const char *mBeta;
    };

#include "ScriptTypes.inc"

    using Kind = ScriptType::Kind;

    const char *declarationOf(const ScriptTypesEntry &entry, ScriptApiTrack track) {
        if (track == ScriptApiTrack::Stable1)
            return entry.mStable1;
        if (track == ScriptApiTrack::Beta && entry.mBeta != nullptr)
            return entry.mBeta;
        return entry.mStable2;
    }

    // the tables write a type with a letter: b boolean, s string, i u h c l f d numbers, ?T optional, *T array, {T map,
    // (TT) one of, @N; class, %N; interface, $N; enum, !N; closure, ~N; generator. A parameter is name:type, its bounds
    // in [min,max] or <length>, and = when it has a default
    class Parser {
    public:
        explicit Parser(const char *text) : mText(text) {}

        ScriptParameters parameters() {
            ScriptParameters list;
            while (*mText != '\0') {
                if (*mText == ' ') {
                    ++mText;
                    continue;
                }
                ScriptParameter parameter;
                parameter.mName = _until(':');
                parameter.mType = _type();
                if (*mText == '[') {
                    ++mText;
                    _bound(_until(','), parameter.mHasMin, parameter.mMin);
                    _bound(_until(']'), parameter.mHasMax, parameter.mMax);
                } else if (*mText == '<') {
                    ++mText;
                    parameter.mMaxLength = (uint32_t) std::atoi(_until('>').c_str());
                }
                if (*mText == '=') {
                    ++mText;
                    parameter.mHasDefault = true;
                }
                list.push_back(std::move(parameter));
            }
            return list;
        }

    private:
        std::string _until(char end) {
            const char *start = mText;
            while (*mText != '\0' && *mText != end)
                ++mText;
            std::string word(start, mText);
            if (*mText != '\0')
                ++mText;
            return word;
        }

        static void _bound(const std::string &text, bool &has, double &value) {
            has = !text.empty();
            value = has ? std::atof(text.c_str()) : 0;
        }

        static ScriptType _named(Kind kind, std::string name) {
            ScriptType type;
            type.mKind = kind;
            type.mText = name;
            type.mName = std::move(name);
            return type;
        }

        static ScriptType _plain(Kind kind, const char *text) {
            ScriptType type;
            type.mKind = kind;
            type.mText = text;
            return type;
        }

        ScriptType _type() {
            const char letter = *mText;
            if (letter != '\0')
                ++mText;
            switch (letter) {
                case 'b':
                    return _plain(Kind::Boolean, "boolean");
                case 's':
                    return _plain(Kind::String, "string");
                case 'i':
                    return _plain(Kind::Int32, "number");
                case 'u':
                    return _plain(Kind::Uint32, "number");
                case 'h':
                    return _plain(Kind::Uint16, "number");
                case 'c':
                    return _plain(Kind::Uint8, "number");
                case 'l':
                    return _plain(Kind::Int64, "number");
                case 'f':
                    return _plain(Kind::Float, "number");
                case 'd':
                    return _plain(Kind::Double, "number");
                case '@':
                    return _named(Kind::Class, _until(';'));
                case '%':
                    return _named(Kind::Interface, _until(';'));
                case '$':
                    return _named(Kind::Enum, _until(';'));
                case '!':
                    return _named(Kind::Closure, _until(';'));
                case '~':
                    return _named(Kind::Generator, _until(';'));
                case '^':
                    return _named(Kind::Any, _until(';'));
                case '?': {
                    ScriptType type;
                    type.mKind = Kind::Optional;
                    type.mInner.push_back(_type());
                    type.mText = type.mInner[0].mText + " | undefined";
                    return type;
                }
                case '*': {
                    ScriptType type;
                    type.mKind = Kind::Array;
                    type.mInner.push_back(_type());
                    const std::string &element = type.mInner[0].mText;
                    type.mText = element.find('|') == std::string::npos ? element + "[]" : "(" + element + ")[]";
                    return type;
                }
                case '{': {
                    ScriptType type;
                    type.mKind = Kind::Map;
                    type.mInner.push_back(_type());
                    type.mText = "[key: string]: " + type.mInner[0].mText;
                    return type;
                }
                case '(': {
                    ScriptType type;
                    type.mKind = Kind::Variant;
                    while (*mText != ')' && *mText != '\0') {
                        type.mInner.push_back(_type());
                        type.mText += (type.mText.empty() ? "" : " | ") + type.mInner.back().mText;
                    }
                    if (*mText != '\0')
                        ++mText;
                    return type;
                }
                default:
                    return {};
            }
        }

        const char *mText;
    };

    // one kind of table, parsed when a script first needs an entry; kept for the life of the server
    template<typename Parsed>
    class Table {
    public:
        template<size_t Size>
        explicit Table(const ScriptTypesEntry (&entries)[Size], Parsed (*parse)(const char *)) : mParse(parse) {
            for (const ScriptTypesEntry &entry: entries)
                mEntries.emplace(entry.mName, &entry);
        }

        const Parsed *find(const std::string &name, ScriptApiTrack track) {
            const auto entry = mEntries.find(name);
            if (entry == mEntries.end())
                return nullptr;
            const char *declaration = declarationOf(*entry->second, track);
            if (declaration == nullptr)
                return nullptr;
            const std::lock_guard<std::mutex> lock(mMutex);
            std::unique_ptr<Parsed> &parsed = mParsed[declaration];
            if (parsed == nullptr)
                parsed = std::make_unique<Parsed>(mParse(declaration));
            return parsed.get();
        }

    private:
        Parsed (*mParse)(const char *);
        std::unordered_map<std::string_view, const ScriptTypesEntry *> mEntries;
        std::unordered_map<const char *, std::unique_ptr<Parsed>> mParsed;
        std::mutex mMutex;
    };

    ScriptParameters parseParameters(const char *declaration) {
        return Parser(declaration).parameters();
    }

    // "Water|Lava", numbers after a '#'
    std::vector<std::string> parseValues(const char *declaration) {
        std::vector<std::string> values;
        std::string word;
        for (const char *at = declaration;; ++at) {
            if (*at == '|' || *at == '\0') {
                values.push_back(std::move(word));
                word.clear();
                if (*at == '\0')
                    return values;
            } else {
                word += *at;
            }
        }
    }

    Table<ScriptParameters> &argumentTable() {
        static Table<ScriptParameters> table(SCRIPT_ARGUMENTS, parseParameters);
        return table;
    }

    Table<ScriptParameters> &setterTable() {
        static Table<ScriptParameters> table(SCRIPT_SETTERS, parseParameters);
        return table;
    }

    template<typename Parsed>
    const Parsed *findShared(Table<Parsed> &table, const ScriptApi &api, const std::string &name) {
        static const char *MODULES[] = {"server:", "ui:", "gametest:", "net:", "admin:", "debug:", "diagnostics:",
                                        "graphics:"};
        for (const char *module: MODULES) {
            const ScriptApiTrack track = std::strcmp(module, "ui:") == 0 ? api.uiSurface().track()
                                                                         : api.surface().track();
            const Parsed *found = table.find(module + name, track);
            // the modules that only exist as a beta are declared nowhere else
            if (found == nullptr && std::strcmp(module, "server:") != 0)
                found = table.find(module + name, ScriptApiTrack::Beta);
            if (found != nullptr)
                return found;
        }
        return nullptr;
    }

    const ScriptParameters *interfaceOf(const ScriptApi &api, const std::string &name) {
        static Table<ScriptParameters> table(SCRIPT_INTERFACES, parseParameters);
        return findShared(table, api, name);
    }

    const std::vector<std::string> *enumOf(const ScriptApi &api, const std::string &name) {
        static Table<std::vector<std::string>> table(SCRIPT_ENUM_VALUES, parseValues);
        return findShared(table, api, name);
    }

    const char *const MISMATCH = "Native type conversion failed.";
    const char *const NO_HANDLE = "Object did not have a native handle.";
    const char *const INVALID_HANDLE = "Object has an invalid native handle.";

    enum class Handle : uint8_t { None, Invalid, Mismatch, Absent };

    // what the game says of an object of each JavaScript class where it expects something else
    Handle handleOf(JSContext *ctx, JSValueConst value) {
        if (JS_IsPromise(value) || JS_IsError(ctx, value) || JS_GetTypedArrayType(value) >= 0)
            return Handle::Mismatch;
        if (JS_IsMap(value) || JS_IsRegExp(value) || JS_IsArrayBuffer(value) || JS_IsProxy(value))
            return Handle::Invalid;

        static std::unordered_map<JSClassID, Handle> classes;
        if (classes.empty()) {
            static const char SAMPLES[] = "[new Number(0), new Boolean(false), (function* () {})(), new String(''), "
                                          "Object(Symbol()), [][Symbol.iterator](), ''[Symbol.iterator](), new Set(), "
                                          "new Map().keys(), new Set().keys(), new WeakMap(), new WeakSet()]";
            JSValue samples = JS_Eval(ctx, SAMPLES, std::strlen(SAMPLES), "<samples>", JS_EVAL_TYPE_GLOBAL);
            for (uint32_t index = 0; index < 12 && !JS_IsException(samples); ++index) {
                JSValue sample = JS_GetPropertyUint32(ctx, samples, index);
                classes.emplace(JS_GetClassID(sample), index < 2    ? Handle::Absent
                                                       : index == 2 ? Handle::Mismatch
                                                                    : Handle::Invalid);
                JS_FreeValue(ctx, sample);
            }
            JS_FreeValue(ctx, samples);
        }
        const auto found = classes.find(JS_GetClassID(value));
        return found == classes.end() ? Handle::None : found->second;
    }

    std::string formatNumber(double value) {
        char text[64];
        if (value == std::trunc(value) && value >= INT32_MIN && value <= INT32_MAX)
            std::snprintf(text, sizeof text, "%d", (int) value);
        else
            std::snprintf(text, sizeof text, "%.2f", value);
        return text;
    }

    // the value of a property goes through a stream: six digits
    std::string formatShort(double value) {
        char text[64];
        if (value == std::trunc(value) && std::fabs(value) < 1e6)
            return formatNumber(value);
        std::snprintf(text, sizeof text, "%g", value);
        return text;
    }

    struct Range {
        double mMin;
        double mMax;
    };

    std::optional<Range> integerRange(Kind kind) {
        switch (kind) {
            case Kind::Int32:
                return Range{INT32_MIN, INT32_MAX};
            case Kind::Uint32:
                return Range{0, UINT32_MAX};
            case Kind::Uint16:
                return Range{0, UINT16_MAX};
            case Kind::Uint8:
                return Range{0, UINT8_MAX};
            case Kind::Int64:
                return Range{-9223372036854775808.0, 9223372036854775807.0};
            default:
                return std::nullopt;
        }
    }

    // one call, or one assignment, being converted
    class Conversion {
    public:
        enum class Result { Ok, Absent, Failed };

        // where a value stands, from the argument down to the member that is wrong
        struct Place {
            const Place *mOuter;
            std::string (*mDescribe)(const Place &);
            const ScriptType *mType;
            // "interface", "array" or "dictionary": what this value is read as when a value in it is wrong
            const char *mReadAs;
            const std::string *mName;
            const std::string *mOwner;
            std::string_view mKey;
            int mIndex;
        };

        Conversion(ScriptApi &api, bool silent = false) : mApi(api), mContext(api.context()), mSilent(silent) {}

        // the bounds of the parameter itself; those of a member are not declared
        struct Limits {
            const ScriptParameter *mParameter = nullptr;
            int mIndex = 0;
            const std::string *mProperty = nullptr;
            bool mOptional = false;
        };

        // on Ok, converted is a new value the caller owns
        Result convert(const ScriptType &type, JSValueConst value, Place &place, const Limits &limits,
                       JSValue &converted) {
            converted = JS_UNDEFINED;
            if (type.mKind == Kind::Any)
                return _keep(value, converted);
            if (type.mKind == Kind::Optional) {
                if (JS_IsNull(value) || JS_IsUndefined(value))
                    return Result::Ok;
                Limits inner = limits;
                inner.mOptional = true;
                const Result result = convert(type.mInner[0], value, place, inner, converted);
                return result == Result::Absent ? Result::Ok : result;
            }
            if (type.mKind == Kind::Variant)
                return _variant(type, value, place, converted);
            if (JS_IsNull(value) || JS_IsUndefined(value))
                return Result::Absent;

            switch (type.mKind) {
                case Kind::Boolean:
                    return JS_IsBool(value) ? _keep(value, converted) : _mismatch(value, place);
                case Kind::String:
                    return _kept(_string(value, place, limits), value, converted);
                case Kind::Class:
                    return _kept(_class(type, value, place), value, converted);
                case Kind::Enum:
                    return _kept(_enum(type, value, place), value, converted);
                case Kind::Closure:
                    return JS_IsFunction(mContext, value) ? _keep(value, converted) : _mismatch(value, place);
                case Kind::Generator:
                    return _kept(_generator(value, place), value, converted);
                case Kind::Interface:
                    return _interface(type, value, place, converted);
                case Kind::Array:
                    return _array(type, value, place, converted);
                case Kind::Map:
                    return _map(type, value, place, converted);
                default:
                    return _number(type, value, place, limits, converted);
            }
        }

    private:
        Result _keep(JSValueConst value, JSValue &converted) {
            converted = JS_DupValue(mContext, value);
            return Result::Ok;
        }

        Result _kept(Result result, JSValueConst value, JSValue &converted) {
            return result == Result::Ok ? _keep(value, converted) : result;
        }

        // a copy half filled goes with the error
        Result _drop(Result result, JSValue &converted) {
            JS_FreeValue(mContext, converted);
            converted = JS_UNDEFINED;
            return result;
        }

        Result _fail(const char *reason, const Place &place) {
            if (mSilent)
                return Result::Failed;
            std::string message = std::string(reason) + "\n" + place.mDescribe(place) + " expected type: "
                                  + place.mType->mText + ".";
            for (const Place *outer = place.mOuter; outer != nullptr; outer = outer->mOuter) {
                message += "\n";
                if (outer == place.mOuter)
                    message += std::string("Failed parsing ") + outer->mReadAs + " to ";
                message += outer->mDescribe(*outer);
                if (outer->mOuter == nullptr)
                    message += " expected type: " + outer->mType->mText + ".";
            }
            _throw(message);
            return Result::Failed;
        }

        void _throw(const std::string &message) {
            // JS_ThrowTypeError cuts long messages
            JSValue global = JS_GetGlobalObject(mContext);
            JSValue constructor = JS_GetPropertyStr(mContext, global, "TypeError");
            JSValue text = JS_NewStringLen(mContext, message.data(), message.size());
            JSValue error = JS_CallConstructor(mContext, constructor, 1, &text);
            JS_FreeValue(mContext, text);
            JS_FreeValue(mContext, constructor);
            JS_FreeValue(mContext, global);
            if (!JS_IsException(error))
                JS_Throw(mContext, error);
        }

        // the value is of another type: an object of the game counts as no value at all
        Result _mismatch(JSValueConst value, const Place &place) {
            if (JS_IsNumber(value)) {
                double number = 0;
                JS_ToFloat64(mContext, &number, value);
                if (std::isnan(number))
                    return _fail("NaN value is not supported.", place);
                if (std::isinf(number))
                    return _fail("Infinity value is not supported.", place);
                return _fail(MISMATCH, place);
            }
            if (!JS_IsObject(value) || JS_IsArray(value) || JS_IsFunction(mContext, value))
                return _fail(MISMATCH, place);
            if (mApi.isOfficialPrototype(value))
                return _fail(INVALID_HANDLE, place);
            if (mApi.isOfficialInstance(value))
                return Result::Absent;
            switch (handleOf(mContext, value)) {
                case Handle::Absent:
                    return Result::Absent;
                case Handle::Invalid:
                    return _fail(INVALID_HANDLE, place);
                case Handle::Mismatch:
                    return _fail(MISMATCH, place);
                default:
                    return _fail(NO_HANDLE, place);
            }
        }

        Result _variant(const ScriptType &type, JSValueConst value, Place &place, JSValue &converted) {
            Conversion attempt(mApi, true);
            for (const ScriptType &inner: type.mInner) {
                if (attempt.convert(inner, value, place, {}, converted) == Result::Ok)
                    return Result::Ok;
            }
            return _fail("Native variant type conversion failed.", place);
        }

        Result _string(JSValueConst value, const Place &place, const Limits &limits) {
            if (!JS_IsString(value))
                return _mismatch(value, place);
            if (limits.mParameter == nullptr || limits.mParameter->mMaxLength == 0)
                return Result::Ok;
            size_t length = 0;
            const char *text = JS_ToCStringLen(mContext, &length, value);
            if (text == nullptr)
                return Result::Failed;
            JS_FreeCString(mContext, text);
            if (length <= limits.mParameter->mMaxLength)
                return Result::Ok;
            if (!mSilent)
                _outOfBounds("ArgumentOutOfBoundsError",
                             "Unsupported or out of bounds value passed to function argument ["
                                     + std::to_string(limits.mIndex) + "]: " + limits.mParameter->mName
                                     + " length, Value: " + std::to_string(length)
                                     + ", Argument max: " + std::to_string(limits.mParameter->mMaxLength),
                             (double) length, 0, limits.mParameter->mMaxLength, limits.mIndex);
            return Result::Failed;
        }

        Result _class(const ScriptType &type, JSValueConst value, const Place &place) {
            if (!JS_IsObject(value))
                return _mismatch(value, place);
            return mApi.isOfficialInstance(value, type.mName) ? Result::Ok : _mismatch(value, place);
        }

        Result _enum(const ScriptType &type, JSValueConst value, const Place &place) {
            const std::vector<std::string> *values = enumOf(mApi, type.mName);
            if (values == nullptr)
                return Result::Ok;
            if (JS_IsString(value)) {
                const std::string text = toString(mContext, value);
                if (std::find(values->begin(), values->end(), text) != values->end())
                    return Result::Ok;
                return _fail(MISMATCH, place);
            }
            if (JS_IsNumber(value)) {
                double number = 0;
                JS_ToFloat64(mContext, &number, value);
                if (number == std::trunc(number) && number >= INT32_MIN && number <= INT32_MAX) {
                    const std::string text = "#" + std::to_string((int) number);
                    if (std::find(values->begin(), values->end(), text) != values->end())
                        return Result::Ok;
                    return Result::Absent;
                }
            }
            return _mismatch(value, place);
        }

        Result _generator(JSValueConst value, const Place &place) {
            if (JS_IsObject(value) && handleOf(mContext, value) == Handle::Mismatch && !JS_IsPromise(value)
                && !JS_IsError(mContext, value) && JS_GetTypedArrayType(value) < 0)
                return Result::Ok;
            return _mismatch(value, place);
        }

        Result _interface(const ScriptType &type, JSValueConst value, Place &place, JSValue &converted) {
            if (!JS_IsObject(value) || JS_IsArray(value) || JS_IsFunction(mContext, value))
                return _mismatch(value, place);
            const ScriptParameters *members = interfaceOf(mApi, type.mName);
            if (members == nullptr)
                return _keep(value, converted);
            converted = JS_NewObject(mContext);
            place.mReadAs = "interface";
            for (const ScriptParameter &member: *members) {
                JSValue held = JS_GetPropertyStr(mContext, value, member.mName.c_str());
                Place inner{&place, describeMember, &member.mType, nullptr, &member.mName, &type.mName, {}, 0};
                if (JS_IsException(held)) {
                    JS_FreeValue(mContext, JS_GetException(mContext));
                    return _drop(_fail(MISMATCH, inner), converted);
                }
                JSValue own;
                const Result result = convert(member.mType, held, inner, {}, own);
                JS_FreeValue(mContext, held);
                if (result == Result::Absent)
                    return _drop(_fail("Native setter cannot be assigned null or undefined.", inner), converted);
                if (result == Result::Failed)
                    return _drop(result, converted);
                if (!JS_IsUndefined(own))
                    JS_SetPropertyStr(mContext, converted, member.mName.c_str(), own);
            }
            return Result::Ok;
        }

        Result _array(const ScriptType &type, JSValueConst value, Place &place, JSValue &converted) {
            if (!JS_IsArray(value))
                return _mismatch(value, place);
            int64_t length = 0;
            if (JS_GetLength(mContext, value, &length) < 0)
                return Result::Failed;
            place.mReadAs = "array";
            converted = JS_NewArray(mContext);
            for (int64_t index = 0; index < length; ++index) {
                JSValue element = JS_GetPropertyInt64(mContext, value, index);
                if (JS_IsException(element))
                    return _drop(Result::Failed, converted);
                Place inner{&place, describeElement, &type.mInner[0], nullptr, place.mName, nullptr, {}, (int) index};
                JSValue own;
                const Result result = convert(type.mInner[0], element, inner, {}, own);
                JS_FreeValue(mContext, element);
                if (result == Result::Absent)
                    return _drop(_fail("Array contains unsupported type.", inner), converted);
                if (result == Result::Failed)
                    return _drop(result, converted);
                JS_SetPropertyInt64(mContext, converted, index, own);
            }
            return Result::Ok;
        }

        Result _map(const ScriptType &type, JSValueConst value, Place &place, JSValue &converted) {
            if (!JS_IsObject(value) || JS_IsArray(value) || JS_IsFunction(mContext, value))
                return _mismatch(value, place);
            JSPropertyEnum *names = nullptr;
            uint32_t count = 0;
            if (JS_GetOwnPropertyNames(mContext, &names, &count, value, JS_GPN_STRING_MASK) < 0)
                return Result::Failed;
            place.mReadAs = "dictionary";
            converted = JS_NewObject(mContext);
            Result result = Result::Ok;
            for (uint32_t index = 0; index < count && result == Result::Ok; ++index) {
                JSValue held = JS_GetProperty(mContext, value, names[index].atom);
                const char *key = JS_AtomToCString(mContext, names[index].atom);
                Place inner{&place, describeKey, &type.mInner[0], nullptr, place.mName, nullptr, key == nullptr ? "" : key, 0};
                JSValue own = JS_UNDEFINED;
                result = JS_IsException(held) ? Result::Failed : convert(type.mInner[0], held, inner, {}, own);
                if (result == Result::Absent)
                    result = _fail("Unsupported value type for associative container.", inner);
                else if (result == Result::Ok)
                    JS_SetProperty(mContext, converted, names[index].atom, own);
                JS_FreeValue(mContext, held);
                JS_FreeCString(mContext, key);
            }
            JS_FreePropertyEnum(mContext, names, count);
            return result == Result::Ok ? result : _drop(result, converted);
        }

        void _outOfBounds(const char *error, const std::string &message, double value, double min, double max,
                          int index = -1) {
            JSValue fields = JS_NewObject(mContext);
            JS_SetPropertyStr(mContext, fields, "value", JS_NewNumber(mContext, value));
            JS_SetPropertyStr(mContext, fields, "minValue", JS_NewNumber(mContext, min));
            JS_SetPropertyStr(mContext, fields, "maxValue", JS_NewNumber(mContext, max));
            if (index >= 0)
                JS_SetPropertyStr(mContext, fields, "index", JS_NewInt32(mContext, index));
            mApi.throwError(error, message, fields);
        }

        Result _number(const ScriptType &type, JSValueConst value, const Place &place, const Limits &limits,
                       JSValue &converted) {
            if (!JS_IsNumber(value))
                return _mismatch(value, place);
            double number = 0;
            JS_ToFloat64(mContext, &number, value);
            if (!std::isfinite(number))
                return _mismatch(value, place);

            const ScriptParameter *parameter = limits.mParameter;
            const bool hasMin = parameter != nullptr && parameter->mHasMin;
            const bool hasMax = parameter != nullptr && parameter->mHasMax;
            const std::optional<Range> range = integerRange(type.mKind);
            if (range.has_value()) {
                if (std::trunc(number) < range->mMin || std::trunc(number) > range->mMax) {
                    if (!mSilent) {
                        const double min = hasMin ? parameter->mMin : range->mMin;
                        const double max = hasMax ? parameter->mMax : range->mMax;
                        _outOfBounds("ArgumentOutOfBoundsError",
                                     "Unsupported or out of bounds value passed to function argument ["
                                             + std::to_string(limits.mIndex) + "]. Value: " + formatNumber(number)
                                             + ", Argument bounds: [" + formatNumber(min) + ", " + formatNumber(max)
                                             + "]",
                                     number, min, max, limits.mIndex);
                    }
                    return Result::Failed;
                }
                number = std::trunc(number) + 0.0;
            } else if (type.mKind == Kind::Float) {
                number = (double) (float) number;
            }
            if ((!hasMin || number >= parameter->mMin) && (!hasMax || number <= parameter->mMax)) {
                converted = JS_NewNumber(mContext, number);
                return Result::Ok;
            }
            if (mSilent)
                return Result::Failed;

            const double top = range.has_value() ? range->mMax : (double) FLT_MAX;
            const double bottom = range.has_value() ? range->mMin : -(double) FLT_MAX;
            const double min = hasMin ? parameter->mMin : bottom;
            const double max = hasMax ? parameter->mMax : top;
            const std::string bounds = "bounds: [" + formatNumber(min) + ", " + formatNumber(max) + "]";
            if (limits.mProperty != nullptr) {
                _outOfBounds("PropertyOutOfBoundsError",
                             "Unsupported or out of bounds value set on Property: " + *limits.mProperty
                                     + (limits.mOptional ? "" : ", Value: " + formatShort(number)) + ", Property "
                                     + bounds,
                             limits.mOptional ? 0 : number, min, max);
                return Result::Failed;
            }
            const std::string limit = hasMin && hasMax ? bounds
                                      : hasMin         ? "min: " + formatNumber(min)
                                                       : "max: " + formatNumber(max);
            _outOfBounds("ArgumentOutOfBoundsError",
                         "Unsupported or out of bounds value passed to function argument ["
                                 + std::to_string(limits.mIndex) + "]. Value: " + formatNumber(number) + ", Argument "
                                 + limit,
                         number, min, max, limits.mIndex);
            return Result::Failed;
        }

        static std::string describeMember(const Place &place) {
            return "Interface property ['" + *place.mName + "'] in interface '" + *place.mOwner + "'";
        }

        static std::string describeElement(const Place &place) {
            return "Array element [" + std::to_string(place.mIndex) + "] ('" + *place.mName + "')";
        }

        static std::string describeKey(const Place &place) {
            return "Dictionary key ['" + std::string(place.mKey) + "'] ('" + *place.mName + "')";
        }

        ScriptApi &mApi;
        JSContext *mContext;
        // the alternatives of a variant fail without an error
        bool mSilent;
    };

    std::string describeArgument(const Conversion::Place &place) {
        return "Function argument [" + std::to_string(place.mIndex) + "] ('" + *place.mName + "') in function '"
               + *place.mOwner + "'";
    }

    std::string describeAssignment(const Conversion::Place &place) {
        return "Variable assignment ('" + *place.mName + "') for '" + *place.mOwner + "'";
    }

    const ScriptParameters *find(Table<ScriptParameters> &table, const ScriptSurface &surface, std::string name) {
        for (;;) {
            const ScriptParameters *found = table.find(surface.prefix() + name, surface.track());
            if (found != nullptr)
                return found;
            // declared by a class it extends
            const size_t dot = name.find('.');
            const char *parent = dot == std::string::npos ? nullptr : ScriptSurface::findParent(name.substr(0, dot));
            if (parent == nullptr || name.compare(dot, std::string::npos, ".constructor") == 0)
                return nullptr;
            name = parent + name.substr(dot);
        }
    }
}

const ScriptParameters *ScriptTypes::argumentsOf(const ScriptSurface &surface, const std::string &name) {
    return find(argumentTable(), surface, name);
}

const ScriptParameters *ScriptTypes::setterOf(const ScriptSurface &surface, const std::string &name) {
    return find(setterTable(), surface, name);
}

std::pair<int, int> ScriptTypes::countOf(const ScriptParameters &parameters) {
    int least = 0;
    for (size_t index = 0; index < parameters.size(); ++index) {
        if (!parameters[index].mHasDefault && parameters[index].mType.mKind != Kind::Optional)
            least = (int) index + 1;
    }
    return {least, (int) parameters.size()};
}

bool ScriptTypes::convertArguments(ScriptApi &api, const ScriptParameters &parameters, const std::string &function,
                                   int argc, JSValueConst *argv, std::vector<JSValue> &converted) {
    Conversion conversion(api);
    converted.assign((size_t) argc, JS_UNDEFINED);
    for (int index = 0; index < argc && index < (int) parameters.size(); ++index) {
        const ScriptParameter &parameter = parameters[(size_t) index];
        Conversion::Place place{nullptr, describeArgument, &parameter.mType, nullptr, &parameter.mName, &function, {},
                                index};
        const Conversion::Result result = conversion.convert(parameter.mType, argv[index], place,
                                                             {&parameter, index, nullptr, false},
                                                             converted[(size_t) index]);
        if (result == Conversion::Result::Failed)
            return false;
        if (result == Conversion::Result::Absent && !parameter.mHasDefault) {
            JSContext *ctx = api.context();
            JSValue fields = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, fields, "type", ScriptValues::string(ctx, "InvalidType"));
            JS_SetPropertyStr(ctx, fields, "index", JS_NewInt32(ctx, index));
            api.throwError("InvalidArgumentError", "Invalid type passed to argument [" + std::to_string(index)
                                                           + "]. Expected type: " + parameter.mType.mText, fields);
            return false;
        }
    }
    for (int index = (int) parameters.size(); index < argc; ++index)
        converted[(size_t) index] = JS_DupValue(api.context(), argv[index]);
    return true;
}

bool ScriptTypes::convertValue(ScriptApi &api, const ScriptParameters &parameters, const std::string &property,
                               JSValueConst value, JSValue &converted) {
    Conversion conversion(api);
    const ScriptParameter &parameter = parameters[0];
    const std::string name = property.substr(property.rfind(':') + 1);
    Conversion::Place place{nullptr, describeAssignment, &parameter.mType, nullptr, &name, &property, {}, 0};
    const Conversion::Result result = conversion.convert(parameter.mType, value, place, {&parameter, 0, &name, false},
                                                         converted);
    if (result == Conversion::Result::Absent)
        JS_ThrowTypeError(api.context(), "Native property setter [%s] cannot be assigned null or undefined.",
                          property.c_str());
    return result == Conversion::Result::Ok;
}
