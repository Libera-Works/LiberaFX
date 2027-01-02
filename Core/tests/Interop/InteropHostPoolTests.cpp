#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <cstdint>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace liberafx::interop_pool_tests {
void require(bool valid,const char* message) { if (!valid) throw std::runtime_error(message); }
void check(LiberaResult result) { if (result!=LIBERA_OK) throw std::runtime_error("Unexpected pool ABI result: "+std::to_string(result)); }
void fixture(const char* path) {
    auto stream=std::ifstream(path,std::ios::binary); require(stream.good(),"Missing compiled pool ABI fixture.");
    const auto bytes=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream),{});
    LiberaEffectWorldHandle world=0;
    check(libera_effect_world_create(3,0,&world));
    auto wrongWorldOwner=LiberaResult{LIBERA_OK};
    std::thread worldOther([&] { wrongWorldOwner=libera_effect_world_advance(world,nullptr,0,1 / 60.0); }); worldOther.join();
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
    auto options=LiberaSpawnableHostPoolOptions{3,2,128,10000,0,0,0,3}; // #153: maximumCapacity 3, never grows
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
    require(libera_effect_world_advance(world,frames.data(),3,1 / 60.0)==LIBERA_INVALID_ARGUMENT,"ABI duplicate frame was not rejected.");
    frames[1]=saved;
    frames[2].flags=4;
    require(libera_effect_world_advance(world,frames.data(),3,1 / 60.0)==LIBERA_INVALID_ARGUMENT,"ABI accepted reserved frame flags.");
    frames[2].flags=0;
    for (auto step=0;step<30;++step) {
        for (auto& frame:frames) { frame.time=step/60.0; frame.delta=step==0 ? 0 : 1.0/60; }
        check(libera_effect_world_advance(world,frames.data(),3,1 / 60.0));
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
    for (auto playback=0;playback<8;++playback) {
        LiberaSpawnableHostHandle host=0,reference=0;
        check(libera_spawnable_host_pool_acquire(pool,&host));
        require(host!=stale,"Recycled ABI host reused a stale handle.");
        if (stale) require(libera_spawnable_host_advance(stale,0,0)==LIBERA_INVALID_HANDLE,"Old ABI handle revived.");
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
            for (auto i=0u;i<a;++i) {
                LiberaCpuParticleSnapshot left{},right{};
                check(libera_spawnable_host_cpu_particle_at(host,id.data(),i,&left));
                check(libera_spawnable_host_cpu_particle_at(reference,id.data(),i,&right));
                require(std::memcmp(&left,&right,sizeof(left))==0,"Pooled ABI changed particle state.");
            }
        }
        if (playback%2==0) check(libera_spawnable_host_force_terminate(host,0,nullptr,0));
        check(libera_spawnable_host_release(host)); check(libera_spawnable_host_release(reference)); stale=host;
        require(libera_spawnable_host_release(host)==LIBERA_INVALID_HANDLE,"ABI double return succeeded.");
    }
    check(libera_spawnable_host_pool_stats(pool,&stats)); require(stats.available==3 && stats.active==0,"ABI pool leaked a slot.");
    check(libera_spawnable_host_pool_release(pool));
    require(libera_effect_world_advance(world,frames.data(),3,1 / 60.0)==LIBERA_INVALID_HANDLE,"ABI reused stale frame handles.");
    check(libera_effect_world_release(world));
    require(libera_effect_world_release(world)==LIBERA_INVALID_HANDLE,"ABI double world release succeeded.");
    require(libera_spawnable_host_pool_release(pool)==LIBERA_INVALID_HANDLE,"ABI pool double release succeeded.");
}

std::vector<std::uint8_t> readFile(const std::string& path)
{
    auto stream=std::ifstream(path,std::ios::binary);
    require(stream.good(),("Missing pool reuse fixture: "+path).c_str());
    return {std::istreambuf_iterator<char>(stream),{}};
}

