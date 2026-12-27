// Asks real pipes that this program serves itself. The same program runs a second time under the name LiberaFx.exe (argument
// "editor"), where the check of the program lets it through without the test pipe.
#include "Live/Preview/LbPreviewDiscovery.h"

#include "../../TestCheck.h"
#include "PreviewTestData.h"
#include "PreviewTestPipe.h"

#include <chrono>
#include <cstring>
#include <thread>

using namespace liberafx::livepreview;
using namespace preview_test;
using Clock = std::chrono::steady_clock;

static auto waitFor(PreviewDiscovery& discovery) -> PreviewDiscoveryResult
{
    auto result = PreviewDiscoveryResult{};
    const auto end = Clock::now() + std::chrono::seconds(60);
    while (!discovery.poll(result))
    {
        LIBERAFX_CHECK(Clock::now() < end);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    LIBERAFX_CHECK(!discovery.running());
    LIBERAFX_CHECK(!discovery.poll(result)); // once
    return result;
}

static auto search(const std::string& testPipe, bool withCertificate = false) -> PreviewDiscoveryResult
{
    auto discovery = PreviewDiscovery{};
    discovery.begin({testPipe, "", withCertificate});
    return waitFor(discovery);
}

#if defined(_WIN32)
static auto pipeName(const std::string& end) -> std::string { return "LiberaFX.Preview." + end; }
static auto ownPipe() -> std::string { return pipeName(std::to_string(GetCurrentProcessId())); }

static auto listed(const PreviewDiscoveryResult& result, const std::string& name) -> bool
{
    for (const auto& candidate : result.candidates)
        if (candidate.pipeName == name) return true;
    return false;
}

static void answers()
{
    {
        const auto server = PreviewTestPipe(ownPipe(), invitation() + "\n", certificate);
        for (auto again = 0; again < 2; ++again)
        {
            const auto result = search(server.name());
            LIBERAFX_CHECK(result.outcome == PreviewDiscoveryOutcome::Found && result.candidates.size() == 1);
            LIBERAFX_CHECK(result.candidates[0].invitation == invitation() && result.candidates[0].certificatePem.empty());
            LIBERAFX_CHECK(result.candidates[0].connection.accessToken == token);
        }
        LIBERAFX_CHECK(server.questions() == 2);
        const auto result = search(server.name(), true);
        LIBERAFX_CHECK(result.candidates.size() == 1 && result.candidates[0].certificatePem == certificate);
    }
    const auto name = ownPipe() + ".x";
    for (const auto& reply : {std::string{"{}\n"}, invitation() + "\nmore", std::string(5000, 'x'),
             invitation(fingerprint, "192.168.0.2") + "\n"})
    {
        const auto server = PreviewTestPipe(name, reply);
        const auto result = search(name);
        LIBERAFX_CHECK(result.outcome == PreviewDiscoveryOutcome::NoEditor && result.candidates.empty());
        LIBERAFX_CHECK(server.questions() == 1);
    }
    // The certificate must be the one of the invitation, and alone.
    for (const auto& reply : {otherCertificate, "x" + certificate, certificate + "more\n", std::string(9000, 'x')})
    {
        const auto server = PreviewTestPipe(name, invitation() + "\n", reply);
        LIBERAFX_CHECK(search(name, true).outcome == PreviewDiscoveryOutcome::NoEditor);
        LIBERAFX_CHECK(server.questions() == 2);
    }
    // Two of them: the server sends one after the other, and only the checked one may come out.
    {
        const auto server = PreviewTestPipe(name, invitation() + "\n", certificate + otherCertificate);
        const auto result = search(name, true);
        LIBERAFX_CHECK(result.candidates.empty() || result.candidates[0].certificatePem == certificate);
    }
}

static void strangers()
{
    // Not LiberaFx.exe: without the test pipe it is never asked, although it serves the right name.
    {
        const auto server = PreviewTestPipe(ownPipe(), invitation() + "\n");
        auto discovery = PreviewDiscovery{};
        discovery.begin();
        LIBERAFX_CHECK(!listed(waitFor(discovery), server.name()));
        discovery.begin({"", server.name(), false});
        LIBERAFX_CHECK(waitFor(discovery).outcome == PreviewDiscoveryOutcome::NoEditor);
        LIBERAFX_CHECK(server.questions() == 0);
    }
    // Another process than its name says: refused for a test pipe as well.
    {
        const auto server = PreviewTestPipe(pipeName(std::to_string(GetCurrentProcessId() + 1)), invitation() + "\n");
        LIBERAFX_CHECK(search(server.name()).outcome == PreviewDiscoveryOutcome::NoEditor);
        LIBERAFX_CHECK(server.questions() == 0);
    }
    LIBERAFX_CHECK(search(pipeName("4294967295")).outcome == PreviewDiscoveryOutcome::NoEditor);
    LIBERAFX_CHECK(search("Other.Pipe").outcome == PreviewDiscoveryOutcome::InvalidTestPipe);
    LIBERAFX_CHECK(search(pipeName("a\\b")).outcome == PreviewDiscoveryOutcome::InvalidTestPipe);
}

static void silence()
{
    const auto server = PreviewTestPipe(ownPipe() + ".silent", "");
    auto started = Clock::now();
    LIBERAFX_CHECK(search(server.name()).outcome == PreviewDiscoveryOutcome::NoEditor);
    LIBERAFX_CHECK(Clock::now() - started >= std::chrono::milliseconds(1900)); // it did wait for the answer, then gave up

    auto discovery = PreviewDiscovery{};
    auto result = PreviewDiscoveryResult{};
    discovery.begin({server.name(), "", false});
    LIBERAFX_CHECK(discovery.running() && !discovery.poll(result));
    while (server.questions() < 2)
    {
        LIBERAFX_CHECK(!discovery.poll(result) && Clock::now() - started < std::chrono::seconds(60));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    started = Clock::now();
    discovery.cancel();
    LIBERAFX_CHECK(Clock::now() - started < std::chrono::milliseconds(1500)); // not the two seconds of a question
    LIBERAFX_CHECK(!discovery.running() && !discovery.poll(result));
}

static void editor()
{
    const auto server = PreviewTestPipe(ownPipe(), invitation() + "\n", certificate);
    auto discovery = PreviewDiscovery{};
    discovery.begin({"", "", true});
    LIBERAFX_CHECK(listed(waitFor(discovery), server.name()));
    discovery.begin({"", server.name(), true});
    LIBERAFX_CHECK(waitFor(discovery).candidates.size() == 1);
}
#endif

int main(int count, char** arguments)
{
#if defined(_WIN32)
    if (count == 2 && std::strcmp(arguments[1], "editor") == 0)
    {
        editor();
        return 0;
    }
    answers();
    strangers();
    silence();
#else
    static_cast<void>(count);
    static_cast<void>(arguments);
    LIBERAFX_CHECK(search("").outcome == PreviewDiscoveryOutcome::Unsupported);
#endif
    return 0;
}
