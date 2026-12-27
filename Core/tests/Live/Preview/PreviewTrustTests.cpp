#include "Live/Preview/LbPreviewTrust.h"

#include "../../TestCheck.h"
#include "PreviewTestData.h"

#include <cctype>

using namespace liberafx::livepreview;
using namespace preview_test;

static void pipeNames()
{
    LIBERAFX_CHECK(previewPipeProcess("LiberaFX.Preview.1") == 1);
    LIBERAFX_CHECK(previewPipeProcess("LiberaFX.Preview.4294967295") == 4294967295u);
    for (const auto* name : {"", "LiberaFX.Preview.", "LiberaFX.Preview.0", "LiberaFX.Preview.01", "LiberaFX.Preview.4294967296",
             "LiberaFX.Preview.99999999999", "LiberaFX.Preview.-1", "LiberaFX.Preview.1 ", "LiberaFX.Preview.1\\extra",
             "\\\\remote\\pipe\\LiberaFX.Preview.1", "liberafx.preview.1", "LiberaFX.Viewer.1"})
        LIBERAFX_CHECK(previewPipeProcess(name) == 0);

    LIBERAFX_CHECK(isPreviewTestPipe("LiberaFX.Preview.a-Test_1.b"));
    const auto prefix = std::string{"LiberaFX.Preview."};
    LIBERAFX_CHECK(isPreviewTestPipe(prefix + std::string(96 - prefix.size(), 'x')));
    LIBERAFX_CHECK(!isPreviewTestPipe(prefix + std::string(97 - prefix.size(), 'x')));
    for (const auto* name : {"", "LiberaFX.Preview.", "Other.Pipe", "LiberaFX.Preview.a\\b", "LiberaFX.Preview.a/b",
             "LiberaFX.Preview.a b", "\\\\remote\\pipe\\LiberaFX.Preview.a"})
        LIBERAFX_CHECK(!isPreviewTestPipe(name));
}

static void peers()
{
    const auto editor = PreviewPeer{7, 7, true, "LiberaFx.exe"};
    LIBERAFX_CHECK(trustsPreviewPeer(editor, false));
    auto peer = editor;
    peer.program = "LIBERAFX.EXE"; // file names of Windows
    LIBERAFX_CHECK(trustsPreviewPeer(peer, false));

    for (const auto testPipe : {false, true})
    {
        peer = editor;
        peer.sameUser = false;
        LIBERAFX_CHECK(!trustsPreviewPeer(peer, testPipe));
        peer = editor;
        peer.servingProcess = 8;
        LIBERAFX_CHECK(!trustsPreviewPeer(peer, testPipe));
        peer = editor;
        peer.program.clear(); // Windows did not say
        LIBERAFX_CHECK(!trustsPreviewPeer(peer, testPipe));
        LIBERAFX_CHECK(!trustsPreviewPeer(PreviewPeer{}, testPipe));
    }
    for (const auto* program : {"Other.exe", "LiberaFx.exe.exe", "LiberaFx", "xLiberaFx.exe", "LiberaF?.exe"})
    {
        peer = editor;
        peer.program = program;
        LIBERAFX_CHECK(!trustsPreviewPeer(peer, false));
        LIBERAFX_CHECK(trustsPreviewPeer(peer, true)); // the only thing a test pipe skips
    }
    peer = editor;
    peer.namedProcess = 0;
    LIBERAFX_CHECK(!trustsPreviewPeer(peer, false));
    LIBERAFX_CHECK(trustsPreviewPeer(peer, true));
}

