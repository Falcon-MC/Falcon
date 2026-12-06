#include "Network/Auth/LiveAuthentication.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Network/Auth/AuthenticationUtils.h"
#include "Network/Auth/XboxLiveAuthentication.h"
#include "Network/Http/HttpClient.h"

#include <openssl/rand.h>

#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

namespace {

    const char *LIVE_CONNECT_URL = "https://login.live.com/oauth20_connect.srf";
    const char *LIVE_TOKEN_URL = "https://login.live.com/oauth20_token.srf";
    const char *LIVE_SCOPE = "service::user.auth.xboxlive.com::MBI_SSL";
    const int64_t TOKEN_EXPIRY_DELTA = 60;
    const int POLL_STEP_MS = 100;

    HttpClient::Headers formHeaders() {
        HttpClient::Headers headers;
        headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
        return headers;
    }


    bool writePrivateCache(const std::filesystem::path &path, const std::string &contents) {
        std::array<unsigned char, 16> randomBytes;
        if (RAND_bytes(randomBytes.data(), static_cast<int>(randomBytes.size())) != 1)
            return false;

        std::string suffix = ".tmp-";
        constexpr char hex[] = "0123456789abcdef";
        for (unsigned char byte: randomBytes) {
            suffix += hex[byte >> 4];
            suffix += hex[byte & 15];
        }
        std::filesystem::path temporary = path;
        temporary += suffix;

#ifdef _WIN32
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                    L"D:P(A;;GA;;;OW)(A;;GA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr))
            return false;
        SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        LocalFree(descriptor);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        DWORD written = 0;
        const bool saved = contents.size() <= MAXDWORD &&
                           WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr)
                           && written == contents.size();
        const bool closed = CloseHandle(file);
        if (saved && closed && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            return true;
#else
        const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0)
            return false;

        FILE *file = fdopen(fd, "wb");
        if (file != nullptr) {
            const bool saved = fwrite(contents.data(), 1, contents.size(), file) == contents.size();
            const bool closed = fclose(file) == 0;
            if (saved && closed && std::rename(temporary.c_str(), path.c_str()) == 0)
                return true;
        } else {
            close(fd);
        }
#endif

        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return false;
    }

}

bool LiveToken::isValid() const {
    return !mAccessToken.empty() && AuthenticationUtils::currentUnixTime() + TOKEN_EXPIRY_DELTA < mExpiry;
}

LiveAuthentication::LiveAuthentication(const XboxLiveConfig &config, const std::string &cacheFilePath)
        : mConfig(config), mCacheFilePath(cacheFilePath) {
    loadCache();
}

void LiveAuthentication::setDeviceCodeCallback(const DeviceCodeCallback &callback) {
    std::lock_guard<std::mutex> guard(mMutex);
    mDeviceCodeCallback = callback;
}

void LiveAuthentication::setCancelFlag(const std::atomic<bool> *cancel) {
    mCancel.store(cancel);
}

void LiveAuthentication::setCacheStorage(const CacheStorage &storage) {
    std::lock_guard<std::mutex> guard(mMutex);
    if (storage.load || storage.save || storage.clear)
        mCacheStorage = storage;
    else
        mCacheStorage.reset();
    mToken = LiveToken();
    _loadCache();
}

const std::atomic<bool> *LiveAuthentication::getCancelFlag() const {
    return mCancel.load();
}

void LiveAuthentication::setDeviceCodeEnabled(bool enabled) {
    std::lock_guard<std::mutex> guard(mMutex);
    mDeviceCodeEnabled = enabled;
}

void LiveAuthentication::setDeviceCodeDetailsCallback(const DeviceCodeDetailsCallback &callback) {
    std::lock_guard<std::mutex> guard(mMutex);
    mDeviceCodeDetailsCallback = callback;
}

bool LiveAuthentication::_isCancelled() const {
    const auto *cancel = getCancelFlag();
    return cancel != nullptr && cancel->load();
}

