/**
 * @file wolfkeystore.h
 * @brief Cross-platform OS-backed master key storage for WolfViewer WVV2 vault (WV-F001).
 */

#pragma once

#include <cstddef>
#include <string>

#include "stdtypes.h"

namespace WolfKeyStore
{
    constexpr size_t MASTER_KEY_BYTES = 32;

    /// Fetch (or, if create_if_missing is true, generate and store) a 256-bit master key
    /// protected by the platform secret store:
    ///   - Windows: DPAPI (CryptProtectData / CryptUnprotectData) in <settings_dir>/vault_master.dpapi
    ///   - macOS:   Keychain Services generic password (Security.framework)
    ///   - Linux:   Secret Service API (libsecret-1.so.0 loaded dynamically at runtime)
    /// Returns true on success with out_key populated; false if the OS store is unavailable
    /// or a stored key record is corrupt/unreadable.
    bool getOrCreateMasterKey(const std::string& settings_dir, U8 out_key[MASTER_KEY_BYTES], bool create_if_missing);

    /// Test hooks for deterministic vault tests.
    void setDisableOsKeyringForTesting(bool disable);
    void setMockOsMasterKeyForTesting(const U8* key32_or_null);
}
