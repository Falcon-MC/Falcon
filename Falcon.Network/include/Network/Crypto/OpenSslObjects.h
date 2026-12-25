#pragma once

// for sources only: it reads OpenSSL, unlike OpenSslPtr.h
#include "Network/Crypto/OpenSslPtr.h"

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/ecdsa.h>
#include <openssl/x509.h>

#include <memory>

namespace crypto {

    template <auto Free>
    struct Release {
        template <typename Object>
        void operator()(Object *object) const {
            Free(object);
        }
    };

    using BioPtr = std::unique_ptr<BIO, Release<BIO_free>>;
    using BignumPtr = std::unique_ptr<BIGNUM, Release<BN_free>>;
    using EcdsaSigPtr = std::unique_ptr<ECDSA_SIG, Release<ECDSA_SIG_free>>;
    using X509Ptr = std::unique_ptr<X509, Release<X509_free>>;
    using X509NamePtr = std::unique_ptr<X509_NAME, Release<X509_NAME_free>>;
    using X509ExtensionPtr = std::unique_ptr<X509_EXTENSION, Release<X509_EXTENSION_free>>;
    using X509ReqPtr = std::unique_ptr<X509_REQ, Release<X509_REQ_free>>;
    using Asn1ObjectPtr = std::unique_ptr<ASN1_OBJECT, Release<ASN1_OBJECT_free>>;
    using Asn1OctetStringPtr = std::unique_ptr<ASN1_OCTET_STRING, Release<ASN1_OCTET_STRING_free>>;
    using Asn1TimePtr = std::unique_ptr<ASN1_TIME, Release<ASN1_TIME_free>>;

}
