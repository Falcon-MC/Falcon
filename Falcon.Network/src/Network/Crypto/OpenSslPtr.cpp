#include "Network/Crypto/OpenSslPtr.h"

#include <openssl/evp.h>

namespace crypto {

    void PkeyDeleter::operator()(EVP_PKEY *key) const {
        EVP_PKEY_free(key);
    }

    void PkeyCtxDeleter::operator()(EVP_PKEY_CTX *context) const {
        EVP_PKEY_CTX_free(context);
    }

    void MdCtxDeleter::operator()(EVP_MD_CTX *context) const {
        EVP_MD_CTX_free(context);
    }

    void CipherCtxDeleter::operator()(EVP_CIPHER_CTX *context) const {
        EVP_CIPHER_CTX_free(context);
    }

}
