#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "sha-256.h"

// Read MachineGuid from registry
static std::string getMachineGUID()
{
    char guid[64]{};
    DWORD size = sizeof(guid);
    HKEY hKey;
    if (::RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS)
        return "";

    ::RegQueryValueExA(hKey, "MachineGuid", nullptr, nullptr, (LPBYTE)guid, &size);
    ::RegCloseKey(hKey);
    return std::string(guid);
}

// Notepad++ Legacy: bcrypt.dll is in Windows Vista and later, and Windows XP has none. Its
// functions are therefore looked up and not called directly: an import of bcrypt.dll would
// keep Windows XP from loading the program at all.
//
// The DLL is loaded by name alone, which is how the import was resolved, so that a bcrypt.dll
// someone has added to Windows XP is found and used too. Where there is none, or it cannot do
// HMAC-SHA256, computeHMACBuiltin() below does the same calculation with the SHA-256 that is
// part of Notepad++.
struct NppBCrypt
{
    typedef NTSTATUS (WINAPI *OPENALGORITHMPROVIDERFUNC)(BCRYPT_ALG_HANDLE* phAlgorithm, LPCWSTR pszAlgId, LPCWSTR pszImplementation, ULONG dwFlags);
    typedef NTSTATUS (WINAPI *CLOSEALGORITHMPROVIDERFUNC)(BCRYPT_ALG_HANDLE hAlgorithm, ULONG dwFlags);
    typedef NTSTATUS (WINAPI *GETPROPERTYFUNC)(BCRYPT_HANDLE hObject, LPCWSTR pszProperty, PUCHAR pbOutput, ULONG cbOutput, ULONG* pcbResult, ULONG dwFlags);
    typedef NTSTATUS (WINAPI *CREATEHASHFUNC)(BCRYPT_ALG_HANDLE hAlgorithm, BCRYPT_HASH_HANDLE* phHash, PUCHAR pbHashObject, ULONG cbHashObject, PUCHAR pbSecret, ULONG cbSecret, ULONG dwFlags);
    typedef NTSTATUS (WINAPI *HASHDATAFUNC)(BCRYPT_HASH_HANDLE hHash, PUCHAR pbInput, ULONG cbInput, ULONG dwFlags);
    typedef NTSTATUS (WINAPI *FINISHHASHFUNC)(BCRYPT_HASH_HANDLE hHash, PUCHAR pbOutput, ULONG cbOutput, ULONG dwFlags);
    typedef NTSTATUS (WINAPI *DESTROYHASHFUNC)(BCRYPT_HASH_HANDLE hHash);

    OPENALGORITHMPROVIDERFUNC openAlgorithmProvider = nullptr;
    CLOSEALGORITHMPROVIDERFUNC closeAlgorithmProvider = nullptr;
    GETPROPERTYFUNC getProperty = nullptr;
    CREATEHASHFUNC createHash = nullptr;
    HASHDATAFUNC hashData = nullptr;
    FINISHHASHFUNC finishHash = nullptr;
    DESTROYHASHFUNC destroyHash = nullptr;
    bool isAvailable = false;

    NppBCrypt()
    {
        // never freed: it is wanted for as long as the program runs
        HMODULE hBCrypt = ::LoadLibraryW(L"bcrypt.dll");
        if (!hBCrypt)
            return;

        openAlgorithmProvider = reinterpret_cast<OPENALGORITHMPROVIDERFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptOpenAlgorithmProvider")));
        closeAlgorithmProvider = reinterpret_cast<CLOSEALGORITHMPROVIDERFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptCloseAlgorithmProvider")));
        getProperty = reinterpret_cast<GETPROPERTYFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptGetProperty")));
        createHash = reinterpret_cast<CREATEHASHFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptCreateHash")));
        hashData = reinterpret_cast<HASHDATAFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptHashData")));
        finishHash = reinterpret_cast<FINISHHASHFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptFinishHash")));
        destroyHash = reinterpret_cast<DESTROYHASHFUNC>(reinterpret_cast<void*>(::GetProcAddress(hBCrypt, "BCryptDestroyHash")));

        isAvailable = openAlgorithmProvider && closeAlgorithmProvider && getProperty && createHash && hashData && finishHash && destroyHash;
    }
};

// HMAC-SHA256 as RFC 2104 defines it, on calc_sha_256, which hashes one contiguous buffer.
static bool computeHMACBuiltin(const std::string& key, const std::string& data, std::vector<BYTE>& hash)
{
    static constexpr size_t blockLen = 64; // of SHA-256
    static constexpr size_t hashLen = 32;

    // a key longer than a block is replaced by its hash, and the result padded with zeros
    uint8_t blockKey[blockLen]{};
    if (key.size() > blockLen)
        calc_sha_256(blockKey, key.data(), key.size());
    else if (!key.empty())
        memcpy(blockKey, key.data(), key.size());

    // inner hash: (key ^ 0x36) | data
    std::vector<uint8_t> inner(blockLen + data.size());
    for (size_t i = 0; i < blockLen; ++i)
        inner[i] = blockKey[i] ^ 0x36;
    if (!data.empty())
        memcpy(inner.data() + blockLen, data.data(), data.size());

    uint8_t innerHash[hashLen]{};
    calc_sha_256(innerHash, inner.data(), inner.size());

    // outer hash: (key ^ 0x5c) | inner hash
    uint8_t outer[blockLen + hashLen]{};
    for (size_t i = 0; i < blockLen; ++i)
        outer[i] = blockKey[i] ^ 0x5c;
    memcpy(outer + blockLen, innerHash, hashLen);

    hash.resize(hashLen);
    calc_sha_256(hash.data(), outer, sizeof(outer));
    return true;
}

static bool computeHMACBCrypt(const std::string& key, const std::string& data, std::vector<BYTE>& hash)
{
    static const NppBCrypt bcrypt;
    if (!bcrypt.isAvailable)
        return false;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;

    if (!BCRYPT_SUCCESS(bcrypt.openAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)))
        return false;

    bool isDone = false;
    DWORD hashLen = 0, cbResult = 0;
    if (BCRYPT_SUCCESS(bcrypt.getProperty(hAlg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof(DWORD), &cbResult, 0)) && hashLen != 0
        && BCRYPT_SUCCESS(bcrypt.createHash(hAlg, &hHash, nullptr, 0, (PUCHAR)key.data(), (ULONG)key.size(), 0)))
    {
        hash.assign(hashLen, 0);
        isDone = BCRYPT_SUCCESS(bcrypt.hashData(hHash, (PUCHAR)data.data(), (ULONG)data.size(), 0))
            && BCRYPT_SUCCESS(bcrypt.finishHash(hHash, hash.data(), hashLen, 0));
        bcrypt.destroyHash(hHash);
    }
    bcrypt.closeAlgorithmProvider(hAlg, 0);
    return isDone;
}

static std::string computeHMAC(const std::string& key, const std::string& data)
{
    std::vector<BYTE> hash;
    if (!computeHMACBCrypt(key, data, hash) && !computeHMACBuiltin(key, data, hash))
        return "";

    std::string result;
    char hex[3];
    for (BYTE b : hash)
    {
        snprintf(hex, sizeof(hex), "%02x", b);
        result += hex;
    }
    return result;
}
