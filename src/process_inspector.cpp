#include "process_inspector.hpp"

#include "process_control.hpp"

#include <windows.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <bcrypt.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace taskbai {
namespace {

std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

bool ComputeFileSha256(const std::wstring& path, uint64_t& out_size, std::string& out_hex) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(file, &fsz) || fsz.QuadPart < 0) {
        CloseHandle(file);
        return false;
    }
    out_size = static_cast<uint64_t>(fsz.QuadPart);
    if (out_size > 512ULL * 1024ULL * 1024ULL) {
        CloseHandle(file);
        return false;
    }

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        CloseHandle(file);
        return false;
    }

    DWORD obj_len = 0, cb = 0;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0) < 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        CloseHandle(file);
        return false;
    }

    std::vector<uint8_t> hash_obj(obj_len);
    std::vector<uint8_t> chunk(64 * 1024);
    uint8_t digest[32]{};
    bool ok = false;

    if (BCryptCreateHash(alg, &hash, hash_obj.data(), obj_len, nullptr, 0, 0) >= 0) {
        ok = true;
        for (;;) {
            DWORD read_bytes = 0;
            if (!ReadFile(file, chunk.data(), static_cast<DWORD>(chunk.size()), &read_bytes, nullptr)) {
                ok = false;
                break;
            }
            if (read_bytes == 0) break;
            if (BCryptHashData(hash, chunk.data(), read_bytes, 0) < 0) {
                ok = false;
                break;
            }
        }
        if (ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) {
            ok = false;
        }
        BCryptDestroyHash(hash);
    }

    BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(file);
    if (!ok) return false;

    static constexpr char kHex[] = "0123456789abcdef";
    out_hex.clear();
    out_hex.reserve(64);
    for (uint8_t b : digest) {
        out_hex.push_back(kHex[(b >> 4) & 0x0F]);
        out_hex.push_back(kHex[b & 0x0F]);
    }
    return true;
}

std::string ExtractSignerCommonName(const std::wstring& path) {
    HCERTSTORE store = nullptr;
    HCRYPTMSG msg = nullptr;
    DWORD encoding = 0, content_type = 0, format_type = 0;
    if (!CryptQueryObject(
            CERT_QUERY_OBJECT_FILE,
            path.c_str(),
            CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED | CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED,
            CERT_QUERY_FORMAT_FLAG_BINARY,
            0, &encoding, &content_type, &format_type,
            &store, &msg, nullptr)) {
        return {};
    }

    std::string signer;
    DWORD signer_size = 0;
    if (msg != nullptr && store != nullptr &&
        CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, nullptr, &signer_size) &&
        signer_size > 0 && signer_size < 1024 * 1024) {
        std::vector<uint8_t> buf(signer_size);
        if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, buf.data(), &signer_size)) {
            const auto* si = reinterpret_cast<const CMSG_SIGNER_INFO*>(buf.data());
            CERT_INFO ci{};
            ci.Issuer = si->Issuer;
            ci.SerialNumber = si->SerialNumber;
            PCCERT_CONTEXT cert = CertFindCertificateInStore(
                store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, CERT_FIND_SUBJECT_CERT, &ci, nullptr
            );
            if (cert != nullptr) {
                wchar_t name_buf[256]{};
                const DWORD n = CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name_buf, static_cast<DWORD>(std::size(name_buf)));
                if (n > 1) signer = WideToUtf8(std::wstring_view(name_buf, n - 1));
                CertFreeCertificateContext(cert);
            }
        }
    }

    if (store != nullptr) CertCloseStore(store, 0);
    if (msg != nullptr) CryptMsgClose(msg);
    return signer;
}

