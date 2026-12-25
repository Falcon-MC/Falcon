#include "Network/Acme/AcmeCrypto.h"

#include "Network/Crypto/Base64.h"
#include "Network/Crypto/OpenSslObjects.h"
#include "Network/JsonText.h"

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/objects.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <utility>
#include <vector>

namespace acme {

    namespace {

        const int P256_COORDINATE_SIZE = 32;
        // uncompressed point at the end of a P-256 SubjectPublicKeyInfo: 0x04 || x || y
        const size_t P256_POINT_SIZE = 1 + 2 * P256_COORDINATE_SIZE;
        const char *const ACME_IDENTIFIER_OID = "1.3.6.1.5.5.7.1.31";
        const int64_t THIRTY_DAYS = 30LL * 24 * 3600;
        const long CHALLENGE_VALIDITY_SECONDS = 7L * 24 * 3600;
        const size_t MAX_COMMON_NAME = 64;
        const size_t MAX_DOMAIN = 253;
        const size_t MAX_LABEL = 63;

        std::string bioText(BIO *bio) {
            char *data = nullptr;
            const long length = BIO_get_mem_data(bio, &data);
            return length > 0 ? std::string(data, (size_t) length) : std::string();
        }

        // ub-common-name is 64: a longer name lives in the SAN alone, which is all ACME reads.
        // built apart: OpenSSL 4 hands out the subject of a certificate read-only
        crypto::X509NamePtr subjectName(const std::string &domain) {
            crypto::X509NamePtr name(X509_NAME_new());
            if (name == nullptr || domain.size() > MAX_COMMON_NAME)
                return name;
            if (X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC, (const unsigned char *) domain.c_str(),
                                           -1, -1, 0) != 1)
                return nullptr;
            return name;
        }

        crypto::X509ExtensionPtr subjectAltName(const std::string &domain) {
            const std::string value = "DNS:" + domain;
            return crypto::X509ExtensionPtr(X509V3_EXT_conf_nid(nullptr, nullptr, NID_subject_alt_name, value.c_str()));
        }

        crypto::X509Ptr readFirstCertificate(const std::string &chainPem) {
            crypto::BioPtr bio(BIO_new_mem_buf(chainPem.data(), (int) chainPem.size()));
            if (bio == nullptr)
                return nullptr;

            return crypto::X509Ptr(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
        }

        bool toUnixTime(const ASN1_TIME *time, int64_t &outSeconds) {
            crypto::Asn1TimePtr epoch(ASN1_TIME_set(nullptr, 0));
            int days = 0;
            int seconds = 0;
            const bool converted = epoch != nullptr && ASN1_TIME_diff(&days, &seconds, epoch.get(), time) == 1;
            if (converted)
                outSeconds = (int64_t) days * 86400 + seconds;
            return converted;
        }
    }

    EcKey::EcKey(crypto::PkeyPtr key) : mKey(std::move(key)) {
    }

    std::shared_ptr<EcKey> EcKey::generate() {
        EVP_PKEY *made = nullptr;
        const crypto::PkeyCtxPtr context(EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr));
        const bool generated = context != nullptr && EVP_PKEY_keygen_init(context.get()) == 1
                               && EVP_PKEY_CTX_set_ec_paramgen_curve_nid(context.get(), NID_X9_62_prime256v1) == 1
                               && EVP_PKEY_keygen(context.get(), &made) == 1;
        crypto::PkeyPtr key(made);
        if (!generated)
            return nullptr;

