#include "crypto/host_crypto.h"

#include <algorithm>
#include <climits>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/params.h>

// Linux provider: OpenSSL 3+ EVP. CMAC goes through the EVP_MAC "CMAC" algorithm.

namespace sshd::crypto {
namespace {

constexpr std::size_t kMaxChunk = std::size_t{1} << 30;  // EVP update lengths are int

const EVP_CIPHER* aesCipher(std::size_t key_size, bool cbc) {
    if (key_size == 16) {
        return cbc ? EVP_aes_128_cbc() : EVP_aes_128_ecb();
    }
    if (key_size == 32) {
        return cbc ? EVP_aes_256_cbc() : EVP_aes_256_ecb();
    }
    return nullptr;
}

bool aesCrypt(bool encrypt, bool cbc, std::span<const std::uint8_t> key, const Block16* iv,
              std::span<const std::uint8_t> in, std::uint8_t* out) {
    const EVP_CIPHER* cipher = aesCipher(key.size(), cbc);
    if (cipher == nullptr || in.size() % 16 != 0) {
        return false;
    }
    if (in.empty()) {
        return true;
    }
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) {
        return false;
    }
    bool ok = EVP_CipherInit_ex(ctx, cipher, nullptr, key.data(), iv != nullptr ? iv->data() : nullptr,
                                encrypt ? 1 : 0) == 1 &&
              EVP_CIPHER_CTX_set_padding(ctx, 0) == 1;
    for (std::size_t at = 0; ok && at < in.size();) {
        const std::size_t chunk = std::min(in.size() - at, kMaxChunk);
        int moved = 0;
        ok = EVP_CipherUpdate(ctx, out + at, &moved, in.data() + at, static_cast<int>(chunk)) == 1 &&
             static_cast<std::size_t>(moved) == chunk;
        at += chunk;
    }
    if (ok) {
        int tail = 0;
        ok = EVP_CipherFinal_ex(ctx, out + in.size(), &tail) == 1 && tail == 0;
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

}  // namespace

bool aesEcbEncrypt(std::span<const std::uint8_t> key, std::span<const std::uint8_t> in, std::uint8_t* out) {
    return aesCrypt(true, false, key, nullptr, in, out);
}

bool aesCbcEncrypt(std::span<const std::uint8_t> key, const Block16& iv, std::span<const std::uint8_t> in,
                   std::uint8_t* out) {
    return aesCrypt(true, true, key, &iv, in, out);
}

bool aesCbcDecrypt(std::span<const std::uint8_t> key, const Block16& iv, std::span<const std::uint8_t> in,
                   std::uint8_t* out) {
    return aesCrypt(false, true, key, &iv, in, out);
}

bool aesCmac(std::span<const std::uint8_t> key, std::span<const std::uint8_t> data, Block16& out) {
    if (key.size() != 16) {
        return false;
    }
    EVP_MAC* mac = EVP_MAC_fetch(nullptr, "CMAC", nullptr);
    if (mac == nullptr) {
        return false;
    }
    EVP_MAC_CTX* ctx = EVP_MAC_CTX_new(mac);
    char cipherName[] = "AES-128-CBC";
    OSSL_PARAM params[] = {OSSL_PARAM_construct_utf8_string("cipher", cipherName, 0), OSSL_PARAM_construct_end()};
    bool ok = ctx != nullptr && EVP_MAC_init(ctx, key.data(), key.size(), params) == 1;
    for (std::size_t at = 0; ok && at < data.size();) {
        const std::size_t chunk = std::min(data.size() - at, kMaxChunk);
        ok = EVP_MAC_update(ctx, data.data() + at, chunk) == 1;
        at += chunk;
    }
    std::size_t written = 0;
    ok = ok && EVP_MAC_final(ctx, out.data(), &written, out.size()) == 1 && written == out.size();
    EVP_MAC_CTX_free(ctx);
    EVP_MAC_free(mac);
    return ok;
}

bool hmacSha1(std::span<const std::uint8_t> key, std::span<const std::uint8_t> data, Sha1Digest& out) {
    if (key.size() > INT_MAX) {
        return false;
    }
    unsigned int written = 0;
    const std::uint8_t dummy = 0;
    return HMAC(EVP_sha1(), key.empty() ? &dummy : key.data(), static_cast<int>(key.size()),
                data.empty() ? &dummy : data.data(), data.size(), out.data(), &written) != nullptr &&
           written == out.size();
}

bool sha256(std::span<const std::uint8_t> data, Sha256Digest& out) {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (ctx == nullptr) {
        return false;
    }
    bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1;
    for (std::size_t at = 0; ok && at < data.size();) {
        const std::size_t chunk = std::min(data.size() - at, kMaxChunk);
        ok = EVP_DigestUpdate(ctx, data.data() + at, chunk) == 1;
        at += chunk;
    }
    unsigned int written = 0;
    ok = ok && EVP_DigestFinal_ex(ctx, out.data(), &written) == 1 && written == out.size();
    EVP_MD_CTX_free(ctx);
    return ok;
}

}  // namespace sshd::crypto