bool LiveAuthentication::_parseTokenResponse(const std::string &body, LiveToken &outToken,
                                             std::string &outErrorCode, std::string &outErrorDescription) {
    std::unique_ptr<json::Value> root = json::parse(body);
    if (root == nullptr || !root->isObject()) {
        outErrorCode = "invalid_response";
        outErrorDescription = "token response is not a JSON object";
        return false;
    }

    const json::Value *error = root->get("error");
    if (error != nullptr && !error->string().empty()) {
        outErrorCode = error->string();

        const json::Value *description = root->get("error_description");
        outErrorDescription = description != nullptr ? description->string() : std::string();
        return false;
    }

    const json::Value *accessToken = root->get("access_token");
    const json::Value *refreshToken = root->get("refresh_token");
    const json::Value *tokenType = root->get("token_type");
    const json::Value *expiresIn = root->get("expires_in");

    outToken.mAccessToken = accessToken != nullptr ? accessToken->string() : std::string();
    outToken.mRefreshToken = refreshToken != nullptr ? refreshToken->string() : std::string();
    outToken.mTokenType = tokenType != nullptr ? tokenType->string() : std::string();
    outToken.mExpiry = AuthenticationUtils::currentUnixTime() +
                       (int64_t) (expiresIn != nullptr ? expiresIn->number() : 0.0);

    if (outToken.mAccessToken.empty()) {
        outErrorCode = "invalid_response";
        outErrorDescription = "token response has no access_token";
        return false;
    }

    return true;
}

bool LiveAuthentication::requestDeviceCodeToken(LiveToken &outToken, std::string &outError) {
    std::lock_guard<std::mutex> guard(mMutex);
    return _requestDeviceCodeToken(outToken, outError);
}

bool LiveAuthentication::_requestDeviceCodeToken(LiveToken &outToken, std::string &outError) {
    // An invalidated grant needs a NEW interactive session, not more polls of
    // the rejected code. Recover once and publish the replacement to the UI.
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool restartRequired = false;
        if (_pollDeviceCodeToken(outToken, outError, restartRequired)) {
            outError.clear();
            return true;
        }
        if (!restartRequired || _isCancelled()) return false;
    }
    return false;
}

