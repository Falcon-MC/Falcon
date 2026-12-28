#include "Network/ClientAttestation.h"

#include "Network/ConnectionRequest.h"
#include "Core/Threading/ThreadName.h"
#include "Network/Http/HttpClient.h"
#include "Network/NetherNet/NetherNetConnection.h"
#include "Network/TransportTranscript.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
    const char *const SERVICE = "https://api.falcon-mc.com/v1/client";

    // an answer that is late says nothing: the client stays
    const int TIMEOUT_MS = 4000;
    const size_t MAX_TRANSCRIPT = 16 * 1024;
    const size_t MAX_OFFER = 12 * 1024;
    const size_t MAX_REQUEST = 2 * 1024;
    const size_t MAX_CANDIDATES = 2 * 1024;
    const size_t MAX_DOCUMENT_SHAPE = 8 * 1024;
    const size_t MAX_HEADER = 256;
    const size_t MAX_KEY = 64;
    const size_t MAX_ASSOCIATION = 512;
    const size_t MAX_CHECKS = 64;
    // what the service reads at most about one client: a question that would grow past it is replaced
    const size_t MAX_EVIDENCE = 32 * 1024;
    // a flood of connections must not grow a queue of questions
    const size_t MAX_QUESTIONS = 256;
    const size_t MAX_HOP_LIMITS = 256;

    // evidence is a run of sections: what it is, three bytes of length, the bytes
    enum class Section : unsigned char { TransportTranscript = 1, Offer = 2, JoinRequest = 3, Batches = 4, Candidates = 5, Channels = 6,
                                       LoginShape = 7, IdentityShape = 8, Association = 9, Checks = 10,
                                       Join = 11, Device = 12 };

    void append(std::string &evidence, Section section, const std::string &bytes) {
        evidence.push_back((char) section);
        evidence.push_back((char) ((bytes.size() >> 16) & 255));
        evidence.push_back((char) ((bytes.size() >> 8) & 255));
        evidence.push_back((char) (bytes.size() & 255));
        evidence += bytes;
    }

    bool startsWith(const std::string &line, const char *prefix) {
        return line.compare(0, std::strlen(prefix), prefix) == 0;
    }

    // one document of a shape section: a letter, two bytes of length, the bytes
    void appendDocument(std::string &section, char tag, const std::string &bytes) {
        const size_t length = std::min<size_t>(bytes.size(), 0xffff);
        section.push_back(tag);
        section.push_back((char) ((length >> 8) & 255));
        section.push_back((char) (length & 255));
        section.append(bytes, 0, length);
    }

    // the part of a JWT before its first dot, decoded
    std::string jwtHeader(const std::string &jwt) {
        const size_t dot = jwt.find('.');
        return dot == std::string::npos ? std::string() : ConnectionRequest::decodeBase64Url(jwt.substr(0, dot));
    }

    // the value of the first offer line starting with prefix, as it was written; empty without one
    std::string offerValue(const std::string &offer, const char *prefix) {
        size_t start = 0;
        while (start < offer.size()) {
            size_t end = offer.find('\n', start);
            if (end == std::string::npos)
                end = offer.size();
            std::string line = offer.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (startsWith(line, prefix))
                return line.substr(std::strlen(prefix));
        }
        return std::string();
    }

    // the identity assertion as shapes: its envelope, the assertion inside, and the header of the signature
    // over the fingerprints, which names an algorithm and nothing else
    std::string identityShapes(const std::string &offer) {
        const std::string line = offerValue(offer, "a=identity:");
        if (line.empty())
            return std::string();
        const std::string envelope = ConnectionRequest::decodeBase64Url(line);
        const std::string assertion = ConnectionRequest::findJsonString(envelope, "assertion");
        const std::string fingerprints = ConnectionRequest::findJsonString(assertion, "fingerprints");

        std::string section;
        appendDocument(section, 'e', ClientAttestation::shapeOf(envelope, MAX_DOCUMENT_SHAPE));
        appendDocument(section, 'a', ClientAttestation::shapeOf(assertion, MAX_DOCUMENT_SHAPE));
        appendDocument(section, 'j', jwtHeader(fingerprints).substr(0, MAX_HEADER));
        return section;
    }

    // a candidate as the client wrote it, its addresses replaced by their family
    std::string withoutAddresses(const std::string &line) {
        // foundation, component, protocol, priority, address, port, then pairs
        std::string masked;
        size_t index = 0;
        size_t token = 0;
        bool afterRelated = false;
        while (index <= line.size()) {
            size_t space = line.find(' ', index);
            if (space == std::string::npos)
                space = line.size();
            const std::string word = line.substr(index, space - index);
            const bool address = token == 4 || afterRelated;
            if (!masked.empty())
                masked.push_back(' ');
            masked += address ? (word.find(':') != std::string::npos ? "v6" : "v4") : word;
            afterRelated = word == "raddr";
            token++;
            index = space + 1;
        }
        return masked;
    }

    // the candidates a client signalled, a line each, without their addresses
    std::string candidatesWithoutAddresses(const std::string &candidates) {
        std::string out;
        size_t start = 0;
        while (start < candidates.size()) {
            size_t end = candidates.find('\n', start);
            if (end == std::string::npos)
                end = candidates.size();
            std::string line = candidates.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty())
                continue;
            line = withoutAddresses(line);
            if (out.size() + line.size() + 1 > MAX_CANDIDATES)
                break;
            out += line;
            out.push_back('\n');
        }
        return out;
    }

    // the offer as the client wrote it, without what belongs to the player: the identity assertion
    // carries their account token and the candidates their addresses
    std::string withoutPersonalData(const std::string &offer) {
        std::string out;
        size_t start = 0;
        while (start < offer.size()) {
            size_t end = offer.find('\n', start);
            if (end == std::string::npos)
                end = offer.size();
            std::string line = offer.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();

            if (startsWith(line, "a=identity:")) {
                line = "a=identity:-";
            } else if (startsWith(line, "c=")) {
                line = "c=-";
            } else if (startsWith(line, "a=candidate:")) {
                line = withoutAddresses(line);
            }

            if (out.size() + line.size() + 1 > MAX_OFFER)
                break;
            out += line;
            out.push_back('\n');
        }
        return out;
    }
}

