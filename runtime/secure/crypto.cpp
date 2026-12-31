#include "../memory.hpp"
#include "../system.hpp"

#include <cerrno>
#include <climits>
#include <cstring>
#include <string>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

using namespace trust;

namespace {

constexpr int nonceSize = 12;
constexpr int tagSize = 16;

const EVP_MD *digestOf(int32_t name) {
  switch (name) {
  case 0:
    return EVP_sha256();
  case 1:
    return EVP_sha384();
  case 2:
    return EVP_sha512();
  case 3:
    return EVP_sha1();
  default:
    return EVP_md5();
  }
}

Array *bytesFrom(const unsigned char *data, size_t size) {
  Array *array = createArray(static_cast<int64_t>(size), 1, false, librarySite());
  if (size > 0) {
    std::memcpy(array->data, data, size);
  }
  return array;
}

unsigned char *bytesOf(Array *array) {
  return reinterpret_cast<unsigned char *>(array->data);
}

const unsigned char *raw(const char *text) {
  return reinterpret_cast<const unsigned char *>(text);
}

void requireSuccess(int result) {
  if (result != 1) {
    fail("OpenSSL could not do this", librarySite());
  }
}

EVP_MD_CTX *hasherOf(uint64_t handle) {
  return reinterpret_cast<EVP_MD_CTX *>(static_cast<uintptr_t>(handle));
}

}

extern "C" {

Array *trust_hash_data(int32_t name, const char *data, int64_t length) {
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int size = 0;
  requireSuccess(EVP_Digest(data, static_cast<size_t>(length), digest, &size, digestOf(name), nullptr));
  return bytesFrom(digest, size);
}

Array *trust_hash_bytes(int32_t name, const unsigned char *data, int64_t length) {
  return trust_hash_data(name, reinterpret_cast<const char *>(data), length);
}

uint64_t trust_create_hasher(int32_t name) {
  EVP_MD_CTX *hasher = EVP_MD_CTX_new();
  requireSuccess(EVP_DigestInit_ex(hasher, digestOf(name), nullptr));
  return reinterpret_cast<uintptr_t>(hasher);
}

void trust_update_hasher(uint64_t handle, const char *data, int64_t length) {
  requireSuccess(EVP_DigestUpdate(hasherOf(handle), data, static_cast<size_t>(length)));
}

void trust_update_hasher_bytes(uint64_t handle, const unsigned char *data, int64_t length) {
  requireSuccess(EVP_DigestUpdate(hasherOf(handle), data, static_cast<size_t>(length)));
}

Array *trust_finish_hasher(uint64_t handle) {
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int size = 0;
  requireSuccess(EVP_DigestFinal_ex(hasherOf(handle), digest, &size));
  return bytesFrom(digest, size);
}

void trust_free_hasher(uint64_t handle) {
  EVP_MD_CTX_free(hasherOf(handle));
}

Array *trust_sign_data(int32_t name, const unsigned char *key, int64_t keyLength, const char *data, int64_t length) {
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int size = 0;
  if (keyLength > INT_MAX || HMAC(digestOf(name), key, static_cast<int>(keyLength), raw(data),
                                  static_cast<size_t>(length), digest, &size) == nullptr) {
    requireSuccess(0);
  }
  return bytesFrom(digest, size);
}

Array *trust_derive_key(const char *password, int64_t passwordLength, const unsigned char *salt, int64_t saltLength,
                        double cost, int32_t length) {
  clearFailure();
  Array *array = createArray(length, 1, false, librarySite());
  if (EVP_PBE_scrypt(password, static_cast<size_t>(passwordLength), salt, static_cast<size_t>(saltLength),
                     static_cast<uint64_t>(cost), 8, 1, size_t(1) << 30, bytesOf(array),
                     static_cast<size_t>(length)) != 1) {
    setFailure(EINVAL);
  }
  return array;
}

Array *trust_encrypt_data(const unsigned char *key, int64_t, const char *data, int64_t length) {
  Array *array = createArray(length + nonceSize + tagSize, 1, false, librarySite());
  unsigned char *output = bytesOf(array);
  requireSuccess(RAND_bytes(output, nonceSize));
  EVP_CIPHER_CTX *cipher = EVP_CIPHER_CTX_new();
  int written = 0;
  requireSuccess(EVP_EncryptInit_ex(cipher, EVP_aes_256_gcm(), nullptr, key, output));
  requireSuccess(EVP_EncryptUpdate(cipher, output + nonceSize, &written, raw(data), static_cast<int>(length)));
  requireSuccess(EVP_EncryptFinal_ex(cipher, output + nonceSize + written, &written));
  requireSuccess(EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_GET_TAG, tagSize, output + nonceSize + length));
  EVP_CIPHER_CTX_free(cipher);
  return array;
}

Text trust_decrypt_data(const unsigned char *key, int64_t, const unsigned char *data, int64_t length) {
  clearFailure();
  int64_t size = length - nonceSize - tagSize;
  if (size < 0) {
    setFailure(EBADMSG);
    return {"", 0};
  }
  std::string output(static_cast<size_t>(size), '\0');
  auto *start = reinterpret_cast<unsigned char *>(output.data());
  EVP_CIPHER_CTX *cipher = EVP_CIPHER_CTX_new();
  int written = 0;
  requireSuccess(EVP_DecryptInit_ex(cipher, EVP_aes_256_gcm(), nullptr, key, data));
  requireSuccess(EVP_DecryptUpdate(cipher, start, &written, data + nonceSize, static_cast<int>(size)));
  unsigned char tag[tagSize];
  std::memcpy(tag, data + nonceSize + size, tagSize);
  requireSuccess(EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_SET_TAG, tagSize, tag));
  int isValid = EVP_DecryptFinal_ex(cipher, start + written, &written);
  EVP_CIPHER_CTX_free(cipher);
  if (isValid != 1) {
    setFailure(EBADMSG);
    return {"", 0};
  }
  Text text = copyText(output);
  OPENSSL_cleanse(output.data(), output.size());
  return text;
}

int32_t trust_equal_bytes(const unsigned char *left, int64_t leftLength, const unsigned char *right,
                          int64_t rightLength) {
  if (leftLength == rightLength && CRYPTO_memcmp(left, right, static_cast<size_t>(leftLength)) == 0) {
    return 1;
  }
  return 0;
}

}
