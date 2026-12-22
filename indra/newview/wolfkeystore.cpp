/**
 * @file wolfkeystore.cpp
 * @brief Cross-platform OS-backed master key storage for WolfViewer WVV2 vault (WV-F001).
 */

#include "llviewerprecompiledheaders.h"
#include "wolfkeystore.h"

#include "llfile.h"
#include "llstring.h"

#include <cstring>
#include <string>
#include <vector>

#include <openssl/crypto.h>
#include <openssl/rand.h>

#if LL_WINDOWS
#include <windows.h>
#include <wincrypt.h>
#pragma comment(lib, "Crypt32.lib")
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#elif LL_DARWIN
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif LL_LINUX
#include <dlfcn.h>
#include <cstdint>
#endif

namespace
{
    bool sDisableOsKeyringForTesting = false;
    bool sHasMockMasterKey = false;
    U8   sMockMasterKey[WolfKeyStore::MASTER_KEY_BYTES] = {};

    [[maybe_unused]] int hexNibble(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    [[maybe_unused]] void bytesToHex(const U8* src, size_t len, char* dst_with_nul)
    {
        static const char kHex[] = "0123456789abcdef";
        for (size_t i = 0; i < len; ++i)
        {
            dst_with_nul[i * 2]     = kHex[(src[i] >> 4) & 0x0F];
            dst_with_nul[i * 2 + 1] = kHex[src[i] & 0x0F];
        }
        dst_with_nul[len * 2] = '\0';
    }

    [[maybe_unused]] bool hexToBytes(const char* hex, U8* out, size_t out_len)
    {
        if (!hex || std::strlen(hex) != out_len * 2)
        {
            return false;
        }
        for (size_t i = 0; i < out_len; ++i)
        {
            const int hi = hexNibble(hex[i * 2]);
            const int lo = hexNibble(hex[i * 2 + 1]);
            if (hi < 0 || lo < 0)
            {
                return false;
            }
            out[i] = static_cast<U8>((hi << 4) | lo);
        }
        return true;
    }

#if LL_WINDOWS
    const char kDpapiMagic[5] = { 'W', 'V', 'D', 'P', '1' };
    const char kDpapiEntropy[] = "WolfViewer-Vault-v2-DPAPI";

    bool writeFileAtomicWin(const std::string& target, const U8* data, size_t len)
    {
        const std::string tmp = target + ".tmp";
        std::wstring wtmp = ll_convert<std::wstring>(tmp);
        int fd = -1;
        if (_wsopen_s(&fd, wtmp.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _SH_DENYRW, _S_IREAD | _S_IWRITE) != 0 || fd < 0)
        {
            return false;
        }
        size_t off = 0;
        bool ok = true;
        while (off < len)
        {
            const unsigned int chunk = static_cast<unsigned int>(std::min<size_t>(len - off, 1u << 20));
            const int n = _write(fd, data + off, chunk);
            if (n <= 0)
            {
                ok = false;
                break;
            }
            off += static_cast<size_t>(n);
        }
        if (ok && _commit(fd) != 0)
        {
            ok = false;
        }
        if (_close(fd) != 0)
        {
            ok = false;
        }
        if (!ok || LLFile::rename(tmp, target) != 0)
        {
            LLFile::remove(tmp, ENOENT);
            return false;
        }
        return true;
    }

    bool getOrCreateWindowsDpapiKey(const std::string& settings_dir, U8 out_key[WolfKeyStore::MASTER_KEY_BYTES], bool create_if_missing)
    {
        if (settings_dir.empty())
        {
            return false;
        }
        const std::string sep = (settings_dir.back() == '\\' || settings_dir.back() == '/') ? "" : "\\";
        const std::string path = settings_dir + sep + "vault_master.dpapi";

        DATA_BLOB entropy_blob;
        entropy_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kDpapiEntropy));
        entropy_blob.cbData = static_cast<DWORD>(sizeof(kDpapiEntropy) - 1);

