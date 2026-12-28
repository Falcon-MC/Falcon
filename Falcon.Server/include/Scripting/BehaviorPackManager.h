#pragma once

#include "Scripting/ScriptModules.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace json { struct Value; }
class PackSettingValue;

struct PackSetting {
    enum class Type { Boolean, Number, String, StringArray };

    std::string mName;
    Type mType = Type::Boolean;
    bool mBoolean = false;
    double mNumber = 0.0;
    std::string mString;
    std::vector<std::string> mStringArray;
    std::optional<float> mMin;
    std::optional<float> mMax;
    std::vector<std::string> mOptions;

    bool apply(const PackSettingValue &value);
};

struct BehaviorPack {
    std::string mName;
    std::string mUuid;
    std::string mPath;
    bool mHasDataModule = false;
    std::string mScriptEntry;
    std::string mScriptModuleUuid;
    std::string mScriptModuleVersion;
    std::vector<ScriptModuleDependency> mScriptModules;
    std::vector<std::string> mDependencyUuids;
    std::vector<PackSetting> mSettings;

    void visitJson(std::string_view folder, const std::function<void(const json::Value &)> &visit) const;

    bool hasScript() const {
        return !mScriptEntry.empty();
    }

    std::string scriptPath() const {
        return mPath + "/" + mScriptEntry;
    }
};

class BehaviorPackManager {
public:
    void discover(const std::string &directory);

    const std::vector<BehaviorPack> &getPacks() const {
        return mPacks;
    }

    size_t getPackCount() const {
        return mPacks.size();
    }

    std::vector<std::string> getLoadedUuids() const;

    size_t pruneUnsatisfied(const std::vector<std::string> &availableUuids);

private:
    static bool _readManifest(const std::string &manifest, BehaviorPack &out);

    void _scanRoot(const std::string &root);

    void _scanContainer(const std::string &directory, const std::string &cacheDirectory);

    void _addPackFromManifest(const std::string &packDirectory);

    std::vector<BehaviorPack> mPacks;
};
