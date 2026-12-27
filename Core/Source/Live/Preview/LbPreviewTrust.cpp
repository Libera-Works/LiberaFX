#include "LbPreviewTrust.h"

#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <string_view>

namespace liberafx::livepreview {
namespace preview_trust_detail {

constexpr std::string_view kPipePrefix = "LiberaFX.Preview.";
constexpr std::string_view kProgram = "LiberaFx.exe";
constexpr std::string_view kCertificateStart = "-----BEGIN CERTIFICATE-----";
constexpr std::string_view kCertificateEnd = "-----END CERTIFICATE-----";

auto lower(char value) noexcept -> char
{
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

auto equalIgnoringCase(std::string_view left, std::string_view right) noexcept -> bool
{
    if (left.size() != right.size()) return false;
    for (auto index = std::size_t{}; index < left.size(); ++index)
        if (lower(left[index]) != lower(right[index])) return false;
    return true;
}

auto trimmed(std::string_view text) noexcept -> std::string_view
{
    constexpr auto space = std::string_view{" \t\r\n"};
    const auto first = text.find_first_not_of(space);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(space) - first + 1);
}

} // namespace preview_trust_detail

auto previewPipeProcess(const std::string& pipeName) noexcept -> std::uint32_t
{
    using namespace preview_trust_detail;
    const auto name = std::string_view{pipeName};
    if (name.substr(0, kPipePrefix.size()) != kPipePrefix) return 0;
    const auto digits = name.substr(kPipePrefix.size());
    if (digits.empty() || digits.size() > 10 || digits[0] == '0') return 0;
    auto value = std::uint64_t{};
    for (const auto digit : digits)
    {
        if (digit < '0' || digit > '9') return 0;
        value = value * 10 + static_cast<std::uint64_t>(digit - '0');
    }
    return value > 0xffffffffull ? 0 : static_cast<std::uint32_t>(value);
}

auto isPreviewTestPipe(const std::string& pipeName) noexcept -> bool
{
    using namespace preview_trust_detail;
    const auto name = std::string_view{pipeName};
    if (name.substr(0, kPipePrefix.size()) != kPipePrefix || name.size() == kPipePrefix.size() || name.size() > 96)
        return false;
    for (const auto letter : name.substr(kPipePrefix.size()))
        if (!((letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
                letter == '.' || letter == '-' || letter == '_')) return false;
    return true;
}

auto trustsPreviewPeer(const PreviewPeer& peer, bool testPipe) noexcept -> bool
{
    if (!peer.sameUser || peer.servingProcess == 0 || peer.program.empty()) return false;
    if (peer.namedProcess != peer.servingProcess && !(testPipe && peer.namedProcess == 0)) return false;
    return testPipe || preview_trust_detail::equalIgnoringCase(peer.program, preview_trust_detail::kProgram);
}

auto readInvitationReply(const std::string& reply, std::string& invitation,
    host::PreviewConnectionInvitation& connection) -> bool
{
    if (reply.size() < 2 || reply.size() > kMaximumInvitationReply || reply.find('\n') != reply.size() - 1 ||
        reply.find('\0') != std::string::npos) return false;
    auto parsed = host::PreviewConnectionInvitation{};
    auto error = std::string{};
    if (!host::parsePreviewConnectionInvitation(reply.data(), reply.size() - 1, parsed, error)) return false;
    // The pipe is on this PC, so the editor is too.
    if (parsed.host != "127.0.0.1" && parsed.host != "localhost") return false;
    invitation.assign(reply, 0, reply.size() - 1);
    connection = std::move(parsed);
    return true;
}

auto readPreviewCertificate(const std::string& pem, std::vector<std::uint8_t>& der) -> bool
{
    using namespace preview_trust_detail;
    der.clear();
    if (pem.size() > kMaximumCertificateReply) return false;
    const auto text = trimmed(pem);
    if (text.size() <= kCertificateStart.size() + kCertificateEnd.size() ||
        text.substr(0, kCertificateStart.size()) != kCertificateStart ||
        text.substr(text.size() - kCertificateEnd.size()) != kCertificateEnd) return false;
    auto base64 = std::string{};
    for (const auto letter : text.substr(kCertificateStart.size(),
             text.size() - kCertificateStart.size() - kCertificateEnd.size()))
        if (letter != '\r' && letter != '\n') base64 += letter;
    // A second block would bring '-' in here, which is no base64.
    if (gpu_payload::decodeBase64(base64.data(), base64.size(), der)) return true;
    der.clear(); // it keeps what came before the fault
    return false;
}

auto isInvitedCertificate(const std::uint8_t* der, std::size_t size, const std::string& fingerprint) -> bool
{
    if (!der || size == 0 || size > kMaximumCertificateBytes || fingerprint.size() != 64) return false;
    const auto actual = gpu_payload::sha256Hex(der, size);
    auto difference = 0u;
    for (auto index = std::size_t{}; index < actual.size(); ++index)
        difference |= static_cast<unsigned>(actual[index] ^ preview_trust_detail::lower(fingerprint[index]));
    return difference == 0;
}

auto previewTokenFor(const host::PreviewConnectionInvitation& connection, const std::uint8_t* der, std::size_t size)
    -> std::string
{
    return isInvitedCertificate(der, size, connection.certificateFingerprint) ? connection.accessToken : std::string{};
}

} // namespace liberafx::livepreview