bool VerifyCatalogSignature(const std::wstring& path, std::string& out_signer) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;

    HCATADMIN cat_admin = nullptr;
    if (!CryptCATAdminAcquireContext(&cat_admin, nullptr, 0)) {
        CloseHandle(file);
        return false;
    }

    DWORD hash_len = 0;
    CryptCATAdminCalcHashFromFileHandle(file, &hash_len, nullptr, 0);
    bool verified = false;
    if (hash_len > 0 && hash_len <= 128) {
        std::vector<BYTE> hash(hash_len);
        if (CryptCATAdminCalcHashFromFileHandle(file, &hash_len, hash.data(), 0)) {
            HCATINFO cat_info = CryptCATAdminEnumCatalogFromHash(cat_admin, hash.data(), hash_len, 0, nullptr);
            if (cat_info != nullptr) {
                CATALOG_INFO ci{};
                ci.cbStruct = sizeof(ci);
                if (CryptCATCatalogInfoFromContext(cat_info, &ci, 0)) {
                    std::wstring member_tag;
                    member_tag.reserve(hash_len * 2);
                    static constexpr wchar_t kHexW[] = L"0123456789ABCDEF";
                    for (DWORD i = 0; i < hash_len; ++i) {
                        member_tag.push_back(kHexW[(hash[i] >> 4) & 0x0F]);
                        member_tag.push_back(kHexW[hash[i] & 0x0F]);
                    }

                    WINTRUST_CATALOG_INFO wci{};
                    wci.cbStruct = sizeof(wci);
                    wci.pcwszCatalogFilePath = ci.wszCatalogFile;
                    wci.pcwszMemberFilePath = path.c_str();
                    wci.pcwszMemberTag = member_tag.c_str();
                    wci.hMemberFile = file;
                    wci.pbCalculatedFileHash = hash.data();
                    wci.cbCalculatedFileHash = hash_len;

                    WINTRUST_DATA wtd{};
                    wtd.cbStruct = sizeof(wtd);
                    wtd.dwUIChoice = WTD_UI_NONE;
                    wtd.fdwRevocationChecks = WTD_REVOKE_NONE;
                    wtd.dwUnionChoice = WTD_CHOICE_CATALOG;
                    wtd.pCatalog = &wci;
                    wtd.dwStateAction = WTD_STATEACTION_VERIFY;
                    wtd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;

                    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
                    const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wtd);
                    wtd.dwStateAction = WTD_STATEACTION_CLOSE;
                    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wtd);

                    if (status == ERROR_SUCCESS) {
                        verified = true;
                        out_signer = ExtractSignerCommonName(ci.wszCatalogFile);
                        if (out_signer.empty()) out_signer = "Microsoft Windows (Catalog)";
                    }
                }
                CryptCATAdminReleaseCatalogContext(cat_admin, cat_info, 0);
            }
        }
    }

    CryptCATAdminReleaseContext(cat_admin, 0);
    CloseHandle(file);
    return verified;
}

void InspectDigitalSignature(const std::wstring& path, SignatureTrust& out_trust, std::string& out_status, std::string& out_signer) {
    WINTRUST_FILE_INFO file_info{};
    file_info.cbStruct = sizeof(file_info);
    file_info.pcwszFilePath = path.c_str();

    WINTRUST_DATA wtd{};
    wtd.cbStruct = sizeof(wtd);
    wtd.dwUIChoice = WTD_UI_NONE;
    wtd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wtd.dwUnionChoice = WTD_CHOICE_FILE;
    wtd.pFile = &file_info;
    wtd.dwStateAction = WTD_STATEACTION_VERIFY;
    wtd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wtd);
    wtd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wtd);

    if (status == ERROR_SUCCESS) {
        out_trust = SignatureTrust::VerifiedEmbedded;
        out_status = "Verified (Authenticode)";
        out_signer = ExtractSignerCommonName(path);
        return;
    }

    if (status == TRUST_E_NOSIGNATURE) {
        if (VerifyCatalogSignature(path, out_signer)) {
            out_trust = SignatureTrust::VerifiedCatalog;
            out_status = "Verified (Windows Catalog)";
            return;
        }
        out_trust = SignatureTrust::NotSigned;
        out_status = "Not Digitally Signed";
        return;
    }

    out_trust = SignatureTrust::Untrusted;
    out_status = "Signature Invalid or Untrusted";
    out_signer = ExtractSignerCommonName(path);
}

std::vector<std::string> EnumerateLoadedModules(uint32_t pid) {
    std::vector<std::string> mods;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return mods;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        do {
            if (mods.size() >= 512) break;
            mods.push_back(WideToUtf8(me.szModule));
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);

    std::sort(mods.begin(), mods.end(), [](const std::string& a, const std::string& b) {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    });
    return mods;
}