        if (LLFile::isfile(path))
        {
            llifstream in(path.c_str(), std::ios::binary);
            if (!in.is_open())
            {
                return false;
            }
            std::vector<U8> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (raw.size() <= sizeof(kDpapiMagic) || std::memcmp(raw.data(), kDpapiMagic, sizeof(kDpapiMagic)) != 0)
            {
                LL_WARNS("SECAPI") << "DPAPI vault master key file is invalid; leaving existing file untouched." << LL_ENDL;
                return false;
            }
            DATA_BLOB in_blob;
            in_blob.pbData = const_cast<BYTE*>(raw.data() + sizeof(kDpapiMagic));
            in_blob.cbData = static_cast<DWORD>(raw.size() - sizeof(kDpapiMagic));
            DATA_BLOB plain_blob = {};
            if (!CryptUnprotectData(&in_blob, nullptr, &entropy_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain_blob))
            {
                LL_WARNS("SECAPI") << "CryptUnprotectData failed for vault master key." << LL_ENDL;
                return false;
            }
            bool ok = (plain_blob.cbData == WolfKeyStore::MASTER_KEY_BYTES && plain_blob.pbData != nullptr);
            if (ok)
            {
                std::memcpy(out_key, plain_blob.pbData, WolfKeyStore::MASTER_KEY_BYTES);
            }
            if (plain_blob.pbData)
            {
                OPENSSL_cleanse(plain_blob.pbData, plain_blob.cbData);
                LocalFree(plain_blob.pbData);
            }
            return ok;
        }

        if (!create_if_missing)
        {
            return false;
        }

