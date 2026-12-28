/**
 * @file test_main.cpp
 * @brief Tests the encryption against official values, the keys, and that a
 *        changed message is always rejected.
 */
#include <unity.h>

#include <cstring>

#include "../support/MemoryStorage.h"
#include "../support/SampleMessages.h"
#include "nowtree/internal/FrameSecurity.h"
#include "nowtree/internal/NetworkKeys.h"
#include "nowtree/platform/MbedtlsCrypto.h"

using namespace samples;
using nowtree::platform::MbedtlsCrypto;

static const uint8_t kKey[kKeyBytes] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

void setUp() {}
void tearDown() {}

static void assertError(Error expected, Error actual) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(expected), static_cast<uint8_t>(actual));
}

// NIST SP 800-38C, example 3. It has the same nonce and tag sizes as NowTree.
static void test_ccm_official_vector() {
  uint8_t key[kKeyBytes];
  uint8_t nonce[kNonceBytes];
  uint8_t header[20];
  uint8_t data[24];
  uint8_t plain[24];
  for (size_t i = 0; i < sizeof(key); ++i)
    key[i] = static_cast<uint8_t>(0x40 + i);
  for (size_t i = 0; i < sizeof(nonce); ++i)
    nonce[i] = static_cast<uint8_t>(0x10 + i);
  for (size_t i = 0; i < sizeof(header); ++i)
    header[i] = static_cast<uint8_t>(i);
  for (size_t i = 0; i < sizeof(data); ++i)
    plain[i] = data[i] = static_cast<uint8_t>(0x20 + i);
  const uint8_t expected[24] = {0xe3, 0xb2, 0x01, 0xa9, 0xf5, 0xb7, 0x1a, 0x7a,
                                0x9b, 0x1c, 0xea, 0xec, 0xcd, 0x97, 0xe7, 0x0b,
                                0x61, 0x76, 0xaa, 0xd9, 0xa4, 0x42, 0x8a, 0xa5};
  const uint8_t expectedTag[8] = {0x48, 0x43, 0x92, 0xfb, 0xc1, 0xb0, 0x99, 0x51};

  MbedtlsCrypto crypto;
  uint8_t tag[kTagBytes];
  assertError(Error::Ok, crypto.setKey(key));
  assertError(Error::Ok, crypto.encrypt(nonce, header, sizeof(header), data, sizeof(data), tag));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, data, sizeof(data));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expectedTag, tag, sizeof(tag));

  bool authentic = false;
  assertError(Error::Ok,
              crypto.decrypt(nonce, header, sizeof(header), data, sizeof(data), tag, authentic));
  TEST_ASSERT_TRUE(authentic);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(plain, data, sizeof(data));
}

// RFC 7914, section 11.
static void test_pbkdf2_official_vectors() {
  MbedtlsCrypto crypto;
  uint8_t out[64];
  const uint8_t first[64] = {0x55, 0xac, 0x04, 0x6e, 0x56, 0xe3, 0x08, 0x9f, 0xec, 0x16, 0x91,
                             0xc2, 0x25, 0x44, 0xb6, 0x05, 0xf9, 0x41, 0x85, 0x21, 0x6d, 0xde,
                             0x04, 0x65, 0xe6, 0x8b, 0x9d, 0x57, 0xc2, 0x0d, 0xac, 0xbc, 0x49,
                             0xca, 0x9c, 0xcc, 0xf1, 0x79, 0xb6, 0x45, 0x99, 0x16, 0x64, 0xb3,
                             0x9d, 0x77, 0xef, 0x31, 0x7c, 0x71, 0xb8, 0x45, 0xb1, 0xe3, 0x0b,
                             0xd5, 0x09, 0x11, 0x20, 0x41, 0xd3, 0xa1, 0x97, 0x83};
  assertError(Error::Ok,
              crypto.deriveKey(reinterpret_cast<const uint8_t*>("passwd"), 6,
                               reinterpret_cast<const uint8_t*>("salt"), 4, 1, out, sizeof(out)));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(first, out, sizeof(out));

  const uint8_t second[64] = {0x4d, 0xdc, 0xd8, 0xf6, 0x0b, 0x98, 0xbe, 0x21, 0x83, 0x0c, 0xee,
                              0x5e, 0xf2, 0x27, 0x01, 0xf9, 0x64, 0x1a, 0x44, 0x18, 0xd0, 0x4c,
                              0x04, 0x14, 0xae, 0xff, 0x08, 0x87, 0x6b, 0x34, 0xab, 0x56, 0xa1,
                              0xd4, 0x25, 0xa1, 0x22, 0x58, 0x33, 0x54, 0x9a, 0xdb, 0x84, 0x1b,
                              0x51, 0xc9, 0xb3, 0x17, 0x6a, 0x27, 0x2b, 0xde, 0xbb, 0xa1, 0xd0,
                              0x78, 0x47, 0x8f, 0x62, 0xb3, 0x97, 0xf3, 0x3c, 0x8d};
  assertError(Error::Ok, crypto.deriveKey(reinterpret_cast<const uint8_t*>("Password"), 8,
                                          reinterpret_cast<const uint8_t*>("NaCl"), 4, 80000, out,
                                          sizeof(out)));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(second, out, sizeof(out));
}