std::vector<std::string> ReadProcessEnvironmentVars(uint32_t pid) {
    std::vector<std::string> env_list;
    using NtQueryInformationProcessFn = LONG(__stdcall*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    struct NtPbi { PVOID Reserved1; PVOID PebBaseAddress; PVOID Reserved2[2]; ULONG_PTR UniqueProcessId; PVOID Reserved3; };

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto nt_qip = ntdll ? reinterpret_cast<NtQueryInformationProcessFn>(GetProcAddress(ntdll, "NtQueryInformationProcess")) : nullptr;
    if (nt_qip == nullptr) return env_list;

    HANDLE proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (proc == nullptr) return env_list;

    NtPbi pbi{};
    ULONG ret_len = 0;
    if (nt_qip(proc, 0, &pbi, sizeof(pbi), &ret_len) == 0 && pbi.PebBaseAddress != nullptr) {
        uintptr_t proc_params = 0;
        SIZE_T bytes_read = 0;
        if (ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(reinterpret_cast<uintptr_t>(pbi.PebBaseAddress) + 0x20),
                              &proc_params, sizeof(proc_params), &bytes_read) &&
            bytes_read == sizeof(proc_params) && proc_params >= 0x10000) {
            uintptr_t env_ptr = 0;
            if (ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(proc_params + 0x80),
                                  &env_ptr, sizeof(env_ptr), &bytes_read) &&
                bytes_read == sizeof(env_ptr) && env_ptr >= 0x10000) {
                std::wstring raw_env;
                raw_env.reserve(4096);
                constexpr size_t kChunkWchars = 2048;
                constexpr size_t kMaxWchars = 32768;
                std::vector<wchar_t> chunk(kChunkWchars);
                bool found_end = false;
                for (size_t off = 0; off < kMaxWchars && !found_end; off += kChunkWchars) {
                    SIZE_T got = 0;
                    if (!ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(env_ptr + off * sizeof(wchar_t)),
                                           chunk.data(), kChunkWchars * sizeof(wchar_t), &got) || got < sizeof(wchar_t)) {
                        break;
                    }
                    const size_t wgot = got / sizeof(wchar_t);
                    for (size_t i = 0; i < wgot; ++i) {
                        raw_env.push_back(chunk[i]);
                        if (raw_env.size() >= 2 && raw_env[raw_env.size() - 1] == L'\0' && raw_env[raw_env.size() - 2] == L'\0') {
                            found_end = true;
                            break;
                        }
                    }
                }

                size_t pos = 0;
                while (pos < raw_env.size() && env_list.size() < 256) {
                    const size_t nul = raw_env.find(L'\0', pos);
                    if (nul == std::wstring::npos || nul == pos) break;
                    const std::wstring_view entry(raw_env.data() + pos, nul - pos);
                    if (!entry.empty() && entry[0] != L'=') {
                        env_list.push_back(WideToUtf8(entry));
                    }
                    pos = nul + 1;
                }
            }
        }
    }
    CloseHandle(proc);
    std::sort(env_list.begin(), env_list.end(), [](const std::string& a, const std::string& b) {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    });
    return env_list;
}

}  // namespace

ProcessInspection InspectProcessDetails(uint32_t pid) {
    ProcessInspection out{};
    out.pid = pid;
    if (pid == 0 || pid == 4) {
        out.sig_trust = SignatureTrust::Unknown;
        out.sig_status_text = "Windows Kernel Process";
        return out;
    }

    QueryTargetImagePath(pid, out.image_path);
    QueryTargetCommandLine(pid, out.command_line);
    out.loaded_modules = EnumerateLoadedModules(pid);
    out.env_vars = ReadProcessEnvironmentVars(pid);

    auto all_conns = EnumerateNetworkConnections();
    for (auto& c : all_conns) {
        if (c.pid == pid) out.active_sockets.push_back(std::move(c));
    }

    if (!out.image_path.empty()) {
        const std::wstring wpath = Utf8ToWide(out.image_path);
        ComputeFileSha256(wpath, out.file_size_bytes, out.sha256_hex);
        InspectDigitalSignature(wpath, out.sig_trust, out.sig_status_text, out.signer_name);
    } else {
        out.sig_trust = SignatureTrust::Unknown;
        out.sig_status_text = "Protected / Access Denied";
    }
    return out;
}

}  // namespace taskbai
