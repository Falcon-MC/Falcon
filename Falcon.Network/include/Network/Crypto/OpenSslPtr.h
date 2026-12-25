#pragma once

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include <memory>

namespace crypto {

    struct PkeyDeleter {
        void operator()(EVP_PKEY *key) const { EVP_PKEY_free(key); }
    };

    struct MdCtxDeleter {
        void operator()(EVP_MD_CTX *context) const { EVP_MD_CTX_free(context); }
    };

    struct CipherCtxDeleter {
        void operator()(EVP_CIPHER_CTX *context) const { EVP_CIPHER_CTX_free(context); }
    };

    struct BioDeleter {
        void operator()(BIO *bio) const { BIO_free(bio); }
    };

    struct BignumDeleter {
        void operator()(BIGNUM *number) const { BN_free(number); }
    };

    struct EcdsaSigDeleter {
        void operator()(ECDSA_SIG *signature) const { ECDSA_SIG_free(signature); }
    };

    struct X509Deleter {
        void operator()(X509 *certificate) const { X509_free(certificate); }
    };

    struct X509NameDeleter {
        void operator()(X509_NAME *name) const { X509_NAME_free(name); }
    };

    struct X509ExtensionDeleter {
        void operator()(X509_EXTENSION *extension) const { X509_EXTENSION_free(extension); }
    };

    struct X509ReqDeleter {
        void operator()(X509_REQ *request) const { X509_REQ_free(request); }
    };

    struct Asn1ObjectDeleter {
        void operator()(ASN1_OBJECT *object) const { ASN1_OBJECT_free(object); }
    };

    struct Asn1OctetStringDeleter {
        void operator()(ASN1_OCTET_STRING *string) const { ASN1_OCTET_STRING_free(string); }
    };

    struct Asn1TimeDeleter {
        void operator()(ASN1_TIME *time) const { ASN1_TIME_free(time); }
    };

    using PkeyPtr = std::unique_ptr<EVP_PKEY, PkeyDeleter>;
    using MdCtxPtr = std::unique_ptr<EVP_MD_CTX, MdCtxDeleter>;
    using CipherCtxPtr = std::unique_ptr<EVP_CIPHER_CTX, CipherCtxDeleter>;
    using BioPtr = std::unique_ptr<BIO, BioDeleter>;
    using BignumPtr = std::unique_ptr<BIGNUM, BignumDeleter>;
    using EcdsaSigPtr = std::unique_ptr<ECDSA_SIG, EcdsaSigDeleter>;
    using X509Ptr = std::unique_ptr<X509, X509Deleter>;
    using X509NamePtr = std::unique_ptr<X509_NAME, X509NameDeleter>;
    using X509ExtensionPtr = std::unique_ptr<X509_EXTENSION, X509ExtensionDeleter>;
    using X509ReqPtr = std::unique_ptr<X509_REQ, X509ReqDeleter>;
    using Asn1ObjectPtr = std::unique_ptr<ASN1_OBJECT, Asn1ObjectDeleter>;
    using Asn1OctetStringPtr = std::unique_ptr<ASN1_OCTET_STRING, Asn1OctetStringDeleter>;
    using Asn1TimePtr = std::unique_ptr<ASN1_TIME, Asn1TimeDeleter>;

}