bool LiveAuthentication::_pollDeviceCodeToken(LiveToken &outToken, std::string &outError, bool &restartRequired) {
    HttpClient::Headers fields;
    fields.emplace_back("client_id", mConfig.mClientId);
    fields.emplace_back("scope", LIVE_SCOPE);
    fields.emplace_back("response_type", "device_code");

    HttpResponse response;
    bool received = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (_isCancelled()) {
            outError = "Microsoft authentication was cancelled";
            return false;
        }
        received = HttpClient::post(LIVE_CONNECT_URL, formHeaders(), HttpClient::encodeForm(fields), response,
                                    outError, HttpClient::DEFAULT_TIMEOUT_MS, getCancelFlag());
        if (received && response.mStatus != 429 && response.mStatus < 500) break;
        if (attempt == 2) break;
        for (int waited = 0; waited < (attempt + 1) * 1000; waited += POLL_STEP_MS) {
            if (_isCancelled()) {
                outError = "Microsoft authentication was cancelled";
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(POLL_STEP_MS));
        }
    }
    if (!received) return false;

    if (response.mStatus != 200) {
        outError = "POST " + std::string(LIVE_CONNECT_URL) + ": status " + std::to_string(response.mStatus);
        const auto problem = json::parse(response.mBody);
        const auto *description = problem ? problem->get("error_description") : nullptr;
        if (description && !description->string().empty()) outError += ": " + description->string();
        return false;
    }

    std::unique_ptr<json::Value> root = json::parse(response.mBody);
    if (root == nullptr || !root->isObject()) {
        outError = "device code response is not a JSON object";
        return false;
    }

    const json::Value *userCode = root->get("user_code");
    const json::Value *deviceCode = root->get("device_code");
    const json::Value *verificationUri = root->get("verification_uri");
    const json::Value *interval = root->get("interval");
    const json::Value *expiresIn = root->get("expires_in");

    if (userCode == nullptr || deviceCode == nullptr || verificationUri == nullptr ||
        userCode->string().empty() || deviceCode->string().empty() || verificationUri->string().empty()) {
        outError = "device code response is missing fields";
        return false;
    }

    int intervalSeconds = interval != nullptr && interval->integer() > 0 ? std::min(interval->integer(), 3600) : 5;
    const int lifetime = expiresIn != nullptr && expiresIn->integer() > 0 ? expiresIn->integer() : 900;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(lifetime);

    if (mDeviceCodeDetailsCallback != nullptr) {
        mDeviceCodeDetailsCallback(verificationUri->string(), userCode->string(), lifetime, intervalSeconds);
    } else if (mDeviceCodeCallback != nullptr) {
        mDeviceCodeCallback(verificationUri->string(), userCode->string());
    } else {
        LOG_INFO(LogAreaID::Network, "Authenticate at %s using the code %s.", verificationUri->string().c_str(),
                 userCode->string().c_str());
    }

    // Keep Microsoft's device-session cookies only for this session and host.
    // Do not forward Set-Cookie attributes or retain them with account tokens.
    auto pollHeaders = formHeaders();
    std::string cookies;
    for (const auto &header : response.mHeaders) {
        std::string name = header.first;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
        if (name != "set-cookie") continue;
        const auto pair = header.second.substr(0, header.second.find(';'));
        const auto equals = pair.find('=');
        if (equals == std::string::npos || equals == 0 || pair.find_first_of("\r\n") != std::string::npos) continue;
        if (!cookies.empty()) cookies += "; ";
        cookies += pair;
    }
    if (!cookies.empty()) pollHeaders.emplace_back("Cookie", cookies);

    HttpClient::Headers pollFields;
    pollFields.emplace_back("client_id", mConfig.mClientId);
    pollFields.emplace_back("grant_type", "urn:ietf:params:oauth:grant-type:device_code");
    pollFields.emplace_back("device_code", deviceCode->string());
    const std::string pollBody = HttpClient::encodeForm(pollFields);

    for (;;) {
        for (int waited = 0; waited < intervalSeconds * 1000; waited += POLL_STEP_MS) {
            if (std::chrono::steady_clock::now() >= deadline) {
                outError = "device code expired before authentication completed";
                return false;
            }
            if (_isCancelled()) {
                outError = "device authentication cancelled";
                return false;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(POLL_STEP_MS));
        }

        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0) {
            outError = "device code expired before authentication completed";
            return false;
        }

        HttpResponse poll;
        if (!HttpClient::post(LIVE_TOKEN_URL, pollHeaders, pollBody, poll, outError,
                              static_cast<int>(std::min<int64_t>(remaining, HttpClient::DEFAULT_TIMEOUT_MS)), getCancelFlag())) {
            if (_isCancelled()) return false;
            // A temporary network failure must not invalidate the displayed code.
            intervalSeconds = std::max(intervalSeconds, std::min(intervalSeconds * 2, 60));
            continue;
        }
        if (poll.mStatus == 429 || poll.mStatus >= 500) {
            intervalSeconds += 5;
            continue;
        }

        XboxLiveAuthentication::updateServerTime(poll);

        std::string errorCode;
        std::string errorDescription;

        const bool parsed = _parseTokenResponse(poll.mBody, outToken, errorCode, errorDescription);
        if (poll.mStatus == 200 && parsed) {
            LOG_INFO(LogAreaID::Network, "Authentication successful.");
            return true;
        }

        if (errorCode == "authorization_pending") continue;
        if (errorCode == "slow_down") {
            intervalSeconds += 5;
            continue;
        }

        if (errorCode == "invalid_grant" || errorCode == "interaction_required") {
            restartRequired = true;
            outError = "Microsoft rejected the sign-in session. Try signing in again and complete all Microsoft approval steps. (HTTP "
                + std::to_string(poll.mStatus) + ", " + errorCode + "): " + errorDescription;
            return false;
        }

        outError = "error polling for device auth (HTTP " + std::to_string(poll.mStatus) + "): " + errorCode + ": " + errorDescription;
        return false;
    }
}

bool LiveAuthentication::refreshToken(const LiveToken &token, LiveToken &outToken, std::string &outError) {
    HttpClient::Headers fields;
    fields.emplace_back("client_id", mConfig.mClientId);
    fields.emplace_back("scope", LIVE_SCOPE);
    fields.emplace_back("grant_type", "refresh_token");
    fields.emplace_back("refresh_token", token.mRefreshToken);

    HttpResponse response;
    if (!HttpClient::post(LIVE_TOKEN_URL, formHeaders(), HttpClient::encodeForm(fields), response, outError, HttpClient::DEFAULT_TIMEOUT_MS, getCancelFlag()))
        return false;

    XboxLiveAuthentication::updateServerTime(response);

    std::string errorCode;
    std::string errorDescription;

    const bool parsed = _parseTokenResponse(response.mBody, outToken, errorCode, errorDescription);
    if (response.mStatus != 200 || !parsed) {
        outError = "POST " + std::string(LIVE_TOKEN_URL) + ": refresh error (HTTP " + std::to_string(response.mStatus) + "): " + errorCode + ": " + errorDescription;
        return false;
    }

    return true;
}

