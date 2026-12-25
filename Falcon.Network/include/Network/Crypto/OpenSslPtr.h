#pragma once

#include <memory>

// OpenSSL's own names, declared again: most of the server includes this header, and none of it reads OpenSSL
typedef struct evp_pkey_st EVP_PKEY;
typedef struct evp_pkey_ctx_st EVP_PKEY_CTX;
typedef struct evp_md_ctx_st EVP_MD_CTX;
typedef struct evp_cipher_ctx_st EVP_CIPHER_CTX;

namespace crypto {

    struct PkeyDeleter {
        void operator()(EVP_PKEY *key) const;
    };

    struct PkeyCtxDeleter {
        void operator()(EVP_PKEY_CTX *context) const;
    };

    struct MdCtxDeleter {
        void operator()(EVP_MD_CTX *context) const;
    };

    struct CipherCtxDeleter {
        void operator()(EVP_CIPHER_CTX *context) const;
    };

    using PkeyPtr = std::unique_ptr<EVP_PKEY, PkeyDeleter>;
    using PkeyCtxPtr = std::unique_ptr<EVP_PKEY_CTX, PkeyCtxDeleter>;
    using MdCtxPtr = std::unique_ptr<EVP_MD_CTX, MdCtxDeleter>;
    using CipherCtxPtr = std::unique_ptr<EVP_CIPHER_CTX, CipherCtxDeleter>;

}
