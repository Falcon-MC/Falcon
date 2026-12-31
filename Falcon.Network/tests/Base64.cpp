#include "Network/Crypto/Base64.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void decodesWithAndWithoutPadding() {
        const std::string expected[] = {"", "A", "AA", "AAA"};
        for (const std::string &data: expected) {
            std::string padded = Base64::encode(data);
            std::string decoded;
            require(Base64::decode(padded, decoded) && decoded == data, "refused " + padded);
            require(Base64::decodeUrl(padded, decoded) && decoded == data, "refused " + padded + " as base64url");
            while (!padded.empty() && padded.back() == '=')
                padded.pop_back();
            require(Base64::decode(padded, decoded) && decoded == data, "refused " + padded + " without padding");
        }

        const std::string bytes = "\xfb\xff\xfe";
        std::string decoded;
        require(Base64::decode("+//+", decoded) && decoded == bytes && !Base64::decode("-__-", decoded),
                "the standard alphabet is wrong");
        require(Base64::decodeUrl("-__-", decoded) && decoded == bytes && !Base64::decodeUrl("+//+", decoded),
                "the url alphabet is wrong");
    }

    void refusesWhatNoEncoderWrites() {
        for (const char *text: {"Q", "QQ==junk", "QQ==QQ==", "QQ=", "QQ===", "QUE==", "QUFB=", "=", "==", "====", "Q=Q=",
                                "QQ ==", "QQ==\n"}) {
            std::string decoded;
            require(!Base64::decode(text, decoded), std::string("accepted ") + text);
            require(!Base64::decodeUrl(text, decoded), std::string("accepted ") + text + " as base64url");
        }
    }
}

int main() {
    try {
        decodesWithAndWithoutPadding();
        refusesWhatNoEncoderWrites();
    } catch (const std::exception &error) {
        std::cout << "FAIL: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "PASS: base64" << std::endl;
    return 0;
}
