#pragma once
// The editor's end of a pipe, played by a test. Windows only.
#include "../../TestCheck.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace preview_test {
// Answers like the editor: one question for each connection, then it hangs up. An empty answer means silence.
class PreviewTestPipe final {
public:
    PreviewTestPipe(std::string name, std::string invitationReply, std::string certificateReply = {})
        : name_(std::move(name)), invitation_(std::move(invitationReply)), certificate_(std::move(certificateReply))
    {
        pipe_ = CreateNamedPipeA(("\\\\.\\pipe\\" + name_).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 16384, 16384, 0, nullptr);
        LIBERAFX_CHECK(pipe_ != INVALID_HANDLE_VALUE);
        worker_ = std::thread([this] { serve(); done_.store(true); });
    }
    ~PreviewTestPipe()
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
} // namespace preview_test
#endif
