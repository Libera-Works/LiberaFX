#include "liberafx/LbInterop.h"
#include "liberafx/LbExecutionDebugInterop.h"
#if defined(_WIN32)
#define NOMINMAX
#include <Windows.h>
#include <chrono>
#include <thread>
#endif
#include <algorithm>
#include <array>
#include "../TestCheck.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

// Package-host coverage retained from the retired standalone interop suite.
namespace {
#if defined(_WIN32)
static void verifyPackageDebugger(const std::filesystem::path& path)
{
    auto file = std::ifstream(path / "GameIo.lfxp", std::ios::binary);
    auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    LIBERAFX_CHECK(!bytes.empty());
    auto hash = UINT64_C(14695981039346656037);
    for (auto b : bytes) hash = (hash ^ b) * UINT64_C(1099511628211);
    auto host = LiberaSpawnableHostHandle{}, foreign = LiberaSpawnableHostHandle{};
    for (auto* handle : {&host, &foreign})
        LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 128, 10000, handle) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_fire_game_signal(host, "spawn") == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_fire_game_signal(host, "spawn") == LIBERA_OK);
    auto spawned = std::vector<LiberaSpawnableHostEvent>{};
    for (;;) {
        auto item = LiberaSpawnableHostEvent{};
        auto has = uint32_t{};
        LIBERAFX_CHECK(libera_spawnable_host_next_event(host, &item, &has) == LIBERA_OK);
        if (!has) break;
        if (item.kind == 1) spawned.push_back(item);
    }
    LIBERAFX_CHECK(spawned.size() == 2 && spawned[0].instanceId != spawned[1].instanceId);
    auto generation = uint64_t{};
    LIBERAFX_CHECK(libera_spawnable_debug_generation(host, &generation) == LIBERA_OK && generation != 0);
    LIBERAFX_CHECK(libera_spawnable_debug_attach(foreign, generation, nullptr, 0, "") == LIBERA_INVALID_HANDLE);
    auto verify = [&](const LiberaSpawnableHostEvent* child, double time) {
        auto invitation = std::string("a3b102031405060708090a0b");
        invitation.back() = child ? '2' : '1';
        auto processId = static_cast<std::uint32_t>(GetCurrentProcessId());
        for (auto shift = 28; shift >= 0; shift -= 4)
            invitation += "0123456789abcdef"[(processId >> shift) & 15];
        LIBERAFX_CHECK(invitation.size() == 32);
        auto pipe = CreateNamedPipeA(("\\\\.\\pipe\\LiberaFx.ExecutionDebug." + invitation).c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, nullptr);
        LIBERAFX_CHECK(pipe != INVALID_HANDLE_VALUE);
        LIBERAFX_CHECK(libera_spawnable_debug_attach(host, generation, child ? child->containerId : nullptr,
            child ? child->instanceId : 0, invitation.c_str()) == LIBERA_OK);
        auto until = [](auto predicate) {
            auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
            while (!predicate()) {
                LIBERAFX_CHECK(std::chrono::steady_clock::now() < end);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        };
        until([&] { return ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED; });
        auto exchange = [&](uint8_t op) {
            auto command = std::array<uint8_t, 32>{};
            auto frame = std::array<uint8_t, 2456>{};
            std::memcpy(command.data(), "LFD3", 4);
            command[4] = op;
            for (auto i = 0u; i < 8; ++i) command[8 + i] = static_cast<uint8_t>(hash >> (8 * i));
            auto count = DWORD{};
            LIBERAFX_CHECK(WriteFile(pipe, command.data(), static_cast<DWORD>(command.size()), &count, nullptr) && count == command.size());
            until([&] { return PeekNamedPipe(pipe, nullptr, 0, nullptr, &count, nullptr) && count >= frame.size(); });
            LIBERAFX_CHECK(ReadFile(pipe, frame.data(), static_cast<DWORD>(frame.size()), &count, nullptr) && count == frame.size());
            return frame;
        };
        auto attached = exchange(1);
        LIBERAFX_CHECK(attached[5] == 0 && attached[2424] == static_cast<uint8_t>(generation));
        LIBERAFX_CHECK(attached[2432] == (child ? static_cast<uint8_t>(child->instanceId) : 0));
        if (child) LIBERAFX_CHECK(std::memcmp(attached.data() + 2440, child->containerId, 16) == 0);
        LIBERAFX_CHECK(exchange(4)[5] == 0);
        LIBERAFX_CHECK(libera_spawnable_debug_submit(host, 0, time, .01, nullptr, 0, nullptr, nullptr) == LIBERA_OK);
        until([&] { return exchange(0)[4] == 2; });
        auto count = uint64_t{};
        LIBERAFX_CHECK(libera_spawnable_host_active_count(host, &count) == LIBERA_BUSY);
        LIBERAFX_CHECK(libera_spawnable_host_fire_game_signal(host, "spawn") == LIBERA_BUSY);
        LIBERAFX_CHECK(libera_spawnable_debug_submit(host, 0, time, .01, nullptr, 0, nullptr, nullptr) == LIBERA_BUSY);
        LIBERAFX_CHECK(exchange(5)[5] == 0);
        until([&] { return exchange(0)[4] == 2; });
        CloseHandle(pipe); // Lose the editor while the real worker is paused.
        auto work = static_cast<LiberaResult>(LIBERA_NOT_READY);
        until([&] { return libera_spawnable_debug_poll(host, &work) == LIBERA_OK; });
        LIBERAFX_CHECK(work == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_debug_detach(host) == LIBERA_OK);
        // Two Spawnable instances plus the root Direct Draw (a one-particle CPU system) stay active.
        LIBERAFX_CHECK(libera_spawnable_host_active_count(host, &count) == LIBERA_OK && count == 3);
    };
    verify(nullptr, .1);
    verify(&spawned[0], .2);
    LIBERAFX_CHECK(libera_spawnable_host_force_terminate(host, 1, spawned[0].containerId, spawned[0].instanceId) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_debug_attach(host, generation, spawned[0].containerId, spawned[0].instanceId, "") == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK && libera_spawnable_host_release(foreign) == LIBERA_OK);
}