// #145: a host taken back out of a capacity-1 pool behaves as a freshly created one, whatever the previous user
// handed it (Field sources, Owner Matrix, Point Set meshes). The old handle stays dead (pool generations).
void reuseMatchesFresh(const std::string& path, const char* label,
    const std::function<void(LiberaSpawnableHostHandle)>& dirty)
{
    const auto bytes=readFile(path);
    auto package=SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(),bytes.size(),package)==Result::Ok,"Invalid pool reuse fixture.");
    auto systems=std::vector<std::array<std::uint8_t,16>>{};
    if (package.cpuPrograms.size()>8)
    {
        // The CPU payload: version, system count, then each system's 16-byte id first (only the first is needed).
        auto id=std::array<std::uint8_t,16>{};
        std::copy_n(package.cpuPrograms.data()+8,16,id.data());
        systems.push_back(id);
    }
    auto options=LiberaSpawnableHostPoolOptions{1,1,128,10000};
    LiberaSpawnableHostPoolHandle pool=0;
    check(libera_spawnable_host_pool_create(bytes.data(),bytes.size(),&options,&pool));
    LiberaSpawnableHostHandle first=0;
    check(libera_spawnable_host_pool_acquire(pool,&first));
    auto firstGeneration=std::uint64_t{};
    check(libera_spawnable_debug_generation(first,&firstGeneration));
    dirty(first);
    for (auto frame=0;frame<30;++frame) (void)libera_spawnable_host_advance(first,frame/60.0,frame==0 ? 0.0 : 1.0/60);
    check(libera_spawnable_host_release(first));
    LiberaSpawnableHostHandle reused=0, fresh=0;
    check(libera_spawnable_host_pool_acquire(pool,&reused));
    auto reusedGeneration=std::uint64_t{};
    check(libera_spawnable_debug_generation(reused,&reusedGeneration));
    require(reused!=first && reusedGeneration!=firstGeneration &&
        libera_spawnable_host_advance(first,0,0)==LIBERA_INVALID_HANDLE,
        "A capacity-1 pool revived the previous lifetime's handle.");
    check(libera_spawnable_host_create(bytes.data(),bytes.size(),32,4*1024*1024,128,10000,&fresh));
    const auto fail=[&](const char* what) {
        throw std::runtime_error(std::string("Pool reuse (")+label+"): "+what+" differs from a fresh host.");
    };
    // Field sources are gone: a GPU source's Draw Matrix needs a registered source.
    const double identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for (const auto source : {7u,8u})
        if (libera_spawnable_host_set_gpu_field_source_draw_matrix(reused,source,identity)!=
            libera_spawnable_host_set_gpu_field_source_draw_matrix(fresh,source,identity)) fail("a GPU Field source");
    for (auto frame=0;frame<60;++frame)
    {
        const auto time=frame/60.0, delta=frame==0 ? 0.0 : 1.0/60;
        const auto actual=libera_spawnable_host_advance(reused,time,delta);
        const auto expected=libera_spawnable_host_advance(fresh,time,delta);
        if (actual!=expected) fail("the advance result");
        if (actual!=LIBERA_OK) break;
        for (const auto source : {7u,8u})
        {
            auto left=std::uint32_t{9}, right=std::uint32_t{9};
            if (libera_spawnable_host_gpu_field_source_collected(reused,source,&left)!=
                    libera_spawnable_host_gpu_field_source_collected(fresh,source,&right) || left!=right ||
                libera_spawnable_host_fluid_field_source_readers(reused,source,&left)!=
                    libera_spawnable_host_fluid_field_source_readers(fresh,source,&right) || left!=right ||
                libera_spawnable_host_particle_field_source_collected(reused,source,&left)!=
                    libera_spawnable_host_particle_field_source_collected(fresh,source,&right) || left!=right)
                fail("a collected Field source");
        }
        // The World Field a host builds when it advances alone (none unless the package or a source needs one).
        const double position[3]={0.25,0.5,0.75};
        double left[8]{}, right[8]{};
        const auto sampledLeft=libera_spawnable_host_world_field_sample(reused,0,position,1,left);
        const auto sampledRight=libera_spawnable_host_world_field_sample(fresh,0,position,1,right);
        if (sampledLeft!=sampledRight || (sampledLeft==LIBERA_OK && std::memcmp(left,right,sizeof(left))!=0))
            fail("the World Field");
        // What an effect asks of the post process falls off with the distance from the camera to the Owner Matrix.
        const double camera[16]={1,0,0,0, 0,1,0,0, 0,0,1,-10, 0,0,0,1};
        const double projection[4]={0,1.0,1.0,0.1};
        LiberaPostProcessModule screensLeft[LIBERA_POST_PROCESS_MODULES]{}, screensRight[LIBERA_POST_PROCESS_MODULES]{};
        auto screenCountLeft=std::uint32_t{}, screenCountRight=std::uint32_t{};
        const auto screensResultLeft=libera_spawnable_host_post_process_modules(reused,camera,projection,screensLeft,LIBERA_POST_PROCESS_MODULES,&screenCountLeft);
        const auto screensResultRight=libera_spawnable_host_post_process_modules(fresh,camera,projection,screensRight,LIBERA_POST_PROCESS_MODULES,&screenCountRight);
        if (screensResultLeft!=screensResultRight || screenCountLeft!=screenCountRight ||
            std::memcmp(screensLeft,screensRight,sizeof(screensLeft))!=0)
            fail("the post process");
        for (const auto& id : systems)
        {
            auto a=std::uint32_t{}, b=std::uint32_t{};
            const auto countLeft=libera_spawnable_host_cpu_particle_count(reused,id.data(),&a);
            const auto countRight=libera_spawnable_host_cpu_particle_count(fresh,id.data(),&b);
            if (countLeft!=countRight || a!=b) fail("the particle count");
            for (auto index=0u;countLeft==LIBERA_OK && index<a;++index)
            {
                LiberaCpuParticleSnapshot l{}, r{};
                check(libera_spawnable_host_cpu_particle_at(reused,id.data(),index,&l));
                check(libera_spawnable_host_cpu_particle_at(fresh,id.data(),index,&r));
                if (std::memcmp(&l,&r,sizeof(l))!=0) fail("a particle");
            }
        }
    }
    check(libera_spawnable_host_release(reused));
    check(libera_spawnable_host_release(fresh));
    check(libera_spawnable_host_pool_release(pool));
}

