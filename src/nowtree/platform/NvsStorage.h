/**
 * @file NvsStorage.h
 * @brief The default storage of the library: the NVS partition of the flash memory.
 *
 * All values are in one namespace of their own, so they do not mix with the
 * values of the program.
 */
#pragma once

#include <nvs.h>

#include <cstddef>

#include "../Interfaces.h"

namespace nowtree {
namespace platform {

/**
 * @brief IStorage with the NVS library of ESP-IDF.
 *
 * NVS writes a new copy of a value before it deletes the old one. So a value is
 * never half written, even if the power goes off.
 */
class NvsStorage : public IStorage {
 public:
  /**
   * @brief Creates the object. It opens the storage at the first use.
   * @param space  Name of the NVS namespace, up to 15 characters. It must stay valid.
   */
  explicit NvsStorage(const char* space = "nowtree") : space_(space), handle_(0), isOpen_(false) {}
  ~NvsStorage() override;
  NvsStorage(const NvsStorage&) = delete;             ///< Not allowed: it owns a handle.
  NvsStorage& operator=(const NvsStorage&) = delete;  ///< Not allowed: it owns a handle.
  NvsStorage(NvsStorage&&) = delete;                  ///< Not allowed: it owns a handle.
  NvsStorage& operator=(NvsStorage&&) = delete;       ///< Not allowed: it owns a handle.

  Error read(const char* key, void* data, size_t capacity, size_t& size) override;
  Error write(const char* key, const void* data, size_t size) override;
  Error remove(const char* key) override;

 private:
  /**
   * @brief Opens the namespace, if it is not open yet.
   * @return false if it failed.
   */
  bool open();

  const char* space_;    ///< Name of the namespace.
  nvs_handle_t handle_;  ///< Valid if isOpen_ is true.
  bool isOpen_;          ///< True after open() succeeded.
};

}  // namespace platform
}  // namespace nowtree
