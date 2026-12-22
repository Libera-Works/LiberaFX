#include "LiberaFxGodotPreviewDiscovery.h"

#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace liberafx::godot_adapter {

static constexpr const char* kLbDiscoveryInvitationRequest = "liberafx_preview_connection\n";
static constexpr const char* kLbDiscoveryCertificateRequest = "liberafx_preview_certificate\n";
static constexpr const wchar_t* kLbDiscoveryPrefix = L"LiberaFX.Preview.";
static constexpr std::size_t kLbDiscoveryMaximumPeers = 32;
static constexpr std::size_t kLbDiscoveryMaximumReply = 8192;

#if defined(_WIN32)
static auto discoveryPrefixLength() -> std::size_t { return wcslen(kLbDiscoveryPrefix); }

// LiberaFX.Preview.<pid>: the editor's own pipe, the number is the process that must serve it.
static auto validDiscoveryPipe(const std::wstring& name, DWORD& processId) -> bool
{
    if (name.rfind(kLbDiscoveryPrefix, 0) != 0) return false;
    const auto suffix = name.substr(discoveryPrefixLength());
    if (suffix.empty() || suffix.size() > 10 || suffix[0] == L'0') return false;
    std::uint64_t value = 0;
    for (const auto c : suffix)
    {
        if (c < L'0' || c > L'9') return false;
        value = value * 10 + static_cast<std::uint64_t>(c - L'0');
    }
    if (value == 0 || value > 0xffffffffull) return false;
    processId = static_cast<DWORD>(value);
    return true;
}

static auto validDiscoveryOverride(const std::wstring& name) -> bool
{
    if (name.rfind(kLbDiscoveryPrefix, 0) != 0 || name.size() > 96 || name.size() == discoveryPrefixLength())
        return false;
    for (const auto c : name.substr(discoveryPrefixLength()))
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
              c == L'.' || c == L'-' || c == L'_')) return false;
    return true;
}

class DiscoveryHandle final {
public:
    explicit DiscoveryHandle(HANDLE value = nullptr) : handle_(value) {}
    ~DiscoveryHandle() { if (valid()) CloseHandle(handle_); }
    DiscoveryHandle(const DiscoveryHandle&) = delete;
    DiscoveryHandle& operator=(const DiscoveryHandle&) = delete;
    [[nodiscard]] auto valid() const -> bool { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
    [[nodiscard]] auto get() const -> HANDLE { return handle_; }

private:
    HANDLE handle_;
};

static auto tokenUser(HANDLE token, std::vector<std::uint8_t>& buffer) -> bool
{
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (size == 0 || size > 64 * 1024) return false;
    buffer.resize(size);
    return GetTokenInformation(token, TokenUser, buffer.data(), size, &size) != 0;
}

static auto sameDiscoveryUser(HANDLE process) -> bool
{
    HANDLE current = nullptr;
    HANDLE remote = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &current)) return false;
    const DiscoveryHandle currentToken(current);
    if (!OpenProcessToken(process, TOKEN_QUERY, &remote)) return false;
    const DiscoveryHandle remoteToken(remote);
    std::vector<std::uint8_t> currentUser;
    std::vector<std::uint8_t> remoteUser;
    if (!tokenUser(currentToken.get(), currentUser) || !tokenUser(remoteToken.get(), remoteUser)) return false;
    return EqualSid(reinterpret_cast<TOKEN_USER*>(currentUser.data())->User.Sid,
               reinterpret_cast<TOKEN_USER*>(remoteUser.data())->User.Sid) != 0;
}

// The pipe's server is the expected process, runs as this user, and is LiberaFx.exe (a test override skips
// only the image name).
static auto trustedDiscoveryPeer(HANDLE pipe, DWORD expectedId, bool automationOverride) -> bool
{
    ULONG actualId = 0;
    if (!GetNamedPipeServerProcessId(pipe, &actualId) || (expectedId != 0 && actualId != expectedId)) return false;
    const DiscoveryHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, actualId));
    if (!process.valid() || !sameDiscoveryUser(process.get())) return false;
    if (automationOverride) return true;
    std::wstring image(32768, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, image.data(), &length)) return false;
    image.resize(length);
    const auto separator = image.find_last_of(L'\\');
    const auto file = separator == std::wstring::npos ? image : image.substr(separator + 1);
    return _wcsicmp(file.c_str(), L"LiberaFx.exe") == 0;
}

using DiscoveryDeadline = std::chrono::steady_clock::time_point;

static auto remainingDiscoveryTime(DiscoveryDeadline deadline) -> DWORD
{
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        deadline - std::chrono::steady_clock::now()).count();
    return remaining > 0 ? static_cast<DWORD>(remaining) : 0;
}

// One overlapped read or write, bounded by the deadline; a timed-out operation is cancelled and completed first.
static auto discoveryIo(HANDLE pipe, bool write, void* data, DWORD length, DiscoveryDeadline deadline,
    DWORD& transferred) -> bool
{
    transferred = 0;
    if (remainingDiscoveryTime(deadline) == 0) return false;
    const DiscoveryHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.valid()) return false;
    OVERLAPPED operation{};
    operation.hEvent = event.get();
    const auto completed = write ? WriteFile(pipe, data, length, &transferred, &operation)
                                 : ReadFile(pipe, data, length, &transferred, &operation);
    if (completed) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    if (WaitForSingleObject(event.get(), remainingDiscoveryTime(deadline)) != WAIT_OBJECT_0)
    {
        CancelIoEx(pipe, &operation);
        GetOverlappedResult(pipe, &operation, &transferred, TRUE);
        return false;
    }
    return GetOverlappedResult(pipe, &operation, &transferred, FALSE) != 0;
}