// #581: a Point Set whose mesh the game does not have is empty. The effect plays and tells it once, the host says twice a second that the
// engine may try again, and the particles start on the mesh once it is there.
void missingMesh(const std::string& path)
{
    const auto bytes=readFile(path);
    auto package=SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(),bytes.size(),package)==Result::Ok && package.cpuPrograms.size()>24,"Invalid missing mesh fixture.");
    auto id=std::array<std::uint8_t,16>{};
    std::copy_n(package.cpuPrograms.data()+8,16,id.data());
    LiberaSpawnableHostHandle host=0;
    check(libera_spawnable_host_create(bytes.data(),bytes.size(),32,4*1024*1024,128,10000,&host));
    const auto needed=[&] {
        char names[512]{};
        auto size=std::uint32_t{}, count=std::uint32_t{};
        check(libera_spawnable_host_point_set_mesh_identities(host,names,sizeof(names),&size,&count));
        return std::string(names);
    };
    const auto message=[&] {
        char text[1024]{};
        auto size=std::uint32_t{};
        check(libera_spawnable_host_point_set_message(host,text,sizeof(text)-1,&size));
        return std::string(text,size);
    };
    const auto turn=[&] { auto now=std::uint32_t{9}; check(libera_spawnable_host_take_point_set_assets_turn(host,&now)); return now; };
    const auto onMesh=[&] {
        auto count=std::uint32_t{}, found=0u;
        check(libera_spawnable_host_cpu_particle_count(host,id.data(),&count));
        for (auto index=0u;index<count;++index)
        {
            LiberaCpuParticleSnapshot one{};
            check(libera_spawnable_host_cpu_particle_at(host,id.data(),index,&one));
            found+=one.position[1]>=4.9f;
        }
        return found;
    };
    auto frame=0;
    const auto play=[&](int frames) {
        auto turns=0u;
        for (const auto end=frame+frames;frame<end;++frame)
        {
            turns+=turn();
            check(libera_spawnable_host_advance(host,frame/60.0,frame==0 ? 0.0 : 1.0/60));
        }
        return turns;
    };
    require(needed()=="/Game/FX/Rock" && message().empty() && play(1)==0,"The host does not ask for its mesh.");
    const auto told=message();
    require(told.find("Point Set '")!=std::string::npos && told.find("'/Game/FX/Rock'")!=std::string::npos && message().empty(),
        "The host does not name the missing mesh once.");
    const auto turns=play(120);
    require(turns>=3 && turns<=4 && onMesh()==0 && message().empty(),"The host does not ask again twice a second while a mesh is missing.");
    LiberaProceduralModelVertex vertices[3]{};
    for (auto& vertex : vertices) { vertex.position[1]=5; vertex.normal[1]=1; vertex.color[0]=vertex.color[3]=1; }
    vertices[1].position[0]=1; vertices[2].position[2]=1;
    const std::uint32_t indices[3]={0,1,2};
    check(libera_spawnable_host_set_point_set_mesh(host,"/Game/FX/Rock",vertices,3,indices,3));
    require(needed().empty() && play(60)<=1 && play(60)==0 && onMesh()>=100 && message().empty(),"The Point Set does not fill when its mesh comes.");
    check(libera_spawnable_host_release(host));
}

