// Asks real pipes that this program serves itself. The same program runs a second time under the name LiberaFx.exe (argument
// "editor"), where the check of the program lets it through without the test pipe.
#include "Live/Preview/LbPreviewDiscovery.h"

#include "../../TestCheck.h"
#include "PreviewTestData.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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
    discovery.begin({testPipe, withCertificate});
    return waitFor(discovery);
}

#if defined(_WIN32)
// Answers like the editor: one question for each connection, then it hangs up. An empty answer means silence.
class Server final {
public:
    Server(std::string name, std::string invitationReply, std::string certificateReply = {})
        : name_(std::move(name)), invitation_(std::move(invitationReply)), certificate_(std::move(certificateReply))
    {
        pipe_ = CreateNamedPipeA(("\\\\.\\pipe\\" + name_).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 16384, 16384, 0, nullptr);
        LIBERAFX_CHECK(pipe_ != INVALID_HANDLE_VALUE);
        worker_ = std::thread([this] { serve(); done_.store(true); });
    }
    ~Server()
    {
        stop_.store(true);
        while (!done_.load()) // a client that comes and goes wakes a server that waits for its next one
        {
            const auto client = CreateFileA(("\\\\.\\pipe\\" + name_).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (client != INVALID_HANDLE_VALUE) CloseHandle(client);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        worker_.join();
        CloseHandle(pipe_);
    }
    [[nodiscard]] auto name() const -> const std::string& { return name_; }
    [[nodiscard]] auto questions() const -> int { return questions_.load(); }

private:
    void serve()
    {
        while (!stop_.load())
        {
            if (!ConnectNamedPipe(pipe_, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED)
            {
                DisconnectNamedPipe(pipe_); // the client left before we looked
                continue;
            }
            auto question = std::string{};
            auto letter = char{};
            auto size = DWORD{};
            while (!stop_.load() && question.size() < 64 && ReadFile(pipe_, &letter, 1, &size, nullptr) && size == 1)
            {
                question += letter;
                if (letter == '\n') break;
            }
            const auto first = question == "liberafx_preview_connection\n";
            if (first || question == "liberafx_preview_certificate\n")
            {
                questions_.fetch_add(1);
                const auto& reply = first ? invitation_ : certificate_;
                // In two parts, so the client has to put them together.
                const auto half = reply.size() / 2;
                if (!reply.empty())
                {
                    WriteFile(pipe_, reply.data(), static_cast<DWORD>(half), &size, nullptr);
                    WriteFile(pipe_, reply.data() + half, static_cast<DWORD>(reply.size() - half), &size, nullptr);
                }
                ReadFile(pipe_, &letter, 1, &size, nullptr); // until the client has read it and leaves
            }
            DisconnectNamedPipe(pipe_);
        }
    }

    std::string name_, invitation_, certificate_;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    std::atomic<bool> stop_{false}, done_{false};
    std::atomic<int> questions_{0};
    std::thread worker_;
};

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
        const auto server = Server(ownPipe(), invitation() + "\n", certificate);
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
        const auto server = Server(name, reply);
        const auto result = search(name);
        LIBERAFX_CHECK(result.outcome == PreviewDiscoveryOutcome::NoEditor && result.candidates.empty());
        LIBERAFX_CHECK(server.questions() == 1);
    }
    // The certificate must be the one of the invitation, and alone.
    for (const auto& reply : {otherCertificate, "x" + certificate, certificate + "more\n", std::string(9000, 'x')})
    {
        const auto server = Server(name, invitation() + "\n", reply);
        LIBERAFX_CHECK(search(name, true).outcome == PreviewDiscoveryOutcome::NoEditor);
        LIBERAFX_CHECK(server.questions() == 2);
    }
    // Two of them: the server sends one after the other, and only the checked one may come out.
    {
        const auto server = Server(name, invitation() + "\n", certificate + otherCertificate);
        const auto result = search(name, true);
        LIBERAFX_CHECK(result.candidates.empty() || result.candidates[0].certificatePem == certificate);
    }
}

static void strangers()
{
    // Not LiberaFx.exe: without the test pipe it is never asked, although it serves the right name.
    {
        const auto server = Server(ownPipe(), invitation() + "\n");
        auto discovery = PreviewDiscovery{};
        discovery.begin();
        LIBERAFX_CHECK(!listed(waitFor(discovery), server.name()));
        LIBERAFX_CHECK(server.questions() == 0);
    }
    // Another process than its name says: refused for a test pipe as well.
    {
        const auto server = Server(pipeName(std::to_string(GetCurrentProcessId() + 1)), invitation() + "\n");
        LIBERAFX_CHECK(search(server.name()).outcome == PreviewDiscoveryOutcome::NoEditor);
        LIBERAFX_CHECK(server.questions() == 0);
    }
    LIBERAFX_CHECK(search(pipeName("4294967295")).outcome == PreviewDiscoveryOutcome::NoEditor);
    LIBERAFX_CHECK(search("Other.Pipe").outcome == PreviewDiscoveryOutcome::InvalidTestPipe);
    LIBERAFX_CHECK(search(pipeName("a\\b")).outcome == PreviewDiscoveryOutcome::InvalidTestPipe);
}

static void silence()
{
    const auto server = Server(ownPipe() + ".silent", "");
    auto started = Clock::now();
    LIBERAFX_CHECK(search(server.name()).outcome == PreviewDiscoveryOutcome::NoEditor);
    LIBERAFX_CHECK(Clock::now() - started >= std::chrono::milliseconds(1900)); // it did wait for the answer, then gave up

    auto discovery = PreviewDiscovery{};
    auto result = PreviewDiscoveryResult{};
    discovery.begin({server.name(), false});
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
    const auto server = Server(ownPipe(), invitation() + "\n", certificate);
    auto discovery = PreviewDiscovery{};
    discovery.begin({"", true});
    LIBERAFX_CHECK(listed(waitFor(discovery), server.name()));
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