#endif

void verifyCpuParticleReadFixture(const std::filesystem::path& directory)
{
    auto file=std::ifstream(directory / "CpuFountain-1000.lfxp",std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),{});
    auto idFile=std::ifstream(directory / "CpuFountain-1000.id",std::ios::binary);
    auto id=std::array<std::uint8_t,16>{}, scope=std::array<std::uint8_t,16>{};
    idFile.read(reinterpret_cast<char*>(id.data()),id.size());
    LIBERAFX_CHECK(idFile.gcount()==16);
    LiberaSpawnableHostHandle host=0;
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(),bytes.size(),8,4*1024*1024,128,10000,&host)==LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(host,0,0)==LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(host,1.0/60,1.0/60)==LIBERA_OK);
    std::uint32_t count=0;
    LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_count(host,id.data(),&count)==LIBERA_OK && count==1000);
    std::array<LiberaCpuParticleSnapshot,258> snapshots{};
    std::array<LiberaCpuParticleTiming,258> timings{};
    snapshots.front().id=snapshots.back().id=UINT64_MAX;
    timings.front().age=timings.back().age=-123;
    for (auto first=0u;first<count;first+=256) {
        std::uint32_t written=999;
        LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host,scope.data(),0,id.data(),first,
            snapshots.data()+1,timings.data()+1,256,&written)==LIBERA_OK && written==std::min(256u,count-first));
        LIBERAFX_CHECK(snapshots.front().id==UINT64_MAX && snapshots.back().id==UINT64_MAX && timings.front().age==-123 && timings.back().age==-123);
        for (auto index=0u;index<written;++index) {
            auto expected=LiberaCpuParticleSnapshot{};
            auto age=0.0, life=0.0;
            LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_at(host,id.data(),first+index,&expected)==LIBERA_OK);
            LIBERAFX_CHECK(std::memcmp(&expected,&snapshots[index+1],sizeof(expected))==0);
            LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_timing(host,scope.data(),0,id.data(),first+index,&age,&life)==LIBERA_OK);
            LIBERAFX_CHECK(age==timings[index+1].age && life==timings[index+1].life);
        }
    }
    std::uint32_t written=999;
    LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host,scope.data(),0,id.data(),count,snapshots.data(),nullptr,1,&written)==LIBERA_OK && written==0);
    LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host,scope.data(),0,id.data(),count+1,snapshots.data(),nullptr,1,&written)==LIBERA_INVALID_ARGUMENT && written==0);
    LIBERAFX_CHECK(libera_spawnable_host_release(host)==LIBERA_OK);
}


}
int main(int argc, char** argv)
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    if (argc != 3) {
        std::cout << "Supply --cpu or --debug and a compiler-produced fixture directory.\n";
        return 77;
    }
    const auto mode = std::string(argv[1]);
    if (mode == "--cpu") verifyCpuParticleReadFixture(argv[2]);
#if defined(_WIN32)
    else if (mode == "--debug") verifyPackageDebugger(argv[2]);
#endif
    else return 1;
    return 0;
}