static void test_crypto_needs_a_key() {
  MbedtlsCrypto crypto;
  uint8_t nonce[kNonceBytes] = {0};
  uint8_t tag[kTagBytes] = {0};
  uint8_t data[4] = {0};
  bool authentic = true;
  assertError(Error::CryptoFailed, crypto.encrypt(nonce, nullptr, 0, data, 4, tag));
  assertError(Error::Ok, crypto.setKey(kKey));
  assertError(Error::Ok, crypto.encrypt(nonce, nullptr, 0, data, 4, tag));
  crypto.clearKey();
  crypto.clearKey();
  assertError(Error::CryptoFailed, crypto.decrypt(nonce, nullptr, 0, data, 4, tag, authentic));
  TEST_ASSERT_FALSE(authentic);
}

// The expected bytes come from Python: hashlib.pbkdf2_hmac("sha256",
// b"correct horse battery", b"home", 10000, 20). A change here means that
// new nodes cannot talk to old ones.
static void test_network_keys_never_change() {
  const uint8_t expected[20] = {0x44, 0xae, 0xe5, 0x6e, 0xa1, 0xd2, 0x86, 0xf5, 0xd0, 0x8f,
                                0x6b, 0x14, 0xcc, 0x96, 0xe2, 0xd8, 0xeb, 0x36, 0xc3, 0x87};
  MbedtlsCrypto crypto;
  NetworkKeys keys = NetworkKeys();
  assertError(Error::Ok, deriveNetworkKeys(crypto, "home", "correct horse battery", keys));
  const uint32_t id = static_cast<uint32_t>(expected[0]) | static_cast<uint32_t>(expected[1]) << 8 |
                      static_cast<uint32_t>(expected[2]) << 16 |
                      static_cast<uint32_t>(expected[3]) << 24;
  TEST_ASSERT_EQUAL_HEX32(id, keys.networkId);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected + 4, keys.key, kKeyBytes);
  keys.wipe();
  const uint8_t zeros[kKeyBytes] = {0};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(zeros, keys.key, kKeyBytes);
  TEST_ASSERT_EQUAL(0, keys.networkId);
}

/// Counts the slow calculations.
class CountingCrypto : public MbedtlsCrypto {
 public:
  Error deriveKey(const uint8_t* password, size_t passwordSize, const uint8_t* salt,
                  size_t saltSize, uint32_t iterations, uint8_t* out, size_t outSize) override {
    if (iterations == kKeyIterations) {
      ++slowCalls;
    }
    return MbedtlsCrypto::deriveKey(password, passwordSize, salt, saltSize, iterations, out,
                                    outSize);
  }
  int slowCalls = 0;
};

static void test_saved_keys() {
  CountingCrypto crypto;
  MemoryStorage storage;
  NetworkKeys first = NetworkKeys();
  NetworkKeys second = NetworkKeys();
  assertError(Error::Ok, loadNetworkKeys(crypto, storage, "home", "password one", first));
  assertError(Error::Ok, loadNetworkKeys(crypto, storage, "home", "password one", second));
  TEST_ASSERT_EQUAL(1, crypto.slowCalls);
  TEST_ASSERT_EQUAL_HEX32(first.networkId, second.networkId);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(first.key, second.key, kKeyBytes);

  // Another password or name must not get the old key.
  assertError(Error::Ok, loadNetworkKeys(crypto, storage, "home", "password two", second));
  TEST_ASSERT_EQUAL(2, crypto.slowCalls);
  TEST_ASSERT_FALSE(memcmp(first.key, second.key, kKeyBytes) == 0);
  assertError(Error::Ok, loadNetworkKeys(crypto, storage, "work", "password two", second));
  TEST_ASSERT_EQUAL(3, crypto.slowCalls);

  // Storage problems only cost time.
  storage.failReads = true;
  storage.nextWrite = MemoryStorage::NextWrite::LostBefore;
  assertError(Error::Ok, loadNetworkKeys(crypto, storage, "home", "password one", second));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(first.key, second.key, kKeyBytes);

  assertError(Error::InvalidArgument, loadNetworkKeys(crypto, storage, "", "password", second));
  assertError(Error::InvalidArgument, deriveNetworkKeys(crypto, "home", nullptr, second));
  assertError(Error::InvalidArgument,
              loadNetworkKeys(crypto, storage, "a name with more than 32 letters.", "x", second));
}

/// Receives a message like a node does: early checks, signature, then content.
static bool accepted(FrameSecurity& security, const uint8_t* frame, size_t size, uint8_t* plain,
                     size_t capacity) {
  FrameInfo info = FrameInfo();
  if (inspect(frame, size, kNetworkId, kMaxFrameBytesV1, info) != CodecResult::Ok) {
    return false;
  }
  bool authentic = false;
  assertError(Error::Ok, security.open(frame, size, info, plain, capacity, authentic));
  return authentic;
}