        U8 new_key[WolfKeyStore::MASTER_KEY_BYTES];
        if (RAND_bytes(new_key, static_cast<int>(sizeof(new_key))) != 1)
        {
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        DATA_BLOB in_blob;
        in_blob.pbData = new_key;
        in_blob.cbData = static_cast<DWORD>(sizeof(new_key));
        DATA_BLOB enc_blob = {};
        if (!CryptProtectData(&in_blob, L"WolfViewer Vault Key", &entropy_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &enc_blob))
        {
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        std::vector<U8> payload(sizeof(kDpapiMagic) + enc_blob.cbData);
        std::memcpy(payload.data(), kDpapiMagic, sizeof(kDpapiMagic));
        std::memcpy(payload.data() + sizeof(kDpapiMagic), enc_blob.pbData, enc_blob.cbData);
        LocalFree(enc_blob.pbData);

        const bool ok = writeFileAtomicWin(path, payload.data(), payload.size());
        if (ok)
        {
            std::memcpy(out_key, new_key, WolfKeyStore::MASTER_KEY_BYTES);
        }
        OPENSSL_cleanse(new_key, sizeof(new_key));
        return ok;
    }

#elif LL_DARWIN
    bool getOrCreateMacKeychainKey(U8 out_key[WolfKeyStore::MASTER_KEY_BYTES], bool create_if_missing)
    {
        CFStringRef service = CFSTR("com.wolfterritories.wolfviewer.vault");
        CFStringRef account = CFSTR("vault-master-key-v2");

        const void* query_keys[] = {
            kSecClass,
            kSecAttrService,
            kSecAttrAccount,
            kSecReturnData,
            kSecMatchLimit
        };
        const void* query_vals[] = {
            kSecClassGenericPassword,
            service,
            account,
            kCFBooleanTrue,
            kSecMatchLimitOne
        };
        CFDictionaryRef query = CFDictionaryCreate(
            kCFAllocatorDefault, query_keys, query_vals, 5,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        if (!query)
        {
            return false;
        }

        CFTypeRef result = nullptr;
        OSStatus st = SecItemCopyMatching(query, &result);
        CFRelease(query);

        if (st == errSecSuccess && result != nullptr)
        {
            bool ok = false;
            if (CFGetTypeID(result) == CFDataGetTypeID())
            {
                CFDataRef data = static_cast<CFDataRef>(result);
                const CFIndex dlen = CFDataGetLength(data);
                const UInt8* ptr = CFDataGetBytePtr(data);
                if (ptr && dlen == static_cast<CFIndex>(WolfKeyStore::MASTER_KEY_BYTES))
                {
                    std::memcpy(out_key, ptr, WolfKeyStore::MASTER_KEY_BYTES);
                    ok = true;
                }
                else if (ptr && dlen == static_cast<CFIndex>(WolfKeyStore::MASTER_KEY_BYTES * 2))
                {
                    std::string hex(reinterpret_cast<const char*>(ptr), static_cast<size_t>(dlen));
                    ok = hexToBytes(hex.c_str(), out_key, WolfKeyStore::MASTER_KEY_BYTES);
                    OPENSSL_cleanse(hex.data(), hex.size());
                }
            }
            CFRelease(result);
            return ok;
        }
        if (result)
        {
            CFRelease(result);
        }
        if (st != errSecItemNotFound || !create_if_missing)
        {
            return false;
        }

        U8 new_key[WolfKeyStore::MASTER_KEY_BYTES];
        if (RAND_bytes(new_key, static_cast<int>(sizeof(new_key))) != 1)
        {
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        CFDataRef key_data = CFDataCreate(kCFAllocatorDefault, new_key, static_cast<CFIndex>(sizeof(new_key)));
        if (!key_data)
        {
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        const void* add_keys[] = {
            kSecClass,
            kSecAttrService,
            kSecAttrAccount,
            kSecValueData,
            kSecAttrAccessible
        };
        const void* add_vals[] = {
            kSecClassGenericPassword,
            service,
            account,
            key_data,
            kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        };
        CFDictionaryRef add_query = CFDictionaryCreate(
            kCFAllocatorDefault, add_keys, add_vals, 5,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        bool ok = false;
        if (add_query)
        {
            st = SecItemAdd(add_query, nullptr);
            ok = (st == errSecSuccess);
            CFRelease(add_query);
        }
        CFRelease(key_data);
        if (ok)
        {
            std::memcpy(out_key, new_key, WolfKeyStore::MASTER_KEY_BYTES);
        }
        OPENSSL_cleanse(new_key, sizeof(new_key));
        return ok;
    }

#elif LL_LINUX
    // ABI matched against /usr/include/libsecret-1/libsecret/secret-schema.h & secret-password.h.
    enum WolfSecretSchemaAttributeType
    {
        WOLF_SECRET_SCHEMA_ATTRIBUTE_STRING = 0,
        WOLF_SECRET_SCHEMA_ATTRIBUTE_INTEGER = 1,
        WOLF_SECRET_SCHEMA_ATTRIBUTE_BOOLEAN = 2
    };

    enum WolfSecretSchemaFlags
    {
        WOLF_SECRET_SCHEMA_NONE = 0
    };

    struct WolfSecretSchemaAttribute
    {
        const char* name;
        WolfSecretSchemaAttributeType type;
    };

    struct WolfSecretSchema
    {
        const char* name;
        WolfSecretSchemaFlags flags;
        WolfSecretSchemaAttribute attributes[32];
        int reserved;
        void* reserved1;
        void* reserved2;
        void* reserved3;
        void* reserved4;
        void* reserved5;
        void* reserved6;
        void* reserved7;
    };

    struct WolfGError
    {
        uint32_t domain;
        int code;
        char* message;
    };

    using LookupSyncFn = char* (*)(const WolfSecretSchema*, void*, WolfGError**, ...);
    using StoreSyncFn  = int (*)(const WolfSecretSchema*, const char*, const char*, const char*, void*, WolfGError**, ...);
    using FreePwFn     = void (*)(char*);
    using FreeErrFn    = void (*)(WolfGError*);

    struct LibSecretApi
    {
        bool         tried = false;
        bool         ready = false;
        void*        libsecret = nullptr;
        void*        libglib = nullptr;
        LookupSyncFn lookup = nullptr;
        StoreSyncFn  store = nullptr;
        FreePwFn     free_pw = nullptr;
        FreeErrFn    free_err = nullptr;
    };

    LibSecretApi& loadLibSecret()
    {
        static LibSecretApi api;
        if (api.tried)
        {
            return api;
        }
        api.tried = true;
        api.libsecret = dlopen("libsecret-1.so.0", RTLD_LAZY | RTLD_LOCAL);
        api.libglib   = dlopen("libglib-2.0.so.0", RTLD_LAZY | RTLD_LOCAL);
        if (!api.libsecret || !api.libglib)
        {
            return api;
        }
        api.lookup   = reinterpret_cast<LookupSyncFn>(dlsym(api.libsecret, "secret_password_lookup_sync"));
        api.store    = reinterpret_cast<StoreSyncFn>(dlsym(api.libsecret, "secret_password_store_sync"));
        api.free_pw  = reinterpret_cast<FreePwFn>(dlsym(api.libsecret, "secret_password_free"));
        api.free_err = reinterpret_cast<FreeErrFn>(dlsym(api.libglib, "g_error_free"));
        api.ready = (api.lookup && api.store && api.free_pw && api.free_err);
        return api;
    }

    bool getOrCreateLinuxSecretKey(U8 out_key[WolfKeyStore::MASTER_KEY_BYTES], bool create_if_missing)
    {
        LibSecretApi& api = loadLibSecret();
        if (!api.ready)
        {
            return false;
        }
        static const WolfSecretSchema kSchema = {
            "org.wolfterritories.WolfViewer.Vault",
            WOLF_SECRET_SCHEMA_NONE,
            {
                { "account", WOLF_SECRET_SCHEMA_ATTRIBUTE_STRING },
                { nullptr, WOLF_SECRET_SCHEMA_ATTRIBUTE_STRING }
            },
            0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
        };

        WolfGError* err = nullptr;
        char* stored = api.lookup(&kSchema, nullptr, &err, "account", "vault-master-key-v2", nullptr);
        if (err)
        {
            api.free_err(err);
            return false;
        }
        if (stored)
        {
            const bool ok = hexToBytes(stored, out_key, WolfKeyStore::MASTER_KEY_BYTES);
            OPENSSL_cleanse(stored, std::strlen(stored));
            api.free_pw(stored);
            return ok;
        }
        if (!create_if_missing)
        {
            return false;
        }

        U8 new_key[WolfKeyStore::MASTER_KEY_BYTES];
        if (RAND_bytes(new_key, static_cast<int>(sizeof(new_key))) != 1)
        {
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        char hex[WolfKeyStore::MASTER_KEY_BYTES * 2 + 1];
        bytesToHex(new_key, sizeof(new_key), hex);
        const int ok = api.store(
            &kSchema,
            "default",
            "WolfViewer Protected Credential Key",
            hex,
            nullptr,
            &err,
            "account", "vault-master-key-v2",
            nullptr);
        OPENSSL_cleanse(hex, sizeof(hex));
        if (err)
        {
            api.free_err(err);
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        if (!ok)
        {
            OPENSSL_cleanse(new_key, sizeof(new_key));
            return false;
        }
        std::memcpy(out_key, new_key, WolfKeyStore::MASTER_KEY_BYTES);
        OPENSSL_cleanse(new_key, sizeof(new_key));
        return true;
    }
#endif
}

namespace WolfKeyStore
{
    bool getOrCreateMasterKey(const std::string& settings_dir, U8 out_key[MASTER_KEY_BYTES], bool create_if_missing)
    {
        (void)settings_dir;
        if (sHasMockMasterKey)
        {
            std::memcpy(out_key, sMockMasterKey, MASTER_KEY_BYTES);
            return true;
        }
        if (sDisableOsKeyringForTesting)
        {
            return false;
        }
#if LL_WINDOWS
        return getOrCreateWindowsDpapiKey(settings_dir, out_key, create_if_missing);
#elif LL_DARWIN
        return getOrCreateMacKeychainKey(out_key, create_if_missing);
#elif LL_LINUX
        return getOrCreateLinuxSecretKey(out_key, create_if_missing);
#else
        return false;
#endif
    }

    void setDisableOsKeyringForTesting(bool disable)
    {
        sDisableOsKeyringForTesting = disable;
    }

    void setMockOsMasterKeyForTesting(const U8* key32_or_null)
    {
        if (key32_or_null)
        {
            std::memcpy(sMockMasterKey, key32_or_null, MASTER_KEY_BYTES);
            sHasMockMasterKey = true;
        }
        else
        {
            OPENSSL_cleanse(sMockMasterKey, sizeof(sMockMasterKey));
            sHasMockMasterKey = false;
        }
    }
}
