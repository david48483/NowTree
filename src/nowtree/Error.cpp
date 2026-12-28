/**
 * @file
 * @brief The texts of the error codes. It does not decide when an error happens.
 */
#include "Error.h"

namespace nowtree {

const char* toString(Error error) {
  // There is no default case, so the compiler warns when a new error has no
  // text.
  switch (error) {
    case Error::Ok:
      return "Ok.";
    case Error::InvalidConfig:
      return "A setting is wrong. Call validate() on the config to see which "
             "one.";
    case Error::InvalidArgument:
      return "A function got a wrong value. Check the values that you pass.";
    case Error::NoMemory:
      return "Not enough free memory. Use lower limits in the config, or free "
             "some memory.";
    case Error::AlreadyRunning:
      return "Already running. Call end() first.";
    case Error::NotRunning:
      return "Not running. Call begin() first.";
    case Error::RadioFailed:
      return "The radio failed. Check that no other code uses it, then call "
             "begin() again.";
    case Error::StorageFailed:
      return "Saved data could not be read or written. Check the storage "
             "partition.";
    case Error::CryptoFailed:
      return "Encryption failed. Restart the board. If it happens again, report "
             "it.";
    case Error::PayloadTooLarge:
      return "The data is too large for one message. Send fewer bytes.";
    case Error::UnknownNode:
      return "The root does not know this node. Check the id, or wait until the "
             "node joins.";
    case Error::QueueFull:
      return "Too many messages are waiting. Try again later.";
    case Error::NotSupported:
      return "This board or its software version cannot do this. Change the "
             "config.";
  }
  return "Unknown error.";
}

}  // namespace nowtree
