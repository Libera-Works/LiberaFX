#include "LbPreviewDiscovery.h"

#include <chrono>
#include <cstdint>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near // names of variables in other sources, when all of Core is compiled as one file
#undef far
#endif

namespace liberafx::livepreview {
#if defined(_WIN32)
namespace preview_discovery_detail {

constexpr const char* kInvitationRequest = "liberafx_preview_connection\n";
constexpr const char* kCertificateRequest = "liberafx_preview_certificate\n";
constexpr std::size_t kMaximumPipes = 32;
constexpr std::size_t kMaximumCandidates = 16;
constexpr int kMaximumScanned = 4096;
constexpr auto kQuestionTime = std::chrono::seconds(2);

class Handle final {
public:
    explicit Handle(HANDLE value = nullptr) noexcept : value_(value) {}
    ~Handle() { if (valid()) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    [[nodiscard]] auto valid() const noexcept -> bool { return value_ != nullptr && value_ != INVALID_HANDLE_VALUE; }
    [[nodiscard]] auto get() const noexcept -> HANDLE { return value_; }

private:
    HANDLE value_;
};

using Clock = std::chrono::steady_clock;

/// One overlapped read or write. Its buffer must live as long as the object, which takes an unfinished one back.
class Transfer final {
public:
    explicit Transfer(HANDLE pipe) noexcept : pipe_(pipe), event_(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
        operation_.hEvent = event_.get();
    }
    ~Transfer()
    {
        if (!pending_) return;
        CancelIoEx(pipe_, &operation_);
        auto ignored = DWORD{};
        GetOverlappedResult(pipe_, &operation_, &ignored, TRUE); // the system writes to operation_ until this returns
    }
    Transfer(const Transfer&) = delete;
    Transfer& operator=(const Transfer&) = delete;

    auto read(void* data, DWORD size) noexcept -> bool
    {
        return event_.valid() && started(ReadFile(pipe_, data, size, nullptr, &operation_));
    }
    auto write(const void* data, DWORD size) noexcept -> bool
    {
        return event_.valid() && started(WriteFile(pipe_, data, size, nullptr, &operation_));
    }
    /// Whether it is over. Never waits. size: the bytes, 0 when it failed.
    auto over(DWORD& size) noexcept -> bool
    {
        size = 0;
        if (!pending_) return true;
        if (GetOverlappedResult(pipe_, &operation_, &size, FALSE)) pending_ = false;
        else if (GetLastError() != ERROR_IO_INCOMPLETE) pending_ = false, size = 0;
        return !pending_;
    }

private:
    auto started(BOOL done) noexcept -> bool
    {
        pending_ = done || GetLastError() == ERROR_IO_PENDING;
        return pending_;
    }

    HANDLE pipe_;
    Handle event_;
    OVERLAPPED operation_{};
    bool pending_ = false;
};

auto userOf(HANDLE process, std::vector<std::uint8_t>& buffer) -> PSID
{
    auto raw = HANDLE{};
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) return nullptr;
    const auto token = Handle(raw);
    auto size = DWORD{};
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    if (size == 0 || size > 64 * 1024) return nullptr;
    buffer.resize(size);
    if (!GetTokenInformation(token.get(), TokenUser, buffer.data(), size, &size)) return nullptr;
    return reinterpret_cast<const TOKEN_USER*>(buffer.data())->User.Sid;
}

auto peerOf(HANDLE pipe, std::uint32_t namedProcess) -> PreviewPeer
{
    auto peer = PreviewPeer{};
    peer.namedProcess = namedProcess;
    auto serving = ULONG{};
    if (!GetNamedPipeServerProcessId(pipe, &serving)) return peer;
    const auto process = Handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, serving));
    if (!process.valid()) return peer;
    peer.servingProcess = serving;
    auto ours = std::vector<std::uint8_t>{};
    auto theirs = std::vector<std::uint8_t>{};
    const auto ourUser = userOf(GetCurrentProcess(), ours);
    const auto theirUser = userOf(process.get(), theirs);
    peer.sameUser = ourUser && theirUser && EqualSid(ourUser, theirUser);
    auto image = std::vector<wchar_t>(32768);
    auto length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, image.data(), &length)) return peer;
    for (auto index = DWORD{}; index < length; ++index)
    {
        if (image[index] == L'\\') peer.program.clear();
        // A letter outside ASCII makes the name a different one, never LiberaFx.exe.
        else peer.program += image[index] > 0 && image[index] < 128 ? static_cast<char>(image[index]) : '?';
    }
    return peer;
}

