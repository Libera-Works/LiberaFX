#include "liberafx/LbInterop.h"
#include "liberafx/LbExecutionDebugInterop.h"
#include "liberafx/LbSpawnablePackage.h"
#include <cstdint>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

namespace liberafx::interop_pool_tests {
void require(bool valid,const char* message) { if (!valid) throw std::runtime_error(message); }
void check(LiberaResult result) { if (result!=LIBERA_OK) throw std::runtime_error("Unexpected pool ABI result: "+std::to_string(result)); }
void fixture(const char* path) {
    auto stream=std::ifstream(path,std::ios::binary); require(stream.good(),"Missing compiled pool ABI fixture.");
    const auto bytes=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream),{});
    LiberaEffectWorldHandle world=0;
    check(libera_effect_world_create(3,2,&world));
    auto wrongWorldOwner=LiberaResult{LIBERA_OK};
    std::thread worldOther([&] { wrongWorldOwner=libera_effect_world_advance(world,nullptr,0); }); worldOther.join();
    require(wrongWorldOwner==LIBERA_BUSY,"ABI effect world ignored owner thread.");
    auto package=SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(),bytes.size(),package)==Result::Ok && package.cpuPrograms.size()>24,"Invalid CPU fixture.");
    std::array<std::uint8_t,16> id{}; std::copy_n(package.cpuPrograms.data()+8,16,id.data());
    auto limited=LiberaSpawnableHostPoolOptions{1,1,128,10000,4,1,1024*1024};
    LiberaSpawnableHostPoolHandle limitedPool=0;
    require(libera_spawnable_host_pool_create(bytes.data(),bytes.size(),&limited,&limitedPool)==LIBERA_INVALID_ARGUMENT && !limitedPool,
        "Pool accepted reserved options.");
    limited.reserved=0;
    check(libera_spawnable_host_pool_create(bytes.data(),bytes.size(),&limited,&limitedPool));
    check(libera_spawnable_host_pool_release(limitedPool));
    auto options=LiberaSpawnableHostPoolOptions{3,2,128,10000};
    LiberaSpawnableHostPoolHandle pool=0; check(libera_spawnable_host_pool_create(bytes.data(),bytes.size(),&options,&pool));
    LiberaSpawnableHostPoolStats stats{}; check(libera_spawnable_host_pool_stats(pool,&stats));
    require(stats.capacity==3 && stats.active==0 && stats.available==3 && stats.preparationWorkers<=2,"Invalid pool ABI stats.");
    std::array<LiberaSpawnableHostHandle,3> held{};
    for (auto& handle:held) check(libera_spawnable_host_pool_acquire(pool,&handle));
    for (auto handle : held)
    {
        std::uint32_t flags = 0;
        check(libera_spawnable_host_execution_capabilities(handle, &flags));
        require(flags == 15, "Builtin prepared host lost execution capabilities.");
    }
    std::array<LiberaEffectFrame,3> frames{};
    for (auto index=0u;index<held.size();++index) { frames[index]={held[index],0,0,LIBERA_NOT_READY,0}; }
    const auto saved=frames[1]; frames[1]=frames[0];
    require(libera_effect_world_advance(world,frames.data(),3)==LIBERA_INVALID_ARGUMENT,"ABI duplicate frame was not rejected.");
    frames[1]=saved;
    frames[2].reserved=1;
    require(libera_effect_world_advance(world,frames.data(),3)==LIBERA_INVALID_ARGUMENT,"ABI accepted reserved frame flags.");
    frames[2].reserved=0;
    for (auto step=0;step<30;++step) {
        for (auto& frame:frames) { frame.time=step/60.0; frame.delta=step==0 ? 0 : 1.0/60; }
        check(libera_effect_world_advance(world,frames.data(),3));
        for (const auto& frame:frames) { check(frame.result); }
    }
    LiberaSpawnableHostHandle extra=123;
    require(libera_spawnable_host_pool_acquire(pool,&extra)==LIBERA_INSUFFICIENT_WORK && extra==0,"Full ABI pool grew.");
    require(libera_spawnable_host_pool_release(pool)==LIBERA_BUSY,"Pool freed checked-out hosts.");
    for (auto handle:held) check(libera_spawnable_host_release(handle));
    auto wrongOwner=LiberaResult{LIBERA_OK};
    std::thread other([&] { LiberaSpawnableHostHandle value=123; wrongOwner=libera_spawnable_host_pool_acquire(pool,&value); }); other.join();
    require(wrongOwner==LIBERA_BUSY,"ABI pool ignored the owner thread.");
    LiberaSpawnableHostHandle stale=0;
    auto oldGeneration = std::uint64_t{};
    const auto rootScope = std::array<std::uint8_t, 16>{};
    auto largeSnapshotChecked = false;
    for (auto playback=0;playback<8;++playback) {
        LiberaSpawnableHostHandle host=0,reference=0;
        check(libera_spawnable_host_pool_acquire(pool,&host));
        require(host!=stale,"Recycled ABI host reused a stale handle.");
        if (stale) require(libera_spawnable_host_advance(stale,0,0)==LIBERA_INVALID_HANDLE,"Old ABI handle revived.");
        auto generation = std::uint64_t{};
        check(libera_spawnable_debug_generation(host, &generation));
        if (oldGeneration)
        {
            auto written = std::uint32_t{99};
            auto nodes = std::array<LiberaCpuTopologyNode, 8>{};
            nodes[0].particle = 999;
            alignas(8) auto scratch = std::array<std::byte, 8 * sizeof(LiberaCpuTopologyNode)>{};
            scratch.fill(std::byte{0xa5});
            const auto beforeScratch = scratch;
            require(generation != oldGeneration &&
                libera_spawnable_host_cpu_topology_snapshot(host, oldGeneration, rootScope.data(), 0, id.data(),
                    nodes.data(), nodes.size(), scratch.data(), sizeof(scratch), &written) == LIBERA_INVALID_HANDLE &&
                written == 0 && nodes[0].particle == 999 && scratch == beforeScratch,
                "A previous pool lifetime's topology generation was accepted or touched scratch.");
        }
        check(libera_spawnable_host_create(bytes.data(),bytes.size(),32,4*1024*1024,128,10000,&reference));
        if (playback%2==0) {
            const double position[]={1,2,3};
            require(libera_spawnable_host_set_game_property(host,"position",position,3)==
                libera_spawnable_host_set_game_property(reference,"position",position,3),"Pooled ABI property setup changed.");
        }
        for (auto frame=0;frame<60;++frame) {
            const auto time=frame/60.0, delta=frame==0 ? 0.0 : 1.0/60;
            const auto actual=libera_spawnable_host_advance(host,time,delta), expected=libera_spawnable_host_advance(reference,time,delta);
            require(actual==expected,"Pooled ABI changed execution status."); if (actual!=LIBERA_OK) break;
            std::uint32_t a=0,b=0;
            check(libera_spawnable_host_cpu_particle_count(host,id.data(),&a));
            check(libera_spawnable_host_cpu_particle_count(reference,id.data(),&b));
            require(a==b,"Pooled ABI changed particle count.");
            if (a > 256 && !largeSnapshotChecked)
            {
                require(a <= std::numeric_limits<std::size_t>::max() / sizeof(LiberaCpuTopologyNode),
                    "Large topology test size overflow.");
                auto nodes = std::vector<LiberaCpuTopologyNode>(a);
                auto bytesNeeded = static_cast<std::size_t>(a) * sizeof(LiberaCpuTopologyNode);
                auto scratch = std::unique_ptr<void, decltype(&std::free)>{std::malloc(bytesNeeded), &std::free};
                require(scratch != nullptr, "Could not allocate topology test scratch.");
                auto written = std::uint32_t{};
                check(libera_spawnable_host_cpu_topology_snapshot(host, generation, rootScope.data(), 0, id.data(),
                    nodes.data(), a, scratch.get(), bytesNeeded, &written));
                require(written == a, "Large topology snapshot was truncated.");
                for (auto index = std::size_t{1}; index < nodes.size(); ++index)
                {
                    require(nodes[index - 1].particle < nodes[index].particle,
                        "Large topology snapshot was not sorted.");
                }
                largeSnapshotChecked = true;
            }
            for (auto i=0u;i<a;++i) {
                LiberaCpuParticleSnapshot left{},right{};
                check(libera_spawnable_host_cpu_particle_at(host,id.data(),i,&left));
                check(libera_spawnable_host_cpu_particle_at(reference,id.data(),i,&right));
                require(std::memcmp(&left,&right,sizeof(left))==0,"Pooled ABI changed particle state.");
            }
        }
        if (playback%2==0) check(libera_spawnable_host_force_terminate(host,0,nullptr,0));
        check(libera_spawnable_host_release(host)); check(libera_spawnable_host_release(reference)); stale=host;
        oldGeneration = generation;
        require(libera_spawnable_host_release(host)==LIBERA_INVALID_HANDLE,"ABI double return succeeded.");
    }
    check(libera_spawnable_host_pool_stats(pool,&stats)); require(stats.available==3 && stats.active==0,"ABI pool leaked a slot.");
    check(libera_spawnable_host_pool_release(pool));
    require(libera_effect_world_advance(world,frames.data(),3)==LIBERA_INVALID_HANDLE,"ABI reused stale frame handles.");
    check(libera_effect_world_release(world));
    require(libera_effect_world_release(world)==LIBERA_INVALID_HANDLE,"ABI double world release succeeded.");
    require(libera_spawnable_host_pool_release(pool)==LIBERA_INVALID_HANDLE,"ABI pool double release succeeded.");
}
}
int main(int argc,char** argv) {
    try {
        const auto root = std::array<std::uint8_t, 16>{};
        const auto system = std::array<std::uint8_t, 16>{1};
        auto topologyWritten = std::uint32_t{99};
        if (libera_spawnable_host_cpu_topology_snapshot(0, 1, root.data(), 0, system.data(),
                nullptr, 0, nullptr, 0, &topologyWritten) != LIBERA_INVALID_HANDLE || topologyWritten != 0)
        {
            throw std::runtime_error("Invalid topology host retained its output count.");
        }
        topologyWritten = 99;
        if (libera_spawnable_host_cpu_topology_snapshot(0, 1, root.data(), 1, system.data(),
                nullptr, 0, nullptr, 0, &topologyWritten) != LIBERA_INVALID_ARGUMENT || topologyWritten != 0)
        {
            throw std::runtime_error("Invalid topology scope was accepted.");
        }
        if (libera_spawnable_host_cpu_topology_snapshot(0, 1, root.data(), 0, system.data(),
                nullptr, 0, nullptr, 0, nullptr) != LIBERA_INVALID_ARGUMENT)
        {
            throw std::runtime_error("Null topology count was accepted.");
        }
        std::uint32_t flags = 123;
        if (libera_spawnable_host_execution_capabilities(0, &flags) != LIBERA_INVALID_HANDLE || flags != 0)
            throw std::runtime_error("Invalid capabilities handle retained flags.");
        if (libera_spawnable_host_execution_capabilities(0, nullptr) != LIBERA_INVALID_ARGUMENT)
            throw std::runtime_error("Null capabilities output was accepted.");
        LiberaSpawnableHostPoolHandle pool=123;
        if (libera_spawnable_host_pool_create(nullptr,0,nullptr,&pool)!=LIBERA_INVALID_ARGUMENT || pool!=0)
            throw std::runtime_error("Invalid pool input did not clear its output.");
        LiberaSpawnableHostHandle host=123;
        if (libera_spawnable_host_pool_acquire(0,&host)!=LIBERA_INVALID_HANDLE || host!=0)
            throw std::runtime_error("Invalid pool handle did not clear its output.");
        for (auto index=1;index<argc;++index) liberafx::interop_pool_tests::fixture(argv[index]);
        std::cout<<"Pool C ABI capacity, owner thread, stale handles and fresh/reused snapshots agree.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; }
}