        return std::shared_ptr<EcKey>(new EcKey(std::move(key)));
    }

    std::shared_ptr<EcKey> EcKey::fromPem(const std::string &pem) {
        crypto::BioPtr bio(BIO_new_mem_buf(pem.data(), (int) pem.size()));
        if (bio == nullptr)
            return nullptr;

        crypto::PkeyPtr key(PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr));
        if (key == nullptr || EVP_PKEY_base_id(key.get()) != EVP_PKEY_EC || EVP_PKEY_bits(key.get()) != 256)
            return nullptr;

        return std::shared_ptr<EcKey>(new EcKey(std::move(key)));
    }

    std::string EcKey::toPem() const {
        crypto::BioPtr bio(BIO_new(BIO_s_mem()));
        if (bio == nullptr)
            return std::string();

        std::string pem;
        if (PEM_write_bio_PrivateKey(bio.get(), mKey.get(), nullptr, nullptr, 0, nullptr, nullptr) == 1)
            pem = bioText(bio.get());
        return pem;
    }

    std::string EcKey::jwk() const {
        const int length = i2d_PUBKEY(mKey.get(), nullptr);
        if (length <= (int) P256_POINT_SIZE)
            return std::string();

        std::vector<unsigned char> der((size_t) length);
        unsigned char *cursor = der.data();
        if (i2d_PUBKEY(mKey.get(), &cursor) != length)
            return std::string();

        const unsigned char *point = der.data() + der.size() - P256_POINT_SIZE;
        if (point[0] != 0x04)
            return std::string();

        const std::string x((const char *) point + 1, P256_COORDINATE_SIZE);
        const std::string y((const char *) point + 1 + P256_COORDINATE_SIZE, P256_COORDINATE_SIZE);
        return "{\"crv\":\"P-256\",\"kty\":\"EC\",\"x\":\"" + Base64::encodeUrl(x) + "\",\"y\":\""
               + Base64::encodeUrl(y) + "\"}";
    }

    std::string EcKey::thumbprint() const {
        const std::string key = jwk();
        return key.empty() ? std::string() : Base64::encodeUrl(sha256(key));
    }

    std::string EcKey::signEs256(const std::string &data) const {
        crypto::MdCtxPtr context(EVP_MD_CTX_new());
        if (context == nullptr)
            return std::string();

        size_t length = 0;
        std::vector<unsigned char> der;
        bool signedData = EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, mKey.get()) == 1
                          && EVP_DigestSign(context.get(), nullptr, &length, (const unsigned char *) data.data(),
                                            data.size()) == 1;
        if (signedData) {
            der.resize(length);
            signedData = EVP_DigestSign(context.get(), der.data(), &length, (const unsigned char *) data.data(),
                                        data.size()) == 1;
        }

        if (!signedData)
            return std::string();

        // JWS wants the fixed-size r || s, OpenSSL emits DER
        const unsigned char *cursor = der.data();
        crypto::EcdsaSigPtr signature(d2i_ECDSA_SIG(nullptr, &cursor, (long) length));
        if (signature == nullptr)
            return std::string();

        const BIGNUM *r = nullptr;
        const BIGNUM *s = nullptr;
        ECDSA_SIG_get0(signature.get(), &r, &s);

        std::string raw(2 * P256_COORDINATE_SIZE, '\0');
        const bool converted = BN_bn2binpad(r, (unsigned char *) &raw[0], P256_COORDINATE_SIZE) == P256_COORDINATE_SIZE
                               && BN_bn2binpad(s, (unsigned char *) &raw[P256_COORDINATE_SIZE],
                                               P256_COORDINATE_SIZE) == P256_COORDINATE_SIZE;
        return converted ? raw : std::string();
    }

    bool EcKey::verifyEs256(const std::string &data, const std::string &signature) const {
        if (signature.size() != 2 * P256_COORDINATE_SIZE)
            return false;

        crypto::BignumPtr r(BN_bin2bn((const unsigned char *) signature.data(), P256_COORDINATE_SIZE, nullptr));
        crypto::BignumPtr s(BN_bin2bn((const unsigned char *) signature.data() + P256_COORDINATE_SIZE,
                                      P256_COORDINATE_SIZE, nullptr));
        crypto::EcdsaSigPtr ecdsa(ECDSA_SIG_new());
        if (r == nullptr || s == nullptr || ecdsa == nullptr)
            return false;

        // set0 hands the numbers over to the signature
        if (ECDSA_SIG_set0(ecdsa.get(), r.get(), s.get()) != 1)
            return false;
        r.release();
        s.release();

        const int length = i2d_ECDSA_SIG(ecdsa.get(), nullptr);
        std::vector<unsigned char> der(length > 0 ? (size_t) length : 0);
        unsigned char *cursor = der.data();
        const bool encoded = length > 0 && i2d_ECDSA_SIG(ecdsa.get(), &cursor) == length;
        if (!encoded)
            return false;

        crypto::MdCtxPtr context(EVP_MD_CTX_new());
        const bool verified = context != nullptr
                              && EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, mKey.get()) == 1
                              && EVP_DigestVerify(context.get(), der.data(), der.size(),
                                                  (const unsigned char *) data.data(), data.size()) == 1;
        return verified;
    }

    std::string normalizeDomain(const std::string &domain) {
        std::string lowered = domain;
        for (char &character: lowered)
            character = (char) std::tolower((unsigned char) character);
        return lowered;
    }

    bool isDomain(const std::string &domain) {
        if (domain.empty() || domain.size() > MAX_DOMAIN || domain != normalizeDomain(domain))
            return false;

        size_t labels = 0;
        size_t start = 0;
        bool numericLast = false;
        while (start <= domain.size()) {
            size_t end = domain.find('.', start);
            if (end == std::string::npos)
                end = domain.size();

            const std::string label = domain.substr(start, end - start);
            if (label.empty() || label.size() > MAX_LABEL || label.front() == '-' || label.back() == '-')
                return false;

            numericLast = true;
            for (char character: label) {
                const unsigned char byte = (unsigned char) character;
                if (!std::isalnum(byte) && byte != '-')
                    return false;
                if (!std::isdigit(byte))
                    numericLast = false;
            }

            ++labels;
            start = end + 1;
        }

        // a numeric top label is an IPv4 address, never a public name
        return labels >= 2 && !numericLast;
    }

    std::string sha256(const std::string &data) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (EVP_Digest(data.data(), data.size(), digest, &length, EVP_sha256(), nullptr) != 1)
            return std::string();
        return std::string((const char *) digest, length);
    }

    std::string signJws(const EcKey &key, const std::string &url, const std::string &nonce, const std::string &kid,
                        const std::string &payload) {
        std::string header = "{\"alg\":\"ES256\",";
        if (kid.empty())
            header += "\"jwk\":" + key.jwk() + ",";
        else
            header += "\"kid\":" + JsonText::quote(kid) + ",";
        header += "\"nonce\":" + JsonText::quote(nonce) + ",\"url\":" + JsonText::quote(url) + "}";

        // POST-as-GET signs an empty payload, not "{}"
        const std::string protectedPart = Base64::encodeUrl(header);
        const std::string payloadPart = Base64::encodeUrl(payload);
        const std::string signature = key.signEs256(protectedPart + "." + payloadPart);
        if (signature.empty())
            return std::string();

        return "{\"protected\":\"" + protectedPart + "\",\"payload\":\"" + payloadPart + "\",\"signature\":\""
               + Base64::encodeUrl(signature) + "\"}";
    }

    std::string keyAuthorization(const std::string &token, const EcKey &accountKey) {
        return token + "." + accountKey.thumbprint();
    }

    std::string createCsr(const EcKey &certificateKey, const std::string &domain) {
        if (!isDomain(domain))
            return std::string();

        crypto::X509ReqPtr request(X509_REQ_new());
        STACK_OF(X509_EXTENSION) *extensions = sk_X509_EXTENSION_new_null();
        crypto::X509ExtensionPtr names = subjectAltName(domain);
        crypto::X509NamePtr subject = subjectName(domain);
        std::string der;

        const bool built = request != nullptr && extensions != nullptr && names != nullptr && subject != nullptr
                           && X509_REQ_set_version(request.get(), 0) == 1
                           && X509_REQ_set_subject_name(request.get(), subject.get()) == 1
                           && X509_REQ_set_pubkey(request.get(), certificateKey.get()) == 1
                           && sk_X509_EXTENSION_push(extensions, names.get()) > 0;
        if (built)
            names.release();

        if (built && X509_REQ_add_extensions(request.get(), extensions) == 1
            && X509_REQ_sign(request.get(), certificateKey.get(), EVP_sha256()) > 0) {
            const int length = i2d_X509_REQ(request.get(), nullptr);
            if (length > 0) {
                der.resize((size_t) length);
                unsigned char *cursor = (unsigned char *) &der[0];
                if (i2d_X509_REQ(request.get(), &cursor) != length)
                    der.clear();
            }
        }

        sk_X509_EXTENSION_pop_free(extensions, X509_EXTENSION_free);
        return der;
    }

    bool createTlsAlpnCertificate(const std::string &domain, const std::string &keyAuthorization,
                                  std::string &outCertificatePem, std::string &outKeyPem) {
        if (!isDomain(domain))
            return false;

        const std::shared_ptr<EcKey> key = EcKey::generate();
        if (key == nullptr)
            return false;

        // extnValue holds the DER of an OCTET STRING with the 32-byte digest
        const std::string digest = sha256(keyAuthorization);
        std::string identifier;
        identifier.push_back((char) 0x04);
        identifier.push_back((char) digest.size());
        identifier += digest;

        crypto::X509Ptr certificate(X509_new());
        crypto::Asn1ObjectPtr oid(OBJ_txt2obj(ACME_IDENTIFIER_OID, 1));
        crypto::Asn1OctetStringPtr value(ASN1_OCTET_STRING_new());
        crypto::X509ExtensionPtr acmeIdentifier;
        crypto::X509ExtensionPtr names = subjectAltName(domain);
        crypto::X509NamePtr subject = subjectName(domain);
        unsigned char serial[16];
        crypto::BignumPtr serialNumber;

        bool built = certificate != nullptr && oid != nullptr && value != nullptr && names != nullptr
                     && subject != nullptr
                     && RAND_bytes(serial, sizeof(serial)) == 1
                     && ASN1_OCTET_STRING_set(value.get(), (const unsigned char *) identifier.data(),
                                              (int) identifier.size()) == 1;
        if (built) {
            serial[0] &= 0x7f;
            serialNumber.reset(BN_bin2bn(serial, sizeof(serial), nullptr));
            acmeIdentifier.reset(X509_EXTENSION_create_by_OBJ(nullptr, oid.get(), 1, value.get()));
            built = serialNumber != nullptr && acmeIdentifier != nullptr
                    && X509_set_version(certificate.get(), 2) == 1
                    && BN_to_ASN1_INTEGER(serialNumber.get(), X509_get_serialNumber(certificate.get())) != nullptr
                    && X509_gmtime_adj(X509_getm_notBefore(certificate.get()), 0) != nullptr
                    && X509_gmtime_adj(X509_getm_notAfter(certificate.get()), CHALLENGE_VALIDITY_SECONDS) != nullptr
                    && X509_set_subject_name(certificate.get(), subject.get()) == 1
                    && X509_set_issuer_name(certificate.get(), subject.get()) == 1
                    && X509_set_pubkey(certificate.get(), key->get()) == 1
                    && X509_add_ext(certificate.get(), names.get(), -1) == 1
                    && X509_add_ext(certificate.get(), acmeIdentifier.get(), -1) == 1
                    && X509_sign(certificate.get(), key->get(), EVP_sha256()) > 0;
        }

        if (built) {
            crypto::BioPtr bio(BIO_new(BIO_s_mem()));
            built = bio != nullptr && PEM_write_bio_X509(bio.get(), certificate.get()) == 1;
            if (built)
                outCertificatePem = bioText(bio.get());
            outKeyPem = key->toPem();
            built = built && !outKeyPem.empty();
        }

        return built;
    }

    bool readValidity(const std::string &chainPem, int64_t &outNotBefore, int64_t &outNotAfter) {
        const crypto::X509Ptr certificate = readFirstCertificate(chainPem);
        if (certificate == nullptr)
            return false;

        return toUnixTime(X509_get0_notBefore(certificate.get()), outNotBefore)
               && toUnixTime(X509_get0_notAfter(certificate.get()), outNotAfter);
    }

    bool certificateCovers(const std::string &chainPem, const std::string &domain) {
        const crypto::X509Ptr certificate = readFirstCertificate(chainPem);
        if (certificate == nullptr)
            return false;

        return X509_check_host(certificate.get(), domain.c_str(), domain.size(), 0, nullptr) == 1;
    }

    bool keyMatches(const std::string &chainPem, const EcKey &key) {
        const crypto::X509Ptr certificate = readFirstCertificate(chainPem);
        if (certificate == nullptr)
            return false;

        return X509_check_private_key(certificate.get(), key.get()) == 1;
    }

    int64_t renewalTime(int64_t notBefore, int64_t notAfter) {
        const int64_t lifetime = std::max<int64_t>(notAfter - notBefore, 0);
        return notAfter - std::min(THIRTY_DAYS, lifetime / 3);
    }

}