namespace {
    // the join request as the client wrote it, without the Host header: its value is this server's own
    // address
    std::string withoutServerAddress(const std::string &request) {
        std::string out;
        size_t start = 0;
        while (start < request.size()) {
            size_t end = request.find('\n', start);
            if (end == std::string::npos)
                end = request.size();
            std::string line = request.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();

            // the name is kept as written: only what follows the colon goes
            const size_t colon = line.find(':');
            if (colon == 4 && (line[0] == 'H' || line[0] == 'h') && (line[1] == 'O' || line[1] == 'o')
                && (line[2] == 'S' || line[2] == 's') && (line[3] == 'T' || line[3] == 't'))
                line = line.substr(0, colon + 1) + " -";

            if (out.size() + line.size() + 1 > MAX_REQUEST)
                break;
            out += line;
            out.push_back('\n');
        }
        return out;
    }
}

ClientAttestation &ClientAttestation::getInstance() {
    static ClientAttestation instance;
    return instance;
}

ClientAttestation::~ClientAttestation() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mStopping = true;
    }
    mWake.notify_all();
    if (mWorker.joinable())
        mWorker.join();
}

void ClientAttestation::inspect(const nethernet::Connection &connection) {
    // read before the transcript is taken: taking it forgets the session
    std::string association(MAX_ASSOCIATION, '\0');
    association.resize(falcon_transport_take_association(connection.getRemoteFingerprint().c_str(),
                                                         reinterpret_cast<unsigned char *>(&association[0]),
                                                         association.size()));
    const std::string fragment = offerValue(connection.getRemoteOffer(), "a=ice-ufrag:");
    const int hopLimit = falcon_transport_initial_hop_limit(fragment.c_str());
    if (hopLimit != 0 && isPublicAddress(connection.getNetworkIdentifier().getAddress())) {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mHopLimits.size() >= MAX_HOP_LIMITS)
            mHopLimits.pop_front();
        mHopLimits.emplace_back(connection.getNetworkIdentifier(), hopLimit);
    }
    std::string checks(MAX_CHECKS, '\0');
    checks.resize(falcon_transport_take_checks(fragment.c_str(), reinterpret_cast<unsigned char *>(&checks[0]),
                                               checks.size()));

    std::string transcript(MAX_TRANSCRIPT, '\0');
    transcript.resize(falcon_transport_take(connection.getRemoteFingerprint().c_str(),
                                            reinterpret_cast<unsigned char *>(&transcript[0]), transcript.size()));

    std::string evidence;
    append(evidence, Section::TransportTranscript, transcript);
    append(evidence, Section::Offer, withoutPersonalData(connection.getRemoteOffer()));
    append(evidence, Section::JoinRequest, withoutServerAddress(connection.getRemoteRequest()));
    append(evidence, Section::Candidates, candidatesWithoutAddresses(connection.getRemoteCandidates()));
    append(evidence, Section::Channels, connection.getRemoteChannels());
    const std::string identity = identityShapes(connection.getRemoteOffer());
    if (!identity.empty())
        append(evidence, Section::IdentityShape, identity);
    if (!association.empty())
        append(evidence, Section::Association, association);
    if (!checks.empty())
        append(evidence, Section::Checks, checks);
    _ask(connection.getNetworkIdentifier(), std::move(evidence));
}

