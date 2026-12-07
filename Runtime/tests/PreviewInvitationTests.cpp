#include "liberafx/host/LbPreviewConnectionInvitation.h"

#include <cassert>
#include <string>

int main()
{
    const std::string valid =
        "{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\","
        "\"port\":8766,\"accessToken\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\","
        "\"certificateFingerprint\":\"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789\"}";

    liberafx::host::PreviewConnectionInvitation invitation;
    std::string error;
    assert(liberafx::host::parsePreviewConnectionInvitation(valid.data(), valid.size(), invitation, error));
    assert(invitation.host == "127.0.0.1");
    assert(invitation.port == 8766);
    assert(error.empty());

    auto replaceFirst = [](std::string text, const std::string& from, const std::string& to) {
        const auto pos = text.find(from);
        assert(pos != std::string::npos);
        text.replace(pos, from.size(), to);
        return text;
    };

    const std::string dns = replaceFirst(valid, "127.0.0.1", "preview.local");
    assert(liberafx::host::parsePreviewConnectionInvitation(dns.data(), dns.size(), invitation, error));
    assert(invitation.host == "preview.local");

    const std::string ipv6 = replaceFirst(valid, "127.0.0.1", "::1");
    assert(liberafx::host::parsePreviewConnectionInvitation(ipv6.data(), ipv6.size(), invitation, error));
    assert(invitation.host == "::1");

    const std::string invalidCases[] = {
        replaceFirst(valid, "\"version\":1", "\"version\":2"),
        replaceFirst(valid, "\"port\":8766", "\"port\":8766,\"port\":9000"),
        replaceFirst(valid, "\"host\":\"127.0.0.1\"", "\"host\":\"127.0.0.1\",\"\\u0068ost\":\"localhost\""),
        replaceFirst(valid, "\"port\":8766", "\"port\":1.5"),
        replaceFirst(valid, "\"port\":8766", "\"port\":65536"),
        replaceFirst(valid, "127.0.0.1", "https://localhost/path"),
        replaceFirst(valid, "127.0.0.1", "localhost\\r\\nInjected"),
        replaceFirst(valid, "127.0.0.1", "999.0.0.1"),
        replaceFirst(valid, "127.0.0.1", ":::1"),
        replaceFirst(valid, "127.0.0.1", "::\xef\xbc\x91"),
        replaceFirst(valid,
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
            "not-a-preview-token"),
        valid.substr(0, valid.size() - 1) + ",\"extra\":true}",
        valid + "{}",
        std::string(4097, 'x')
    };

    for (const auto& invalid : invalidCases)
    {
        assert(!liberafx::host::parsePreviewConnectionInvitation(invalid.data(), invalid.size(), invitation, error));
        assert(invitation.host == "::1");
        assert(!error.empty());
    }

    return 0;
}
