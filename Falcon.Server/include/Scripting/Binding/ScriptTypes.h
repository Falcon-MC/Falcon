#pragma once

#include "Scripting/Binding/ScriptSurface.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <quickjs.h>

class ScriptApi;

// a type of the official modules, as an argument, a property or a member of an interface declares it
struct ScriptType {
    enum class Kind : uint8_t {
        Boolean,
        String,
        Int32,
        Uint32,
        Uint16,
        Uint8,
        Int64,
        Float,
        Double,
        Optional,
        Array,
        Map,
        Variant,
        Class,
        Interface,
        Enum,
        Closure,
        Generator,
        Any
    };

    Kind mKind = Kind::Any;
    // the class, the interface or the enum
    std::string mName;
    // the words of the game for this type
    std::string mText;
    std::vector<ScriptType> mInner;
};

struct ScriptParameter {
    std::string mName;
    ScriptType mType;
    bool mHasDefault = false;
    bool mHasMin = false;
    bool mHasMax = false;
    double mMin = 0;
    double mMax = 0;
    // longest string, 0: any
    uint32_t mMaxLength = 0;
};

using ScriptParameters = std::vector<ScriptParameter>;

// converts the arguments of a call and the value given to a property the way the game does, with its errors
class ScriptTypes {
public:
    // nullptr when the module version declares no arguments for it: "Class.member", "Class.constructor",
    // "Class.static member" or "function"
    static const ScriptParameters *argumentsOf(const ScriptSurface &surface, const std::string &name);

    static const ScriptParameters *setterOf(const ScriptSurface &surface, const std::string &name);

    // how many arguments the parameters leave out at most, and take
    static std::pair<int, int> countOf(const ScriptParameters &parameters);

    // false with the game's error thrown; the caller frees what converted holds in both cases
    static bool convertArguments(ScriptApi &api, const ScriptParameters &parameters, const std::string &function, int argc,
                                 JSValueConst *argv, std::vector<JSValue> &converted);

    static bool convertValue(ScriptApi &api, const ScriptParameters &parameters, const std::string &property,
                             JSValueConst value, JSValue &converted);
};