void ClientAttestation::inspectJoin(const NetworkIdentifier &id, const JoinObservation &observation) {
    std::string evidence;
    append(evidence, Section::Join,
           std::string{(char) observation.mUnmatchedLoadingScreens, (char) observation.mLoadingScreensWithoutId,
                       (char) observation.mHandSetWhenReady, (char) observation.mEquipmentAfter,
                       (char) observation.mSkinHasEmotes, (char) observation.mEmoteListAfter});
    _ask(id, std::move(evidence));
}

void ClientAttestation::inspectLogin(const NetworkIdentifier &id, const std::string &authJwt,
                                     const std::string &clientJwt) {
    const std::string payload = ConnectionRequest::readJwtPayload(clientJwt);
    std::string section;
    appendDocument(section, 'i', shapeOf(authJwt, MAX_DOCUMENT_SHAPE));
    appendDocument(section, 'h', shapeOf(jwtHeader(clientJwt), MAX_DOCUMENT_SHAPE));
    appendDocument(section, 'p', shapeOf(payload, MAX_DOCUMENT_SHAPE));

    std::string evidence;
    append(evidence, Section::LoginShape, section);
    const std::string device = _device(id, ConnectionRequest::findJsonInt(payload, "DeviceOS", 0));
    if (!device.empty())
        append(evidence, Section::Device, device);
    _ask(id, std::move(evidence));
}

std::string ClientAttestation::_device(const NetworkIdentifier &id, int deviceOS) {
    std::lock_guard<std::mutex> lock(mMutex);
    const auto found = std::find_if(mHopLimits.begin(), mHopLimits.end(),
                                    [&id](const auto &entry) { return entry.first == id; });
    if (found == mHopLimits.end())
        return std::string();
    const int hopLimit = found->second;
    mHopLimits.erase(found);

    mHopLimitsSeen |= hopLimit == 64 ? 1 : hopLimit == 128 ? 2 : 4;
    return std::string{(char) std::clamp(deviceOS, 0, 255), (char) hopLimit, (char) mHopLimitsSeen};
}

bool ClientAttestation::isPublicAddress(const std::string &address) {
    if (address.find(':') != std::string::npos) {
        std::string lower = address;
        for (char &c: lower)
            c = (char) std::tolower((unsigned char) c);
        if (startsWith(lower, "::ffff:") && lower.find('.') != std::string::npos)
            return isPublicAddress(lower.substr(7));
        // 2000::/3 holds every address given out on the internet
        return lower[0] == '2' || lower[0] == '3';
    }

    unsigned int parts[4];
    char rest = 0;
    if (std::sscanf(address.c_str(), "%3u.%3u.%3u.%3u%c", &parts[0], &parts[1], &parts[2], &parts[3], &rest) != 4)
        return false;
    const unsigned int first = parts[0];
    const unsigned int second = parts[1];
    // this host, private networks, link local, and the range providers and mesh networks share
    return first != 0 && first != 10 && first != 127 && first < 224 && !(first == 172 && second >= 16 && second < 32)
           && !(first == 192 && second == 168) && !(first == 169 && second == 254)
           && !(first == 100 && second >= 64 && second < 128);
}

