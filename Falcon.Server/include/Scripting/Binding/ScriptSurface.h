#pragma once

#include "Scripting/ScriptModules.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct ScriptSurfaceEntry {
    const char *mName;
    uint8_t mFirst1;
    uint8_t mLast1;
    uint8_t mFirst2;
    uint8_t mLast2;
    bool mBeta;
    bool mEarly;
    bool mBlocked;
};

// how the game exposes a member: a function, an accessor of the prototype, or a value fixed in each object
enum class ScriptMemberKind : uint8_t { Absent, Function, Get, GetSet, Constant };

struct ScriptMemberShape {
    ScriptMemberKind mKind;
    uint8_t mLeastArguments;
    // 255: any number
    uint8_t mMostArguments;
};

struct ScriptShapeEntry {
    const char *mName;
    ScriptMemberShape mStable1;
    ScriptMemberShape mStable2;
};

struct ScriptSignalEntry {
    const char *mProperty;
    const char *mSignalClass;
    const char *mEventClass;
};

struct ScriptParentEntry {
    const char *mClass;
    const char *mParent;
};

// an official stable name the scripting layer does not bind
struct ScriptUnboundEntry {
    const char *mName;
    uint8_t mFirst1;
    uint8_t mLast1;
    uint8_t mFirst2;
    uint8_t mLast2;
};

// what one module version declares, from the official definitions; names are "Class", "Class.member" and
// "Enum.Key=value"
class ScriptSurface {
public:
    ScriptSurface(const std::string &module, const ScriptModuleVersion &version);

    bool has(const std::string &name) const;

    // the game's shape of "Class.member", "Class.static member" or "Class.constructor"; nullptr when not measured
    const ScriptMemberShape *shapeOf(const std::string &name) const;

    // every measured member of this module: "Class.member" and its shape
    std::vector<std::pair<std::string, ScriptMemberShape>> shapes() const;

    // a method callable, or a property readable, in early execution
    bool isEarly(const std::string &name) const;

    // a method, or a property setter, refused in restricted execution
    bool isBlocked(const std::string &name) const;

    std::vector<std::pair<std::string, std::string>> enumValues(const std::string &enumName) const;

    // every Error subclass the version exports
    std::vector<std::string> errorClasses() const;

    // every top-level export the version declares
    std::vector<std::string> exports() const;

    static const ScriptSignalEntry *findSignal(const std::string &property);

    // every signal the definitions ever put on owner, whatever the version
    static std::vector<const ScriptSignalEntry *> signalsOf(const std::string &owner);

    static const char *findParent(const std::string &className);

    // "server:": what the names of this module start with in the tables
    const std::string &prefix() const {
        return mPrefix;
    }

    ScriptApiTrack track() const {
        return mTrack;
    }

private:
    const ScriptSurfaceEntry *_find(const std::string &name) const;

    std::string mPrefix;
    ScriptApiTrack mTrack;
    int mMinor;
};