static void invitationReplies()
{
    auto text = std::string{"unchanged"};
    auto connection = liberafx::host::PreviewConnectionInvitation{};
    const auto valid = invitation();
    auto badUtf8 = valid + "\n";
    badUtf8[1] = static_cast<char>(0xff);
    auto padded = valid + std::string(kMaximumInvitationReply - valid.size(), ' ') + "\n";
    for (const auto& reply : {std::string{}, std::string{"\n"}, valid, valid + "\nextra", valid + "\n\n", "\n" + valid + "\n",
             std::string{"{}\n"}, valid + std::string(1, '\0') + "\n", badUtf8, padded,
             invitation(fingerprint, "192.168.0.2") + "\n", invitation(fingerprint, "preview.local") + "\n"})
        LIBERAFX_CHECK(!readInvitationReply(reply, text, connection));
    LIBERAFX_CHECK(text == "unchanged" && connection.accessToken.empty());

    LIBERAFX_CHECK(readInvitationReply(valid + "\n", text, connection));
    LIBERAFX_CHECK(text == valid && connection.port == 8766 && connection.accessToken == token);
    LIBERAFX_CHECK(readInvitationReply(invitation(fingerprint, "localhost") + "\n", text, connection));
}

static void certificates()
{
    auto der = std::vector<std::uint8_t>{};
    auto otherDer = std::vector<std::uint8_t>{};
    LIBERAFX_CHECK(readPreviewCertificate(otherCertificate, otherDer));
    auto windowsLines = std::string{};
    for (const auto letter : certificate) windowsLines += letter == '\n' ? std::string{"\r\n"} : std::string(1, letter);
    LIBERAFX_CHECK(readPreviewCertificate(windowsLines, der));
    LIBERAFX_CHECK(readPreviewCertificate(certificate, der));

    LIBERAFX_CHECK(isInvitedCertificate(der.data(), der.size(), fingerprint));
    LIBERAFX_CHECK(isInvitedCertificate(otherDer.data(), otherDer.size(), otherFingerprint));
    auto capitals = fingerprint;
    for (auto& letter : capitals) letter = static_cast<char>(std::toupper(static_cast<unsigned char>(letter)));
    LIBERAFX_CHECK(isInvitedCertificate(der.data(), der.size(), capitals));

    // Another certificate, or a changed one, is refused, and the token stays inside.
    auto connection = liberafx::host::PreviewConnectionInvitation{"127.0.0.1", 8766, token, fingerprint};
    LIBERAFX_CHECK(previewTokenFor(connection, der.data(), der.size()) == token);
    LIBERAFX_CHECK(previewTokenFor(connection, otherDer.data(), otherDer.size()).empty());
    LIBERAFX_CHECK(previewTokenFor(connection, der.data(), der.size() - 1).empty());
    LIBERAFX_CHECK(previewTokenFor(connection, nullptr, 0).empty());
    for (const auto place : {std::size_t{0}, std::size_t{31}, std::size_t{63}})
    {
        auto wrong = fingerprint;
        wrong[place] = wrong[place] == '0' ? '1' : '0';
        LIBERAFX_CHECK(!isInvitedCertificate(der.data(), der.size(), wrong));
    }
    LIBERAFX_CHECK(!isInvitedCertificate(der.data(), der.size(), fingerprint.substr(1)));
    LIBERAFX_CHECK(!isInvitedCertificate(der.data(), der.size(), ""));
    auto changed = der;
    changed.back() ^= 1;
    LIBERAFX_CHECK(!isInvitedCertificate(changed.data(), changed.size(), fingerprint));

    // Godot trusts the whole text it is given, so a second certificate must never travel along.
    const auto shortText = std::string{"-----BEGIN CERTIFICATE-----\n-----END CERTIFICATE-----\n"};
    for (const auto& text : {certificate + otherCertificate, otherCertificate + certificate, certificate + "extra",
             "extra" + certificate, shortText, std::string{}, certificate.substr(0, certificate.size() - 5),
             certificate + std::string(kMaximumCertificateReply, '\n')})
    {
        LIBERAFX_CHECK(!readPreviewCertificate(text, der));
        LIBERAFX_CHECK(der.empty());
    }
}

int main()
{
    pipeNames();
    peers();
    invitationReplies();
    certificates();
    return 0;
}
