/**
 * @file FrameSecurity.cpp
 * @brief Builds the nonce and the signed header of each message.
 *
 * The exact rules are in docs/PROTOCOL.md, section "Encryption".
 */
#include "FrameSecurity.h"

#include <cstring>

#include "ByteIo.h"

namespace nowtree {
namespace internal {
namespace {

/// Position of the byte that holds the version and the type.
constexpr size_t kVerTypeOffset = 4;

/**
 * @brief Everything besides the content that goes into the encryption.
 */
struct SealInput {
  uint8_t nonce[kNonceBytes];                  ///< Unique for each message.
  uint8_t signedHeader[kEndToEndHeaderBytes];  ///< The header without the ttl.
  size_t signedHeaderSize;                     ///< Used bytes of signedHeader.
};

/**
 * @brief Collects the nonce and the signed header of a message.
 * @param frame       The message. It must hold at least info.headerBytes bytes.
 * @param info        Result of inspect() for the message.
 * @param[out] input  Gets the values.
 */
void prepare(const uint8_t* frame, const FrameInfo& info, SealInput& input) {
  // The verType is part of the nonce to keep the types apart. The last byte
  // is always 0.
  ByteWriter nonce(input.nonce, sizeof(input.nonce));
  nonce.id(info.origin);
  nonce.u32(info.counter);
  nonce.u8(frame[kVerTypeOffset]);
  nonce.u8(0);

  ByteWriter header(input.signedHeader, sizeof(input.signedHeader));
  if (info.scope == MessageScope::EndToEnd) {
    header.bytes(frame, kTtlOffset);
    header.bytes(frame + kTtlOffset + 1, info.headerBytes - kTtlOffset - 1);
  } else {
    header.bytes(frame, info.headerBytes);
  }
  input.signedHeaderSize = header.size();
}

}  // namespace

Error FrameSecurity::seal(uint8_t* frame, size_t size) {
  if (frame == nullptr || size < sizeof(uint32_t)) {
    return Error::InvalidArgument;
  }
  // The message is our own, so its network id is right by definition.
  ByteReader reader(frame, size);
  FrameInfo info = FrameInfo();
  if (inspect(frame, size, reader.u32(), kMaxFrameBytesV2, info) != CodecResult::Ok) {
    return Error::InvalidArgument;
  }
  SealInput input = SealInput();
  prepare(frame, info, input);
  uint8_t tag[kTagBytes] = {0};
  const Error error =
      crypto_.encrypt(input.nonce, input.signedHeader, input.signedHeaderSize,
                      frame + info.headerBytes, size - info.headerBytes - kTagBytes, tag);
  if (error != Error::Ok) {
    return error;
  }
  std::memcpy(frame + size - kTagBytes, tag, kTagBytes);
  return Error::Ok;
}

Error FrameSecurity::open(const uint8_t* frame, size_t size, const FrameInfo& info, uint8_t* plain,
                          size_t plainCapacity, bool& authentic) {
  authentic = false;
  if (frame == nullptr || plain == nullptr || size > plainCapacity ||
      info.headerBytes > kEndToEndHeaderBytes || info.headerBytes < kLocalHeaderBytes ||
      size < info.headerBytes + kTagBytes) {
    return Error::InvalidArgument;
  }
  SealInput input = SealInput();
  prepare(frame, info, input);
  uint8_t tag[kTagBytes] = {0};
  std::memcpy(tag, frame + size - kTagBytes, kTagBytes);
  std::memcpy(plain, frame, size);
  const size_t contentSize = size - info.headerBytes - kTagBytes;
  const Error error = crypto_.decrypt(input.nonce, input.signedHeader, input.signedHeaderSize,
                                      plain + info.headerBytes, contentSize, tag, authentic);
  if (error != Error::Ok || !authentic) {
    authentic = false;
    // Nobody should be able to use content that was not proven.
    std::memset(plain + info.headerBytes, 0, contentSize);
  }
  return error;
}

}  // namespace internal
}  // namespace nowtree
