#include "LiberaPreviewConnectionInvitation.h"

#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"

bool ParseLiberaPreviewConnectionInvitation(const FString& text, FLiberaPreviewConnectionInvitation& result, FString& error)
{
    auto utf8 = FTCHARToUTF8(*text);
    auto parsed = liberafx::host::PreviewConnectionInvitation{};
    auto coreError = std::string{};
    if (!liberafx::host::parsePreviewConnectionInvitation(utf8.Get(), static_cast<std::size_t>(utf8.Length()), parsed, coreError))
    {
        error = FString(UTF8_TO_TCHAR(coreError.c_str()));
        return false;
    }

    result.host = FString(UTF8_TO_TCHAR(parsed.host.c_str()));
    result.port = parsed.port;
    result.accessToken = FString(UTF8_TO_TCHAR(parsed.accessToken.c_str()));
    result.certificateFingerprint = FString(UTF8_TO_TCHAR(parsed.certificateFingerprint.c_str()));
    error.Reset();
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewInvitationTest, "Libera.Editor.Preview.ConnectionInvitation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewInvitationTest::RunTest(const FString&)
{
    auto valid = FString(TEXT("{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\","
        "\"port\":8766,\"accessToken\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\","
        "\"certificateFingerprint\":\"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789\"}"));
    auto invitation = FLiberaPreviewConnectionInvitation{};
    auto error = FString{};
    TestTrue(TEXT("A valid clipboard invitation is parsed transactionally"),
        ParseLiberaPreviewConnectionInvitation(valid, invitation, error));
    TestTrue(TEXT("DNS hostnames are supported"), ParseLiberaPreviewConnectionInvitation(
        valid.Replace(TEXT("127.0.0.1"), TEXT("preview.local")), invitation, error));
    TestTrue(TEXT("IPv6 addresses are supported"), ParseLiberaPreviewConnectionInvitation(
        valid.Replace(TEXT("127.0.0.1"), TEXT("::1")), invitation, error));
    for (const auto& invalid : {
        valid.Replace(TEXT("\"version\":1"), TEXT("\"version\":2")),
        valid.Replace(TEXT("\"port\":8766"), TEXT("\"port\":8766,\"port\":9000")),
        valid.Replace(TEXT("\"host\":\"127.0.0.1\""), TEXT("\"host\":\"127.0.0.1\",\"\\u0068ost\":\"localhost\"")),
        valid.Replace(TEXT("\"port\":8766"), TEXT("\"port\":1.5")),
        valid.Replace(TEXT("\"port\":8766"), TEXT("\"port\":65536")),
        valid.Replace(TEXT("127.0.0.1"), TEXT("https://localhost/path")),
        valid.Replace(TEXT("127.0.0.1"), TEXT("localhost\\r\\nInjected")),
        valid.Replace(TEXT("127.0.0.1"), TEXT("999.0.0.1")),
        valid.Replace(TEXT("127.0.0.1"), TEXT(":::1")),
        valid.Replace(TEXT("127.0.0.1"), TEXT("::\uff11")),
        valid.Replace(TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"),
            TEXT("not-a-preview-token")),
        valid.LeftChop(1) + TEXT(",\"extra\":true}"),
        valid + TEXT("{}"),
        FString::ChrN(4097, TEXT('x'))})
    {
        TestFalse(TEXT("Malformed, duplicate, unsafe or oversized clipboard invitations are rejected"),
            ParseLiberaPreviewConnectionInvitation(invalid, invitation, error));
        TestTrue(TEXT("Rejected invitation does not replace the last validated endpoint"), invitation.host == TEXT("::1"));
    }
    return true;
}
#endif