enum class Progress { Going, Done, Failed };

/// One question on a connection of its own, as the editor answers one and hangs up. Nothing in here waits.
class Question final {
public:
    Question(const std::string& pipeName, bool testPipe, const char* question, std::size_t maximumReply, const char* lastLine)
        : path_(L"\\\\.\\pipe\\" + std::wstring(pipeName.begin(), pipeName.end())), namedProcess_(previewPipeProcess(pipeName)),
          testPipe_(testPipe), question_(question), lastLine_(lastLine),
          // One byte more than allowed, so a reply that is too long shows.
          buffer_(maximumReply + 1), deadline_(Clock::now() + kQuestionTime)
    {
    }

    /// Takes what is there first, so an answer in time counts also when the engine looks late.
    auto look() -> Progress
    {
        const auto progress = pipe_ ? read() : connect();
        return progress == Progress::Going && Clock::now() >= deadline_ ? Progress::Failed : progress;
    }
    [[nodiscard]] auto reply() const -> std::string { return {buffer_.data(), size_}; }

private:
    auto connect() -> Progress
    {
        // Identification: whoever serves the pipe may learn who we are, but never act as us.
        const auto raw = CreateFileW(path_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (raw == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_PIPE_BUSY ? Progress::Going : Progress::Failed;
        pipe_ = std::make_unique<Handle>(raw);
        if (!trustsPreviewPeer(peerOf(raw, namedProcess_), testPipe_)) return Progress::Failed;
        // The first read waits before the question goes out, because the editor hangs up right after its answer.
        if (!startRead()) return Progress::Failed;
        sent_ = std::make_unique<Transfer>(raw);
        return sent_->write(question_, static_cast<DWORD>(std::char_traits<char>::length(question_))) ? Progress::Going : Progress::Failed;
    }
    auto startRead() -> bool
    {
        answer_ = std::make_unique<Transfer>(pipe_->get());
        return answer_->read(buffer_.data() + size_, static_cast<DWORD>(buffer_.size() - size_));
    }
    auto read() -> Progress
    {
        for (;;)
        {
            auto received = DWORD{};
            if (!answer_->over(received)) return Progress::Going;
            size_ += received;
            if (received == 0 || size_ == buffer_.size()) return Progress::Failed;
            const auto text = std::string_view{buffer_.data(), size_};
            const auto last = text.find(lastLine_);
            if (last != std::string_view::npos && text.find('\n', last) != std::string_view::npos) return Progress::Done;
            if (!startRead()) return Progress::Failed;
        }
    }

    std::wstring path_;
    std::uint32_t namedProcess_;
    bool testPipe_;
    const char* question_;
    const char* lastLine_;
    std::vector<char> buffer_; // outlives the transfers below
    std::size_t size_ = 0;
    Clock::time_point deadline_;
    std::unique_ptr<Handle> pipe_;
    std::unique_ptr<Transfer> sent_, answer_;
};

/// One editor: its invitation, then its certificate when the engine needs it.
class Editor final {
public:
    Editor(std::string pipeName, bool testPipe, bool withCertificate) : testPipe_(testPipe), withCertificate_(withCertificate)
    {
        candidate.pipeName = std::move(pipeName);
        question_ = std::make_unique<Question>(candidate.pipeName, testPipe_, kInvitationRequest, kMaximumInvitationReply, "");
    }

    auto look() -> Progress
    {
        if (progress_ == Progress::Going) progress_ = question_->look();
        else return progress_;
        if (progress_ == Progress::Going) return progress_;
        const auto reply = question_->reply();
        question_.reset(); // hangs up, so the editor can listen again
        if (progress_ == Progress::Failed) return progress_;
        if (candidate.invitation.empty())
        {
            if (!readInvitationReply(reply, candidate.invitation, candidate.connection)) return progress_ = Progress::Failed;
            if (!withCertificate_) return progress_;
            question_ = std::make_unique<Question>(candidate.pipeName, testPipe_, kCertificateRequest, kMaximumCertificateReply,
                "-----END CERTIFICATE-----");
            return progress_ = Progress::Going;
        }
        auto der = std::vector<std::uint8_t>{};
        if (!readPreviewCertificate(reply, der) ||
            !isInvitedCertificate(der.data(), der.size(), candidate.connection.certificateFingerprint)) return progress_ = Progress::Failed;
        candidate.certificatePem = reply;
        return progress_;
    }

    PreviewCandidate candidate;

private:
    bool testPipe_, withCertificate_;
    Progress progress_ = Progress::Going;
    std::unique_ptr<Question> question_;
};

auto pipesOfEditors(std::vector<std::string>& names) -> bool
{
    auto data = WIN32_FIND_DATAW{};
    const auto search = FindFirstFileW(L"\\\\.\\pipe\\*", &data);
    if (search == INVALID_HANDLE_VALUE) return true;
    auto few = true;
    auto scanned = 0;
    do
    {
        auto name = std::string{};
        for (auto letter = data.cFileName; *letter; ++letter) name += *letter < 128 ? static_cast<char>(*letter) : '?';
        if (previewPipeProcess(name) != 0) names.push_back(std::move(name));
        few = names.size() <= kMaximumPipes && ++scanned <= kMaximumScanned;
    } while (few && FindNextFileW(search, &data));
    FindClose(search);
    return few;
}

} // namespace preview_discovery_detail
#endif

struct PreviewDiscovery::State final {
    PreviewDiscoveryOutcome outcome = PreviewDiscoveryOutcome::NoEditor;
#if defined(_WIN32)
    std::vector<std::unique_ptr<preview_discovery_detail::Editor>> editors;
#endif
};

PreviewDiscovery::PreviewDiscovery() = default;
PreviewDiscovery::~PreviewDiscovery() = default;

void PreviewDiscovery::cancel() { state_.reset(); }

void PreviewDiscovery::begin(const PreviewDiscoveryRequest& request)
{
    cancel();
    state_ = std::make_unique<State>();
#if defined(_WIN32)
    using namespace preview_discovery_detail;
    const auto testPipe = !request.testPipe.empty();
    auto names = std::vector<std::string>{};
    if (testPipe)
    {
        if (isPreviewTestPipe(request.testPipe)) names.push_back(request.testPipe);
        else state_->outcome = PreviewDiscoveryOutcome::InvalidTestPipe;
    }
    else if (!request.onlyPipe.empty())
    {
        if (previewPipeProcess(request.onlyPipe) != 0) names.push_back(request.onlyPipe);
    }
    else if (!pipesOfEditors(names))
    {
        names.clear();
        state_->outcome = PreviewDiscoveryOutcome::TooManyPipes;
    }
    for (auto& name : names)
        state_->editors.push_back(std::make_unique<Editor>(std::move(name), testPipe, request.withCertificate));
#else
    static_cast<void>(request);
    state_->outcome = PreviewDiscoveryOutcome::Unsupported;
#endif
}

auto PreviewDiscovery::running() const noexcept -> bool { return state_ != nullptr; }

auto PreviewDiscovery::poll(PreviewDiscoveryResult& result) -> bool
{
    if (!state_) return false;
    auto found = PreviewDiscoveryResult{state_->outcome, {}};
#if defined(_WIN32)
    using namespace preview_discovery_detail;
    auto going = false;
    for (auto& editor : state_->editors) going |= editor->look() == Progress::Going; // all of them, side by side
    if (going) return false;
    for (auto& editor : state_->editors)
        if (editor->look() == Progress::Done) found.candidates.push_back(std::move(editor->candidate));
    if (found.candidates.size() > kMaximumCandidates) found = {PreviewDiscoveryOutcome::TooManyEditors, {}};
    else if (!found.candidates.empty()) found.outcome = PreviewDiscoveryOutcome::Found;
#endif
    state_.reset();
    result = std::move(found);
    return true;
}

} // namespace liberafx::livepreview
