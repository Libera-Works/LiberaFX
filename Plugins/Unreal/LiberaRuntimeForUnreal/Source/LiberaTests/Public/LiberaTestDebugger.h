#pragma once

// Tests of the execution debugger: the editor's side of its pipe, in the test's own process (docs/design/execution-debugger.md).
#include "CoreMinimal.h"
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Windows/WindowsHWrapper.h"
#include <array>

namespace LiberaTestDebugger
{
// The editor's side of the pipe: one command and its answer at a time.
struct FController
{
    FString Invitation = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    HANDLE Pipe = INVALID_HANDLE_VALUE;
    uint64 Identity = 14695981039346656037ULL;
    double Deadline = 0;
    std::array<uint8, 2456> Frame{};

    explicit FController(const TArray<uint8>& package)
    {
        const auto name = FString(TEXT("\\\\.\\pipe\\LiberaFx.ExecutionDebug.")) + Invitation;
        Pipe = CreateNamedPipeW(*name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, nullptr);
        for (auto byte : package) Identity = (Identity ^ byte) * 1099511628211ULL;
        Restart();
    }
    ~FController() { if (Pipe != INVALID_HANDLE_VALUE) CloseHandle(Pipe); }
    UE_NONCOPYABLE(FController)

    void Restart() { Deadline = FPlatformTime::Seconds() + 5; }
    template <typename T> bool Until(T predicate) const
    {
        do {
            if (predicate()) return true;
            FPlatformProcess::SleepNoStats(.002f);
        } while (FPlatformTime::Seconds() < Deadline);
        return false;
    }
    bool Connect() const
    {
        return Until([&] { return ConnectNamedPipe(Pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED; });
    }
    // 0 reads the state, 1 attaches, 4 pauses before the next node, 5 runs one node and pauses again,
    // 6 goes on (LbExecutionDebugProtocol.h).
    bool Exchange(uint8 operation)
    {
        auto command = std::array<uint8, 32>{};
        FMemory::Memcpy(command.data(), "LFD3", 4);
        command[4] = operation;
        for (auto i = 0u; i < 8; ++i) command[8 + i] = static_cast<uint8>(Identity >> (8 * i));
        auto count = DWORD{};
        return WriteFile(Pipe, command.data(), static_cast<DWORD>(command.size()), &count, nullptr) &&
            count == command.size() &&
            Until([&] { return PeekNamedPipe(Pipe, nullptr, 0, nullptr, &count, nullptr) && count >= Frame.size(); }) &&
            ReadFile(Pipe, Frame.data(), static_cast<DWORD>(Frame.size()), &count, nullptr) &&
            count == Frame.size() && FMemory::Memcmp(Frame.data(), "LFD3", 4) == 0;
    }
    bool Paused() { return Until([&] { return Exchange(0) && Frame[4] == 2; }); }
};
}
#endif
