#pragma once

// What an engine checks before it trusts a LIBERA FX editor (#574 step 7). The rules only: no pipe, no socket.
// Part of liberafx_live_preview, which no shipped game contains.
#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace liberafx::livepreview {

inline constexpr std::size_t kMaximumInvitationReply = 4096;
inline constexpr std::size_t kMaximumCertificateReply = 8192;
inline constexpr std::size_t kMaximumCertificateBytes = 64 * 1024;

/// "LiberaFX.Preview.<process id>": the number of the process that must serve the pipe, or 0 for any other name.
[[nodiscard]] auto previewPipeProcess(const std::string& pipeName) noexcept -> std::uint32_t;
/// A name a test may give instead: the same prefix, then letters, digits, '.', '-' and '_', at most 96 in all.
[[nodiscard]] auto isPreviewTestPipe(const std::string& pipeName) noexcept -> bool;

/// What Windows says about the process that serves a pipe.
struct PreviewPeer final {
    std::uint32_t namedProcess = 0; // from the name of the pipe; 0: a test pipe without a number
    std::uint32_t servingProcess = 0;
    bool sameUser = false;
    std::string program;            // the file name without its folder
};
/// The named process serves the pipe, as this user, and it is LiberaFx.exe. A test pipe skips only the program.
[[nodiscard]] auto trustsPreviewPeer(const PreviewPeer& peer, bool testPipe) noexcept -> bool;

/// One line that ends with its only newline, and a valid invitation to this PC.
[[nodiscard]] auto readInvitationReply(const std::string& reply, std::string& invitation,
    host::PreviewConnectionInvitation& connection) -> bool;

/// Exactly one certificate and nothing else but white space around it: an engine that is told to trust this text must not
/// come to trust a second one with it.
[[nodiscard]] auto readPreviewCertificate(const std::string& pem, std::vector<std::uint8_t>& der) -> bool;

/// SHA-256 of the certificate against the 64 hex digits of the invitation; the time does not depend on where they differ.
[[nodiscard]] auto isInvitedCertificate(const std::uint8_t* der, std::size_t size, const std::string& fingerprint) -> bool;

/// The only way to the access token: it comes out for the invited certificate, and is empty otherwise.
[[nodiscard]] auto previewTokenFor(const host::PreviewConnectionInvitation& connection, const std::uint8_t* der,
    std::size_t size) -> std::string;

} // namespace liberafx::livepreview
