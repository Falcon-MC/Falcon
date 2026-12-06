#pragma once

#include "Network/Auth/XboxLiveConfig.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>

struct LiveToken {
    std::string mAccessToken;
    std::string mRefreshToken;
    std::string mTokenType;
    int64_t mExpiry = 0;

    bool isValid() const;
};

class LiveAuthentication {
public:
    typedef std::function<void(const std::string &verificationUri, const std::string &userCode)> DeviceCodeCallback;

    LiveAuthentication(const XboxLiveConfig &config, const std::string &cacheFilePath);

    const XboxLiveConfig &getConfig() const {
        return mConfig;
    }

    void setDeviceCodeCallback(const DeviceCodeCallback &callback);

    using DeviceCodeDetailsCallback = std::function<void(const std::string &, const std::string &, int, int)>;
    void setDeviceCodeDetailsCallback(const DeviceCodeDetailsCallback &callback);

    // the flag must outlive requests using it
    void setCancelFlag(const std::atomic<bool> *cancel);

    // callbacks replace file storage as a group; an empty group restores file storage
    struct CacheStorage {
        std::function<bool(std::string &)> load;
        std::function<bool(const std::string &)> save;
        std::function<void()> clear;
    };
    void setCacheStorage(const CacheStorage &storage);

    void setDeviceCodeEnabled(bool enabled);
    const std::atomic<bool> *getCancelFlag() const;

    bool getToken(LiveToken &outToken, std::string &outError, bool forceDeviceCode = false);

    bool requestDeviceCodeToken(LiveToken &outToken, std::string &outError);

    bool refreshToken(const LiveToken &token, LiveToken &outToken, std::string &outError);

    bool loadCache();

    bool saveCache() const;

    void clearCache();

private:
    bool _isCancelled() const;
    bool _loadCache();
    bool _saveCache() const;
    bool _requestDeviceCodeToken(LiveToken &outToken, std::string &outError);
    bool _pollDeviceCodeToken(LiveToken &outToken, std::string &outError, bool &restartRequired);

    static bool _parseTokenResponse(const std::string &body, LiveToken &outToken, std::string &outErrorCode,
                                    std::string &outErrorDescription);

    XboxLiveConfig mConfig;
    std::string mCacheFilePath;
    std::optional<CacheStorage> mCacheStorage;
    DeviceCodeCallback mDeviceCodeCallback;
    DeviceCodeDetailsCallback mDeviceCodeDetailsCallback;
    std::atomic<const std::atomic<bool> *> mCancel{nullptr};
    bool mDeviceCodeEnabled = true;
    LiveToken mToken;
    mutable std::mutex mMutex;
};