std::string ClientAttestation::shapeOf(const std::string &json, size_t limit) {
    std::string out;
    size_t index = 0;
    while (index < json.size() && out.size() < limit) {
        const char c = json[index];
        if (c == '"') {
            // to the closing quote, past escaped ones
            size_t end = index + 1;
            while (end < json.size() && json[end] != '"')
                end += json[end] == '\\' ? 2 : 1;
            size_t next = end + 1;
            while (next < json.size() && (json[next] == ' ' || json[next] == '\t' || json[next] == '\n'
                                          || json[next] == '\r'))
                next++;
            // a key names a field, so it stays; a value is the player's and goes, but for the escapes that tell
            // how it was encoded
            if (next < json.size() && json[next] == ':') {
                out += json.substr(index, std::min(end + 1, json.size()) - index).substr(0, MAX_KEY);
            } else {
                out.push_back('"');
                for (size_t at = index + 1; at + 5 < end; at++) {
                    if (json[at] != '\\')
                        continue;
                    if (json[at + 1] != 'u') {
                        at++;
                        continue;
                    }
                    const std::string code = json.substr(at + 2, 4);
                    std::string lower = code;
                    for (char &c: lower)
                        c = (char) std::tolower((unsigned char) c);
                    const bool control = lower[0] == '0' && lower[1] == '0' && (lower[2] == '0' || lower[2] == '1');
                    if (control || lower == "003c" || lower == "003e" || lower == "0026" || lower == "2028"
                        || lower == "2029")
                        out += "\\u" + code;
                    at += 5;
                }
                out.push_back('"');
            }
            index = end + 1;
        } else if (c >= '0' && c <= '9') {
            out.push_back('9');
            index++;
        } else {
            out.push_back(c);
            index++;
        }
    }
    return out.substr(0, limit);
}

void ClientAttestation::inspectSession(const NetworkIdentifier &id,
                                       const CompressedNetworkPeer::BatchTraits &batches) {
    // counts, two bytes each
    std::string counts;
    for (const unsigned short count: {batches.mBatches, batches.mCompressedBelowThreshold, batches.mOtherAlgorithm,
                                      batches.mCompared, batches.mNotReproduced}) {
        counts.push_back((char) (count >> 8));
        counts.push_back((char) (count & 255));
    }

    std::string evidence;
    append(evidence, Section::Batches, counts);
    _ask(id, std::move(evidence));
}

void ClientAttestation::_ask(const NetworkIdentifier &id, std::string evidence) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mStopping)
            return;

        // one question per client: a newer one joins what is still waiting, or replaces it when both would
        // not fit, so a client cannot fill the queue alone
        for (Question &question: mQuestions) {
            if (question.mId == id) {
                if (question.mEvidence.size() + evidence.size() <= MAX_EVIDENCE)
                    question.mEvidence += evidence;
                else
                    question.mEvidence = std::move(evidence);
                return;
            }
        }

        // full: the question is dropped and the client stays, as when the answer is late
        if (mQuestions.size() >= MAX_QUESTIONS)
            return;
        mQuestions.push_back(Question{id, std::move(evidence)});
        if (!mWorker.joinable())
            mWorker = std::thread([this]() { _run(); });
    }
    mWake.notify_one();
}

std::vector<NetworkIdentifier> ClientAttestation::takeRemovals() {
    std::lock_guard<std::mutex> lock(mMutex);
    std::vector<NetworkIdentifier> removals;
    removals.swap(mRemovals);
    return removals;
}

// an older service answered its score: a positive one still means remove
bool ClientAttestation::isRemoval(int status, const std::string &body) {
    if (status != 200 || body.empty() || body.size() > 8)
        return false;
    char *end = nullptr;
    const long verdict = std::strtol(body.c_str(), &end, 10);
    return end != body.c_str() && *end == '\0' && verdict > 0 && verdict <= 1000;
}

void ClientAttestation::_run() {
    falcon::setCurrentThreadName("Falcon-Attest");
    for (;;) {
        Question question;
        {
            std::unique_lock<std::mutex> lock(mMutex);
            mWake.wait(lock, [this]() { return mStopping || !mQuestions.empty(); });
            if (mStopping)
                return;
            question = std::move(mQuestions.front());
            mQuestions.pop_front();
        }

        // the service being away or wrong must never cost a player their place: only a clear answer counts
        HttpResponse response;
        std::string error;
        const HttpClient::Headers headers = {{"Content-Type", "application/octet-stream"}};
        if (!HttpClient::post(SERVICE, headers, question.mEvidence, response, error, TIMEOUT_MS)
            || !isRemoval(response.mStatus, response.mBody))
            continue;

        std::lock_guard<std::mutex> lock(mMutex);
        mRemovals.push_back(question.mId);
    }
}