bool LiveAuthentication::getToken(LiveToken &outToken, std::string &outError, bool forceDeviceCode) {
    std::lock_guard<std::mutex> guard(mMutex);

    if (_isCancelled()) {
        outError = "Microsoft authentication was cancelled";
        return false;
    }
    if (!forceDeviceCode && mToken.isValid()) {
        outError.clear();
        outToken = mToken;
        return true;
    }

    LiveToken token;
    bool obtained = false;

    if (!forceDeviceCode && !mToken.mRefreshToken.empty()) {
        std::string refreshError;
        obtained = refreshToken(mToken, token, refreshError);

        if (!obtained)
            LOG_WARN(LogAreaID::Network, "Could not refresh the cached Live token: %s", refreshError.c_str());
    }

    if (_isCancelled()) {
        outError = "Microsoft authentication was cancelled";
        return false;
    }
    if (!obtained && !forceDeviceCode && !mDeviceCodeEnabled) {
        outError = "Microsoft session expired. Sign in again to continue.";
        return false;
    }

    if (!obtained && !_requestDeviceCodeToken(token, outError))
        return false;

    outError.clear();
    mToken = token;
    _saveCache();

    outToken = mToken;
    return true;
}

bool LiveAuthentication::loadCache() {
    std::lock_guard<std::mutex> guard(mMutex);
    return _loadCache();
}

bool LiveAuthentication::_loadCache() {
    std::string content;
    if (mCacheStorage) {
        if (!mCacheStorage->load || !mCacheStorage->load(content))
            return false;
    } else {
        if (mCacheFilePath.empty())
            return false;

        std::ifstream file(mCacheFilePath, std::ios::binary);
        if (!file)
            return false;

        std::stringstream stream;
        stream << file.rdbuf();
        content = stream.str();
    }

    std::unique_ptr<json::Value> root = json::parse(content);
    if (root == nullptr || !root->isObject())
        return false;

    const json::Value *accessToken = root->get("access_token");
    const json::Value *refreshToken = root->get("refresh_token");
    const json::Value *tokenType = root->get("token_type");
    const json::Value *expiry = root->get("expiry");

    mToken.mAccessToken = accessToken != nullptr ? accessToken->string() : std::string();
    mToken.mRefreshToken = refreshToken != nullptr ? refreshToken->string() : std::string();
    mToken.mTokenType = tokenType != nullptr ? tokenType->string() : std::string();
    mToken.mExpiry = expiry != nullptr ? (int64_t) expiry->number() : 0;
    return !mToken.mRefreshToken.empty() || !mToken.mAccessToken.empty();
}

bool LiveAuthentication::saveCache() const {
    std::lock_guard<std::mutex> guard(mMutex);
    return _saveCache();
}

bool LiveAuthentication::_saveCache() const {
    const std::string contents = "{\"access_token\":\"" + json::escape(mToken.mAccessToken)
                                 + "\",\"refresh_token\":\"" + json::escape(mToken.mRefreshToken)
                                 + "\",\"token_type\":\"" + json::escape(mToken.mTokenType)
                                 + "\",\"expiry\":" + std::to_string(mToken.mExpiry) + "}";
    if (mCacheStorage)
        return mCacheStorage->save && mCacheStorage->save(contents);

    return !mCacheFilePath.empty() && writePrivateCache(mCacheFilePath, contents);
}

void LiveAuthentication::clearCache() {
    std::lock_guard<std::mutex> guard(mMutex);
    mToken = LiveToken();

    if (mCacheStorage) {
        if (mCacheStorage->clear)
            mCacheStorage->clear();
    } else if (!mCacheFilePath.empty()) {
        std::remove(mCacheFilePath.c_str());
    }
}