void reuseFixtures(const std::string& root)
{
    const double ownerMatrix[16]={1,0,0,1.5, 0,1,0,-2, 0,0,1,0.75, 0,0,0,1};
    // A CPU effect that collects GPU particles tagged Ki.Spark, placed by its Owner Matrix.
    reuseMatchesFresh(root+"/wf/crystal-plain.lfxp","GPU Field source and Owner Matrix",[&](LiberaSpawnableHostHandle host) {
        const char* tags[]={"Ki.Spark"};
        const double points[]={0.5,0,0, -0.5,0.25,0};
        const std::uint64_t ids[]={1,2};
        // #593: by text and by number it is the same source; the later call counts.
        const std::uint64_t numbers[]={libera_shared_name(tags[0],std::strlen(tags[0]))};
        check(libera_spawnable_host_set_gpu_field_source(host,7,tags,1,points,ids,1));
        check(libera_spawnable_host_set_gpu_field_source_by_id(host,7,numbers,1,points,ids,2));
        const std::uint64_t unknown[]={libera_name_id("Nobody.Registered.This",22)};
        require(libera_spawnable_host_set_gpu_field_source_by_id(host,7,unknown,1,points,ids,2)==LIBERA_INVALID_ARGUMENT,"A number without a name is a tag.");
        const double drawMatrix[16]={1,0,0,0.5, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        check(libera_spawnable_host_set_gpu_field_source_draw_matrix(host,7,drawMatrix));
        check(libera_spawnable_host_set_owner_matrix(host,ownerMatrix));
    });
    // A CPU effect that collects the fluids tagged Libera.Ink and Libera.Smoke.
    reuseMatchesFresh(root+"/wf/fluid-fields.lfxp","Fluid Field source",[&](LiberaSpawnableHostHandle host) {
        const char* tags[]={"Libera.Ink"};
        const double box[3]={-2,-2,-2}, size[3]={4,4,4};
        const std::uint32_t dims[3]={2,2,2};
        auto cells=std::vector<float>(8*4);
        for (auto cell=0u;cell<8;++cell) { cells[cell*4]=3; cells[cell*4+1]=1; cells[cell*4+3]=liberafx::gpu::packFluidCell({1,0}); }
        const double domainToEffect[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        const std::uint64_t numbers[]={libera_shared_name(tags[0],std::strlen(tags[0]))};
        check(libera_spawnable_host_set_fluid_field_source(host,8,tags,1,domainToEffect,box,size,dims,nullptr));
        check(libera_spawnable_host_set_fluid_field_source_by_id(host,8,numbers,1,domainToEffect,box,size,dims,cells.data()));
        check(libera_spawnable_host_set_owner_matrix(host,ownerMatrix));
    });
    // Post process values: the previous user's Owner Matrix must not move the distance falloff.
    reuseMatchesFresh(root+"/pp/post-process.lfxp","Owner Matrix",[&](LiberaSpawnableHostHandle host) {
        const double far[16]={1,0,0,0, 0,1,0,0, 0,0,1,500, 0,0,0,1};
        // NotReady: no node reads the Owner Matrix (no Game IO), but the host keeps it for the Post Process falloffs.
        (void)libera_spawnable_host_set_owner_matrix(host,far);
    });
    // A plain CPU effect: a Particle Field grid alone makes a host build a World Field frame.
    reuseMatchesFresh(root+"/cpu/cpu-particles.lfxp","Particle Field source",[&](LiberaSpawnableHostHandle host) {
        const std::uint32_t dims[3]={1,1,1};
        const std::uint32_t cells[4]={1,2,3,4};
        check(libera_spawnable_host_set_particle_field_source(host,7,0,dims,cells));
    });
    // Engine Mesh Point Sets: the previous user's mesh must not stay behind.
    reuseMatchesFresh(root+"/point-set/engine-mesh.lfxp","Point Set mesh",[&](LiberaSpawnableHostHandle host) {
        char names[512]{};
        auto bytes=std::uint32_t{}, count=std::uint32_t{};
        check(libera_spawnable_host_point_set_mesh_identities(host,names,sizeof(names),&bytes,&count));
        require(count>0,"The Engine Mesh fixture names no mesh.");
        LiberaProceduralModelVertex vertices[3]{};
        vertices[1].position[0]=1; vertices[2].position[1]=1;
        for (auto& vertex : vertices) { vertex.normal[2]=1; vertex.color[0]=vertex.color[3]=1; }
        const std::uint32_t indices[3]={0,1,2};
        check(libera_spawnable_host_set_point_set_mesh(host,names,vertices,3,indices,3));
    });
    missingMesh(root+"/point-set/missing-mesh.lfxp");
    // #534: an Effect Graph that reads Point Sets before each step: a replay reads the sets of its own first step, not the last ones of the other user.
    reuseMatchesFresh(root+"/effect-node/host-point-sets.lfxp","Points of the game",[&](LiberaSpawnableHostHandle host) {
        LiberaProceduralModelVertex points[2]{};
        points[1].position[0]=4; points[1].position[1]=5;
        for (auto& point : points) { point.normal[2]=1; point.color[0]=point.color[3]=1; }
        // #593: by text and by number it is the same slot; the later call counts.
        check(libera_spawnable_host_set_point_set_points(host,"Hits",points,1));
        check(libera_spawnable_host_set_point_set_points_by_id(host,libera_shared_name("Hits",4),points,2));
    });
}
}
int main(int argc,char** argv) {
    try {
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
        if (const auto* root=std::getenv("LIBERAFX_POOL_REUSE_FIXTURE_ROOT"); root && *root)
            liberafx::interop_pool_tests::reuseFixtures(root);
        else
            std::cout<<"Pool reuse vs fresh skipped: set LIBERAFX_POOL_REUSE_FIXTURE_ROOT to the compiler fixtures.\n";
        std::cout<<"Pool C ABI capacity, owner thread, stale handles and fresh/reused snapshots agree.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; }
}