static void test_every_changed_bit_is_rejected() {
  MbedtlsCrypto crypto;
  assertError(Error::Ok, crypto.setKey(kKey));
  FrameSecurity security(crypto);
  for (MessageType type : kAllTypes) {
    uint8_t original[250];
    uint8_t sealed[250];
    uint8_t plain[250];
    FrameBuffer out = {original, sizeof(original), 0};
    TEST_ASSERT_TRUE(write(type, out) == CodecResult::Ok);
    memcpy(sealed, original, out.size);
    assertError(Error::Ok, security.seal(sealed, out.size));
    TEST_ASSERT_TRUE(accepted(security, sealed, out.size, plain, sizeof(plain)));
    // The signature is not part of the content.
    TEST_ASSERT_EQUAL_HEX8_ARRAY(original, plain, out.size - kTagBytes);

    const bool endToEnd = plain[4] <= 0x27;
    for (size_t bit = 0; bit < out.size * 8; ++bit) {
      sealed[bit / 8] = static_cast<uint8_t>(sealed[bit / 8] ^ (1U << (bit % 8)));
      const bool isTtl = endToEnd && bit / 8 == kTtlOffset;
      TEST_ASSERT_EQUAL(isTtl, accepted(security, sealed, out.size, plain, sizeof(plain)));
      sealed[bit / 8] = static_cast<uint8_t>(sealed[bit / 8] ^ (1U << (bit % 8)));
    }
    // A cut or longer message is rejected too.
    TEST_ASSERT_FALSE(accepted(security, sealed, out.size - 1, plain, sizeof(plain)));
    sealed[out.size] = 0;
    TEST_ASSERT_FALSE(accepted(security, sealed, out.size + 1, plain, sizeof(plain)));
  }
}

static void test_content_is_hidden_and_header_is_readable() {
  MbedtlsCrypto crypto;
  crypto.setKey(kKey);
  FrameSecurity security(crypto);
  uint8_t data[250];
  uint8_t before[250];
  FrameBuffer out = {data, sizeof(data), 0};
  write(MessageType::Status, out);
  memcpy(before, data, out.size);
  security.seal(data, out.size);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(before, data, kEndToEndHeaderBytes);
  TEST_ASSERT_FALSE(memcmp(before + kEndToEndHeaderBytes, data + kEndToEndHeaderBytes, 24) == 0);
}

static void test_forwarded_message_stays_valid() {
  MbedtlsCrypto crypto;
  crypto.setKey(kKey);
  FrameSecurity security(crypto);
  uint8_t data[250];
  uint8_t plain[250];
  FrameBuffer out = {data, sizeof(data), 0};
  write(MessageType::Status, out);
  security.seal(data, out.size);
  while (decrementTtl(data, out.size)) {
    TEST_ASSERT_TRUE(accepted(security, data, out.size, plain, sizeof(plain)));
  }
}

static void test_fake_content_is_erased() {
  MbedtlsCrypto crypto;
  crypto.setKey(kKey);
  FrameSecurity security(crypto);
  uint8_t data[250];
  uint8_t plain[250];
  FrameBuffer out = {data, sizeof(data), 0};
  write(MessageType::Join, out);
  security.seal(data, out.size);
  const uint8_t otherKey[kKeyBytes] = {9};
  crypto.setKey(otherKey);
  TEST_ASSERT_FALSE(accepted(security, data, out.size, plain, sizeof(plain)));
  const uint8_t zeros[14] = {0};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(zeros, plain + kEndToEndHeaderBytes, sizeof(zeros));
}

static void test_bad_calls() {
  MbedtlsCrypto crypto;
  FrameSecurity security(crypto);
  uint8_t data[250] = {0};
  uint8_t plain[250];
  assertError(Error::InvalidArgument, security.seal(nullptr, 40));
  assertError(Error::InvalidArgument, security.seal(data, 3));
  assertError(Error::InvalidArgument, security.seal(data, 40));
  FrameBuffer out = {data, sizeof(data), 0};
  write(MessageType::Join, out);
  assertError(Error::CryptoFailed, security.seal(data, out.size));
  FrameInfo info = FrameInfo();
  inspect(data, out.size, kNetworkId, 250, info);
  bool authentic = true;
  assertError(Error::InvalidArgument,
              security.open(data, out.size, info, plain, out.size - 1, authentic));
  TEST_ASSERT_FALSE(authentic);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_ccm_official_vector);
  RUN_TEST(test_pbkdf2_official_vectors);
  RUN_TEST(test_crypto_needs_a_key);
  RUN_TEST(test_network_keys_never_change);
  RUN_TEST(test_saved_keys);
  RUN_TEST(test_every_changed_bit_is_rejected);
  RUN_TEST(test_content_is_hidden_and_header_is_readable);
  RUN_TEST(test_forwarded_message_stays_valid);
  RUN_TEST(test_fake_content_is_erased);
  RUN_TEST(test_bad_calls);
  return UNITY_END();
}