// One request on a fresh connection (the editor answers one request per connection, then disconnects).
static auto queryDiscoveryPipe(const std::wstring& name, DWORD processId, bool automationOverride,
    const char* request, std::string& reply) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    const auto path = std::wstring(L"\\\\.\\pipe\\") + name;
    HANDLE raw = INVALID_HANDLE_VALUE;
    while (remainingDiscoveryTime(deadline) != 0)
    {
        raw = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (raw != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_PIPE_BUSY) return false;
        Sleep(10);
    }
    const DiscoveryHandle pipe(raw);
    if (!pipe.valid() || !trustedDiscoveryPeer(pipe.get(), processId, automationOverride)) return false;
    const auto requestBytes = static_cast<DWORD>(strlen(request));
    DWORD transferred = 0;
    if (!discoveryIo(pipe.get(), true, const_cast<char*>(request), requestBytes, deadline, transferred) ||
        transferred != requestBytes) return false;
    // The invitation is one line; the certificate is a PEM block followed by a newline.
    const auto certificate = request == kLbDiscoveryCertificateRequest;
    auto complete = [&] {
        if (!certificate) return reply.find('\n') != std::string::npos;
        const auto end = reply.find("-----END CERTIFICATE-----");
        return end != std::string::npos && reply.find('\n', end) != std::string::npos;
    };
    reply.clear();
    char chunk[1024];
    while (!complete())
    {
        if (!discoveryIo(pipe.get(), false, chunk, static_cast<DWORD>(sizeof(chunk)), deadline, transferred) ||
            transferred == 0 || reply.size() + transferred > kLbDiscoveryMaximumReply) return false;
        reply.append(chunk, transferred);
    }
    return true;
}

static auto toWide(const godot::String& text) -> std::wstring
{
    std::wstring result;
    const auto utf32 = text.ptr();
    for (int64_t index = 0; index < text.length(); ++index)
        result.push_back(static_cast<wchar_t>(utf32[index]));
    return result;
}

static auto toGodot(const std::wstring& text) -> godot::String
{
    godot::String result;
    for (const auto c : text) result += godot::String::chr(static_cast<char32_t>(c));
    return result;
}
#endif

godot::Array LiberaPreviewDiscovery::discover(const godot::String& override_pipe)
{
    godot::Array candidates;
    lastError_ = godot::String();
#if defined(_WIN32)
    std::vector<std::pair<std::wstring, DWORD>> names;
    const auto automationOverride = !override_pipe.is_empty();
    if (automationOverride)
    {
        const auto name = toWide(override_pipe);
        if (!validDiscoveryOverride(name))
        {
            lastError_ = "Invalid local discovery pipe override.";
            return candidates;
        }
        names.emplace_back(name, 0);
    }
    else
    {
        WIN32_FIND_DATAW data{};
        const auto search = FindFirstFileW(L"\\\\.\\pipe\\*", &data);
        if (search != INVALID_HANDLE_VALUE)
        {
            auto scanned = 0;
            do
            {
                DWORD id = 0;
                const std::wstring name(data.cFileName);
                if (validDiscoveryPipe(name, id)) names.emplace_back(name, id);
                if (names.size() > kLbDiscoveryMaximumPeers || ++scanned > 4096)
                {
                    lastError_ = "Too many local pipes. Use Advanced ▸ Paste Connection.";
                    return candidates;
                }
            } while (FindNextFileW(search, &data));
            FindClose(search);
        }
    }
    for (const auto& [name, id] : names)
    {
        std::string invitation;
        std::string certificate;
        if (!queryDiscoveryPipe(name, id, automationOverride, kLbDiscoveryInvitationRequest, invitation)) continue;
        while (!invitation.empty() && (invitation.back() == '\n' || invitation.back() == '\r')) invitation.pop_back();
        host::PreviewConnectionInvitation parsed;
        std::string error;
        if (!host::parsePreviewConnectionInvitation(invitation.data(), invitation.size(), parsed, error)) continue;
        // An editor too old to serve its certificate cannot be pinned by Godot: skip it (paste still works).
        if (!queryDiscoveryPipe(name, id, automationOverride, kLbDiscoveryCertificateRequest, certificate)) continue;
        godot::Dictionary candidate;
        candidate["pipe"] = toGodot(name);
        candidate["invitation"] = godot::String::utf8(invitation.data(), static_cast<int64_t>(invitation.size()));
        candidate["certificate"] = godot::String::utf8(certificate.data(), static_cast<int64_t>(certificate.size())).strip_edges();
        candidates.push_back(candidate);
    }
    if (candidates.size() > 16)
    {
        candidates.clear();
        lastError_ = "Too many LIBERA FX editors. Use Advanced ▸ Paste Connection.";
    }
    else if (candidates.is_empty())
        lastError_ = "No LIBERA FX found. Start LIBERA FX on this PC, then Connect, or use Advanced ▸ Paste Connection.";
#else
    (void)override_pipe;
    lastError_ = "Local discovery is available on Windows. Use Advanced ▸ Paste Connection.";
#endif
    return candidates;
}

void LiberaPreviewDiscovery::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("discover", "override_pipe"), &LiberaPreviewDiscovery::discover);
    godot::ClassDB::bind_method(godot::D_METHOD("get_last_error"), &LiberaPreviewDiscovery::get_last_error);
}

} // namespace liberafx::godot_adapter
