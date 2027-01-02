#include "../TestThreads.h"
#include "../Vm/ProgramFixture.h"
#include "../../Source/Fields/LbWorldField.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Fields/LbFluidGridPool.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <new>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace allocation_check {
std::atomic<bool> enabled{false};
std::atomic<std::size_t> count{0};
void note() noexcept { if (enabled.load(std::memory_order_relaxed)) count.fetch_add(1,std::memory_order_relaxed); }
}
void* operator new(std::size_t bytes) {
    allocation_check::note(); if (auto* pointer=std::malloc(bytes ? bytes : 1)) return pointer;
    throw std::bad_alloc{};
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer,std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer,std::size_t) noexcept { std::free(pointer); }
void* operator new(std::size_t bytes,std::align_val_t alignment) {
    allocation_check::note();
#ifdef _WIN32
    auto* pointer=_aligned_malloc(bytes ? bytes : 1,static_cast<std::size_t>(alignment));
#else
    auto* pointer=static_cast<void*>(nullptr);
    if (posix_memalign(&pointer,static_cast<std::size_t>(alignment),bytes ? bytes : 1)!=0) pointer=nullptr;
#endif
    if (pointer) return pointer; throw std::bad_alloc{};
}
void* operator new[](std::size_t bytes,std::align_val_t alignment) { return ::operator new(bytes,alignment); }
void operator delete(void* pointer,std::align_val_t) noexcept {
#ifdef _WIN32
    _aligned_free(pointer);
#else
    std::free(pointer);
#endif
}
void operator delete[](void* pointer,std::align_val_t alignment) noexcept { ::operator delete(pointer,alignment); }
void operator delete(void* pointer,std::size_t,std::align_val_t alignment) noexcept { ::operator delete(pointer,alignment); }
void operator delete[](void* pointer,std::size_t,std::align_val_t alignment) noexcept { ::operator delete(pointer,alignment); }

namespace liberafx::pool_tests {
void require(bool valid,const char* message) { if (!valid) throw std::runtime_error(message); }
void check(Result result,const char* where="native") { if (result!=Result::Ok) throw std::runtime_error(std::string(where)+": "+std::to_string(static_cast<int>(result))); }
// Samples carry an Owner Matrix port (#92), so a fixture can have Game I/O without "position" or "trigger".
template<class Package> bool hasPort(const Package& package,const char* name) { for (const auto& port:package.gameIoPorts) if (std::string(port.name)==name) return true; return false; }
SpawnablePackage load(const char* path) {
    auto stream=std::ifstream(path,std::ios::binary); require(stream.good(),"Missing CPU pool fixture.");
    const auto bytes=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream),{});
    auto package=SpawnablePackage{}; check(loadSpawnablePackage(bytes.data(),bytes.size(),package)); return package;
}
SpawnablePackage basic() {
    auto package=SpawnablePackage{};
    package.parentBytecode=std::vector<std::uint8_t>{'L','F','X','B',2,0,1,0,0,0,0,0,96,0,0,0};
    package.parentBytecode[8]=1;
    package.parentBytecode.resize(16+96);
    package.parentBytecode[16+15]=1; package.parentBytecode[16+16]=1; package.parentBytecode[16+17]=1;
    std::fill_n(package.parentBytecode.data()+16+24,8,0xff);
    package.parentBytecode = runtime_test_fixture::promoteSimpleProgram(package.parentBytecode);
    return package;
}
void instanceCleanup() {
    struct Counts { unsigned initialized=0,cleaned=0; Instance* instance=nullptr; bool busy=false; } counts;
    auto descriptor=CustomNodeDescriptor{};
    descriptor.typeId[15]=0xf1; descriptor.abiVersion=1; descriptor.outputCount=1; descriptor.outputTypes[0]=1;
    descriptor.stateBytes=8; descriptor.context=&counts;
    descriptor.initialize=[](void* state,std::size_t,void* context) noexcept -> Result {
        ++static_cast<Counts*>(context)->initialized; *static_cast<double*>(state)=7; return Result::Ok;
    };
    descriptor.cleanup=[](void*,std::size_t,void* context) noexcept { ++static_cast<Counts*>(context)->cleaned; };
    descriptor.function=[](CustomNodeInvocation& call) noexcept -> Result {
        auto& value=*static_cast<Counts*>(call.context);
        value.busy=value.instance->deinitialize()==Result::Busy;
        call.outputs[0]=*static_cast<double*>(call.state); return value.busy ? Result::Ok : Result::InvalidArgument;
    };
    auto bytes=std::vector<std::uint8_t>(16+256);
    std::copy_n("LFXB",4,bytes.data()); bytes[4]=3; bytes[6]=1; bytes[8]=1; bytes[13]=1;
    auto* record=bytes.data()+16; record[15]=1; record[16]=40; record[17]=1;
    std::copy_n(descriptor.typeId,16,record+24); record[40]=1;
    for (auto slot=0u;slot<4;++slot) { std::fill_n(record+48+slot*8,4,0xff); std::fill_n(record+208+slot*4,4,0xff); }
    bytes = runtime_test_fixture::promoteSimpleProgram(bytes);
    record = bytes.data() + runtime_test_fixture::blockPayloadOffset(bytes, "NODE");
    auto binding=CustomNodeBinding{}; auto program=Program{};
    check(Program::load(bytes.data(),bytes.size(),&descriptor,1,&binding,1,program));
    alignas(16) std::array<double,128> work{}; auto instance=Instance{}; counts.instance=&instance;
    check(instance.initialize(program,work.data(),work.size()));
    auto handle=ValueHandle{}; check(instance.bindValue(record,handle));
    check(instance.updateAsync(0,[](void*,Job run,void* context) noexcept { run(context); return true; },nullptr));
    check(instance.result()); require(counts.busy,"Deinitialization mutated a running Instance.");
    check(instance.deinitialize()); check(instance.deinitialize());
    require(counts.initialized==1 && counts.cleaned==1,"Deinitialization repeated or skipped cleanup.");
    check(instance.initialize(program,work.data(),work.size()));
    double value[4]{}; require(instance.value(handle,value)==Result::InvalidHandle,"Deinitialization revived an old value handle.");
    check(instance.deinitialize()); require(counts.initialized==2 && counts.cleaned==2,"Reinitialized state did not clean up exactly once.");
}
struct Reentrant final { SpawnableHostPool* pool; SpawnableHostLease lease; bool observed=false; };
Result beforeNode(void* context,const DebugNodeVisit&) noexcept {
    auto& state=*static_cast<Reentrant*>(context);
    state.observed=state.pool->release(state.lease)==Result::Busy;
    return state.observed ? Result::Ok : Result::InvalidArgument;
}
void contracts() {
    auto pool=std::unique_ptr<SpawnableHostPool>{}, other=std::unique_ptr<SpawnableHostPool>{};
    auto options=SpawnableHostPoolOptions{}; options.capacity=2; options.maximumCapacity=2; // #153: never grows
    check(SpawnableHostPool::create(basic(),options,pool));
    check(SpawnableHostPool::create(basic(),options,other));
    auto a=SpawnableHostLease{}, b=SpawnableHostLease{}, c=SpawnableHostLease{}, foreign=SpawnableHostLease{};
    SpawnableHost *first=nullptr,*second=nullptr,*unused=nullptr,*foreignHost=nullptr;
    check(pool->acquire(a,first)); check(pool->acquire(b,second)); check(other->acquire(foreign,foreignHost));
    require(first!=second,"Checked-out slots alias.");
    require(pool->release(foreign)==Result::InvalidHandle,"A foreign lease released a local instance.");
    const auto before=allocation_check::count.load(); allocation_check::enabled=true;
    const auto full=pool->acquire(c,unused); allocation_check::enabled=false;
    require(full==Result::InsufficientWork && !unused && !c.generation,"A full pool grew or returned a host.");
    require(allocation_check::count.load()==before,"Exhaustion allocated memory.");
    auto crossThread=Result::Ok;
    std::thread wrongOwner([&] { crossThread=pool->lookup(a,unused); }); wrongOwner.join();
    require(crossThread==Result::Busy,"Pool calls ignored the owner thread.");
    const auto oldDebug=first->debugGeneration();
    auto reentrant=Reentrant{pool.get(),a};
    auto target=SpawnableDebugTarget{}; check(first->debugTarget({},target));
    check(first->setDebugHooks(target,{&reentrant,beforeNode}));
    check(first->setTimeScale(.25)); check(first->advance(0,0));
    require(reentrant.observed,"Reentrant pool release did not preserve the active lease."); check(first->advance(1,1));
    check(pool->release(a));
    require(pool->lookup(a,unused)==Result::InvalidHandle && !unused,"Released lease is still valid.");
    require(pool->release(a)==Result::InvalidHandle,"Double release succeeded.");
    check(pool->acquire(c,unused));
    require(unused==first && c.generation!=a.generation && unused->debugGeneration()!=oldDebug,"Reuse did not invalidate old identities.");
    require(unused->setDebugHooks(target,{})==Result::InvalidHandle,"An old debug target accessed a new lease.");
    require(unused->timeSnapshot().timeScale==1 && unused->timeSnapshot().realTime==0,"Reuse leaked clocks/time scale.");
    check(pool->release(c)); check(pool->release(b)); check(other->release(foreign));
    require(pool->stats().available==2 && pool->stats().active==0,"Pool accounting changed after reuse.");
    options.capacity=0; require(SpawnableHostPool::create(basic(),options,other)==Result::InvalidArgument,"Invalid capacity succeeded.");
    auto nested=basic(); nested.templates.emplace_back(); options.capacity=1;
    require(SpawnableHostPool::create(nested, options, other) != Result::Ok, "Malformed template was silently pooled.");
}
// #153: a pool grows in chunks while every host is in use, stops at maximumCapacity and its memory budget, and counts
// the refused acquires.
void growth() {
    auto options=SpawnableHostPoolOptions{}; options.capacity=2; options.growthChunk=2; options.maximumCapacity=6;
    auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),options,pool));
    require(pool->stats().capacity==2 && pool->stats().maximumCapacity==6 && pool->stats().bytesPerHost>0,
        "Pool did not start at its initial capacity.");
    std::array<SpawnableHostLease,7> leases{}; std::array<SpawnableHost*,7> hosts{};
    for (auto i=0u;i<6;++i) check(pool->acquire(leases[i],hosts[i]));
    for (auto i=0u;i<6;++i) for (auto j=i+1;j<6;++j) require(hosts[i]!=hosts[j],"A grown pool handed out one host twice.");
    require(pool->acquire(leases[6],hosts[6])==Result::InsufficientWork && !hosts[6],"Pool grew past its maximum.");
    auto stats=pool->stats();
    require(stats.capacity==6 && stats.active==6 && stats.growths>=2 && stats.exhausted==1 && !stats.preparing,
        "Growth statistics are wrong.");
    require(stats.reservedBytes>=6*stats.bytesPerHost/2,"Reserved bytes do not cover the prepared hosts.");
    for (auto i=0u;i<6;++i) check(pool->release(leases[i]));
    require(pool->stats().available==6 && pool->stats().active==0,"Grown pool lost hosts on return.");
    // The budget caps the initial reservation and growth: room for three hosts.
    auto budgeted=options; budgeted.capacity=2; budgeted.maximumCapacity=64;
    budgeted.memoryBudgetBytes=static_cast<std::size_t>(3*stats.bytesPerHost+stats.bytesPerHost/2);
    auto limited=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),budgeted,limited));
    for (auto i=0u;i<3;++i) check(limited->acquire(leases[i],hosts[i]));
    require(limited->acquire(leases[3],hosts[3])==Result::InsufficientWork,"Pool grew past its memory budget.");
    require(limited->stats().capacity==3 && limited->stats().exhausted==1,"Budget exhaustion was not counted.");
    for (auto i=0u;i<3;++i) check(limited->release(leases[i]));
    budgeted.memoryBudgetBytes=1;
    require(SpawnableHostPool::create(basic(),budgeted,limited)==Result::InsufficientWork,
        "A pool prepared a host its budget cannot hold.");
    // A shared budget spans pools: the second pool gets what the first left.
    auto shared=std::make_shared<SpawnableHostPoolBudget>();
    shared->limitBytes=3*stats.bytesPerHost+stats.bytesPerHost/2;
    auto first=options, second=options; first.capacity=2; first.maximumCapacity=2; first.sharedBudget=shared;
    second.capacity=4; second.maximumCapacity=4; second.sharedBudget=shared;
    auto a=std::unique_ptr<SpawnableHostPool>{}, b=std::unique_ptr<SpawnableHostPool>{};
    check(SpawnableHostPool::create(basic(),first,a)); check(SpawnableHostPool::create(basic(),second,b));
    require(b->stats().capacity==1,"A shared budget was not shared.");
    b.reset(); a.reset();
    require(shared->reservedBytes.load()==0,"Pools left bytes in a shared budget.");
    // reserve() prepares ahead on the owner thread.
    auto ahead=options; ahead.capacity=1; ahead.maximumCapacity=8;
    auto reserved=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),ahead,reserved));
    check(reserved->reserve(5)); require(reserved->stats().capacity==5,"reserve() did not prepare hosts.");
    require(reserved->reserve(9)==Result::InsufficientWork && reserved->stats().capacity==8,"reserve() passed the maximum.");
}
// What the last play was told or set must not reach the next one: a limit that was changed, and that a message was told. (A message
// that nobody read stays: it is of the same effect, and some are told only once.)
void leftovers() {
    auto options=SpawnableHostPoolOptions{}; options.capacity=1; options.maximumCapacity=1; options.host.valuedSignalFiringsPerFrame=7;
    auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),options,pool));
    auto lease=SpawnableHostLease{}; SpawnableHost* host=nullptr; auto text=std::string{};
    const auto fluid=gpu::FluidGridKey{gpu::FluidGridKind::Fluid2D,64,64,1};
    check(pool->acquire(lease,host));
    check(host->setValuedSignalFiringsPerFrame(3)); host->fluidLeftOut(fluid,1); require(host->nextPointSetMessage(text),"No message.");
    check(pool->release(lease)); check(pool->acquire(lease,host));
    require(host->valuedSignalFiringsPerFrame()==7,"A reused host kept the Signal limit of its last play.");
    host->fluidLeftOut(fluid,1);
    require(host->nextPointSetMessage(text),"A reused host did not tell that a fluid does not run.");
    host->fluidHeldBack(fluid); require(host->nextPointSetMessage(text),"No message of a fluid that waits.");
    check(pool->release(lease)); check(pool->acquire(lease,host));
    host->fluidHeldBack(fluid); require(host->nextPointSetMessage(text),"A reused host did not tell that a fluid waits.");
    check(pool->release(lease));
}
void compare(SpawnableHost& actual,SpawnableHost& expected,const std::array<std::uint8_t,16>& system) {
    std::size_t a=0,b=0; check(actual.cpuParticleCount(system.data(),a)); check(expected.cpuParticleCount(system.data(),b));
    require(a==b,"Recycled host changed particle count.");
    for (auto index=0u;index<a;++index) {
        auto left=CpuParticleSnapshot{},right=CpuParticleSnapshot{};
        auto lt=CpuParticleTiming{},rt=CpuParticleTiming{};
        check(actual.cpuParticleAt(system.data(),index,left)); check(expected.cpuParticleAt(system.data(),index,right));
        check(actual.cpuParticleTiming({},system.data(),index,lt)); check(expected.cpuParticleTiming({},system.data(),index,rt));
        require(std::memcmp(&left,&right,sizeof(left))==0 && lt.age==rt.age && lt.life==rt.life,"Recycled host differs from fresh state/timing.");
    }
    auto lg=NamedIoEvent{},rg=NamedIoEvent{};
    for (;;) { const auto l=actual.popGameIoEvent(lg),r=expected.popGameIoEvent(rg);
        require(l==r,"Recycled host changed named IO event count."); if (!l) break;
        require(lg.portIndex==rg.portIndex && lg.kind==rg.kind && lg.width==rg.width && lg.isColor==rg.isColor &&
            std::equal(std::begin(lg.values),std::end(lg.values),std::begin(rg.values)),"Recycled host changed named IO values/signals."); }
    auto lh=SpawnableHostEvent{},rh=SpawnableHostEvent{};
    for (;;) { const auto l=actual.popEvent(lh),r=expected.popEvent(rh);
        require(l==r,"Recycled host changed lifecycle event count."); if (!l) break;
        require(std::memcmp(&lh,&rh,sizeof(lh))==0,"Recycled host changed lifecycle event data."); }
}
void fixture(const char* path,bool batching) {
    const auto package=load(path); require(package.cpuPrograms.size()>24,"Expected a CPU fixture.");
    auto id=std::array<std::uint8_t,16>{}; std::copy_n(package.cpuPrograms.data()+8,16,id.data());
    auto options=SpawnableHostPoolOptions{}; options.capacity=4; options.maximumCapacity=4; options.host.cpuParticleBatching=batching;
    auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(package,options,pool),"pool create");
    std::array<SpawnableHostLease,4> preparedLeases{};
    std::array<SpawnableHost*,4> preparedHosts{};
    for (auto i=0u;i<preparedHosts.size();++i) check(pool->acquire(preparedLeases[i],preparedHosts[i]));
    for (auto i=0u;i<preparedHosts.size();++i) {
        auto reference=std::unique_ptr<SpawnableHost>{}; check(SpawnableHost::create(package,options.host,reference));
        if (hasPort(package,"position")) {
            const double position[]={static_cast<double>(i),2,3};
            check(preparedHosts[i]->setGameProperty("position",position,3)); check(reference->setGameProperty("position",position,3));
        }
        check(preparedHosts[i]->advance(0,0)); check(reference->advance(0,0));
        compare(*preparedHosts[i],*reference,id);
        if (!preparedHosts[i]->rootFinished())
        {
            auto count = std::size_t{};
            check(preparedHosts[i]->cpuParticleCount(id.data(), count));
            auto particles = std::vector<CpuParticleSnapshot>(count);
            auto written = std::size_t{};
            const auto beforeRead = allocation_check::count.load();
            allocation_check::enabled = true;
            const auto status = preparedHosts[i]->cpuParticleRead({}, id.data(), 0, particles.data(), nullptr,
                particles.size(), written);
            allocation_check::enabled = false;
            check(status, "particle read");
            require(written == count && allocation_check::count.load() == beforeRead,
                "A particle read allocated or changed its count.");
        }
    }
    for (const auto& lease:preparedLeases) check(pool->release(lease));
    for (auto playback=0;playback<8;++playback) {
        auto reference=std::unique_ptr<SpawnableHost>{}; check(SpawnableHost::create(package,options.host,reference),"reference create");
        auto lease=SpawnableHostLease{}; SpawnableHost* host=nullptr;
        const auto before=allocation_check::count.load(); allocation_check::enabled=true;
        const auto acquired=pool->acquire(lease,host); allocation_check::enabled=false; check(acquired);
        require(allocation_check::count.load()==before,"Acquire allocated memory.");
        if (playback%2==0) {
            check(host->setCoordinateBasis({{2,3,1},100})); check(reference->setCoordinateBasis({{2,3,1},100}));
            if (hasPort(package,"position")) {
                const double position[]={10,20,30};
                check(host->setGameProperty("position",position,3)); check(reference->setGameProperty("position",position,3));
            }
            if (!package.gameIoPorts.empty()) {
                const double matrix[]={1,0,0,10,0,1,0,20,0,0,1,30,0,0,0,1};
                check(host->setOwnerMatrix(matrix,16)); check(reference->setOwnerMatrix(matrix,16));
            }
        }
        auto time=0.0;
        auto failed=false;
        for (auto frame=0;frame<100;++frame) {
            if (frame==20 || frame==30) { const auto scale=frame==20 ? .25 : 1.0; check(host->setTimeScale(scale)); check(reference->setTimeScale(scale)); }
            const auto delta=frame==0 ? 0.0 : frame%7==0 ? .1 : 1.0/60; time+=delta;
            const auto actual=host->advance(time,delta), expected=reference->advance(time,delta);
            require(actual==expected,"Fresh/recycled hosts returned different errors.");
            if (actual!=Result::Ok) { failed=true; break; }
            if (frame==10 && hasPort(package,"trigger")) { check(host->fireGameSignal("trigger")); check(reference->fireGameSignal("trigger")); }
            compare(*host,*reference,id);
            for (const auto& port:package.gameIoPorts) if (port.kind==static_cast<std::uint8_t>(NamedIoKind::OwnerMatrix)) {
                require(port.runtimeNodeIds.has_value(),"Owner Matrix fixture lost runtime rows.");
                for (const auto& row:*port.runtimeNodeIds) {
                    double left[4]{},right[4]{}; std::uint8_t lw=0,rw=0;
                    check(host->rootValue(row.data(),left,lw)); check(reference->rootValue(row.data(),right,rw));
                    require(lw==rw && std::equal(std::begin(left),std::end(left),std::begin(right)),"Recycled Owner Matrix leaked prior inputs.");
                }
            }
        }
        if (!failed && playback%3==0) check(host->stop(),"stop");
        else if (!failed && playback%3==1) check(host->forceTerminate({}),"force terminate");
        const auto allocated=allocation_check::count.load(); allocation_check::enabled=true;
        const auto released=pool->release(lease); allocation_check::enabled=false; check(released,"pool release");
        require(allocation_check::count.load()==allocated,"Release/reset allocated memory.");
    }
}
}
// #143: a World Field frame keeps its sources' buffers across clear(), so captures that copy reserved scratch into it
// (CPU particle systems, Point Sets, GPU sources) stop allocating once the frame has held as many points.
static void fieldFrameRecycling()
{
    using namespace liberafx;
    const auto tags=liberafx::world_field::TagList{"wind"};
    auto points=std::vector<double>(3*64,1.0); auto ids=std::vector<std::uint64_t>(64,7); auto colors=std::vector<std::uint32_t>(64,0x80FF00FFu);
    // Built outside the counted region: with MSVC iterator debugging (Debug builds) constructing even an empty vector
    // allocates its debug proxy, so a `{}` argument would count as the frame's allocation.
    const auto white=std::vector<std::uint32_t>{};
    auto frame=world_field::Frame{};
    for (auto step=0;step<3;++step) {
        const auto before=allocation_check::count.load(); allocation_check::enabled=true;
        frame.clear();
        frame.addSourceCopy(1,1,tags,points,ids,colors);
        frame.addSourceCopy(1,2,tags,points,ids,white);
        allocation_check::enabled=false;
        pool_tests::require(frame.sourceCount()==2,"Both copied sources are in the frame.");
        if (step>=2) pool_tests::require(allocation_check::count.load()==before,"A recycled World Field frame allocated for copied sources.");
    }
}
static void sharedAllocationCheck(const char* path)
{
    using namespace liberafx;
    using namespace liberafx::pool_tests;
    auto stream=std::ifstream(path,std::ios::binary);
    const auto bytes=std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream),{});
    auto package=SpawnablePackage{}; check(loadSpawnablePackage(bytes.data(),bytes.size(),package));
    auto pool=std::unique_ptr<SpawnableHostPool>{}; auto options=SpawnableHostPoolOptions{};
    options.capacity=4; options.maximumCapacity=4; options.preparationWorkers=2;
    check(SpawnableHostPool::create(package,options,pool));
    auto gameThreads=test_threads::TestWorkerThreads{3}; // #251: the frame allocates nothing on the game's threads either
    auto world=std::unique_ptr<EffectWorld>{}; auto worldOptions=EffectWorldOptions{};
    worldOptions.minimumParallelWork=0; worldOptions.threads=gameThreads.threads(); check(EffectWorld::create(worldOptions,world));
    std::array<SpawnableHostLease,4> leases{}; std::array<EffectFrame,4> frames{};
    for (auto i=0u;i<frames.size();++i) { check(pool->acquire(leases[i],frames[i].host)); }
    for (auto step=0;step<4;++step) {
        for (auto& frame:frames) { frame.time=step/60.0; frame.delta=step ? 1.0/60 : 0; }
        const auto before=allocation_check::count.load(); allocation_check::enabled=true;
        const auto result=world->advance(frames.data(),frames.size(), 1 / 60.0); allocation_check::enabled=false;
        check(result); for (const auto& frame:frames) { check(frame.result); }
        require(allocation_check::count.load()==before,"Shared Core frame allocated after preparation.");
    }
    for (const auto& lease:leases) { check(pool->release(lease)); }
}
// #388: effects that read shared points allocate nothing while the points stay as they are: without a publisher, with
// one, after it has gone, and when readers end and start beside the others.
static void sharedPointAllocationCheck(const char* path)
{
    using namespace liberafx;
    using namespace liberafx::pool_tests;
    auto options=SpawnableHostPoolOptions{}; options.capacity=4; options.maximumCapacity=4;
    auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(load(path),options,pool));
    auto world=std::unique_ptr<EffectWorld>{}; check(EffectWorld::create({},world));
    auto leases=std::array<SpawnableHostLease,4>{}; auto frames=std::array<EffectFrame,4>{};
    for (auto i=0u;i<frames.size();++i) check(pool->acquire(leases[i],frames[i].host));
    const auto reads=frames[0].host->sharedPointReads();
    require(!reads.empty() && !reads.front().names.empty(),"The package reads no shared points.");
    const auto& name=reads.front().names.front();
    auto stats=shared_points::NameStats{};
    // The first frames after a change may prepare the new state; the frames after them may not allocate.
    auto play=[&](std::size_t count,const char* message) {
        for (auto step=0;step<10;++step) {
            for (auto i=std::size_t{};i<count;++i) { frames[i].time+=1.0/60; frames[i].delta=1.0/60; }
            const auto before=allocation_check::count.load(); allocation_check::enabled=true;
            const auto result=world->advance(frames.data(),count,1/60.0); allocation_check::enabled=false;
            check(result); for (auto i=std::size_t{};i<count;++i) check(frames[i].result);
            if (step>=2) require(allocation_check::count.load()==before,message);
        }
    };
    play(4,"Readers of shared points nobody publishes allocated.");
    const double positions[]={1,2,3,4,5,6}; const std::uint64_t ids[]={1,2};
    check(world->setSharedPoints(7,name,positions,ids,2,SharedNames{},nullptr,CoordinateBasis{}));
    play(4,"Readers of published shared points allocated.");
    check(world->sharedPointStats(sharedText(name),stats));
    require(stats.publishers==1 && stats.points==2 && stats.readers==4,"The four effects do not read the published points.");
    check(pool->release(leases[3])); check(pool->release(leases[2]));
    play(2,"The remaining readers allocated after others had ended.");
    for (auto i=2u;i<4;++i) { frames[i]={}; check(pool->acquire(leases[i],frames[i].host)); }
    play(4,"Readers allocated after others had started.");
    check(world->sharedPointStats(sharedText(name),stats));
    require(stats.points==2 && stats.readers==4,"The restarted effects do not read the published points.");
    check(world->removeSharedPointPublisher(7));
    play(4,"Readers allocated after the publisher had gone.");
    for (const auto& lease:leases) check(pool->release(lease));
}
// #388: what an effect fills anew in every frame keeps its memory, so once it is as large as it gets it allocates nothing:
// the lines between points, Constrain Points, the bindings of Fields. Gives the allocations of 240 frames after the first 600.
static auto steadyAllocations(const char* path) -> std::size_t
{
    using namespace liberafx;
    using namespace liberafx::pool_tests;
    auto options=SpawnableHostPoolOptions{}; options.capacity=2; options.maximumCapacity=2;
    auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(load(path),options,pool));
    auto world=std::unique_ptr<EffectWorld>{}; check(EffectWorld::create({},world));
    auto leases=std::array<SpawnableHostLease,2>{}; auto frames=std::array<EffectFrame,2>{};
    for (auto i=0u;i<frames.size();++i) check(pool->acquire(leases[i],frames[i].host));
    auto found=std::size_t{};
    for (auto step=0;step<840;++step) {
        for (auto& frame:frames) { frame.time=step/60.0; frame.delta=step ? 1.0/60 : 0; }
        const auto before=allocation_check::count.load(); allocation_check::enabled=step>=600;
        const auto result=world->advance(frames.data(),frames.size(),1/60.0); allocation_check::enabled=false;
        check(result); for (const auto& frame:frames) check(frame.result);
        found+=allocation_check::count.load()-before;
        for (const auto& frame:frames) { // as a game reads them; an effect whose Signals nobody takes stops
            auto event=SpawnableHostEvent{}; while (frame.host->popEvent(event)) {}
            auto signal=NamedIoEvent{}; while (frame.host->popGameIoEvent(signal)) {}
        }
    }
    for (const auto& lease:leases) check(pool->release(lease));
    return found;
}
void hierarchicalAllocationCheck(const char *path)
{
    using namespace liberafx;
    using namespace liberafx::pool_tests;
    auto options = SpawnableHostPoolOptions{};
    options.capacity = 2;
    options.maximumCapacity = 2;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    check(SpawnableHostPool::create(load(path), options, pool));
    for (auto cycle = 0; cycle < 3; ++cycle)
    {
        auto lease = SpawnableHostLease{};
        SpawnableHost *host = nullptr;
        auto before = allocation_check::count.load();
        allocation_check::enabled = true;
        auto result = pool->acquire(lease, host);
        allocation_check::enabled = false;
        check(result);
        require(allocation_check::count.load() == before, "Hierarchical acquire allocated memory.");
        check(host->advance(0, 0));
        check(host->advance(.25, .25));
        before = allocation_check::count.load();
        allocation_check::enabled = true;
        result = pool->release(lease);
        allocation_check::enabled = false;
        check(result);
        require(allocation_check::count.load() == before, "Hierarchical reset/return allocated memory.");
    }
}
namespace liberafx::pool_tests {
// #259: the game's background function, as an engine gives it: each job on a thread the game owns (here the test).
struct GameBackground final {
    bool accept=true;
    std::atomic<int> jobs{0};
    std::vector<std::thread> threads;
    std::thread::id owner=std::this_thread::get_id();
    std::atomic<int> offOwner{0};
    struct Job final { GameBackground* self; ParallelTask task; void* context; };
    static bool run(void* user,ParallelTask task,void* context) noexcept {
        auto& self=*static_cast<GameBackground*>(user);
        if (!self.accept) return false;
        self.jobs.fetch_add(1);
        try {
            self.threads.emplace_back([&self,task,context] {
                if (std::this_thread::get_id()!=self.owner) self.offOwner.fetch_add(1);
                task(context,0);
            });
        } catch (...) { return false; }
        return true;
    }
    ~GameBackground() { for (auto& thread:threads) thread.join(); }
};
// Growth and the freeing of trimmed hosts run as jobs on the game's threads, never on threads of the pool's own;
// without a background function they run on the owner thread; a pool destroyed mid-job waits for it.
void gameThreads() {
    auto options=SpawnableHostPoolOptions{}; options.capacity=2; options.growthChunk=4; options.maximumCapacity=10;
    {
        auto background=GameBackground{};
        options.threads.background=&GameBackground::run; options.threads.backgroundUser=&background;
        auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),options,pool));
        std::array<SpawnableHostLease,10> leases{}; std::array<SpawnableHost*,10> hosts{};
        check(pool->acquire(leases[0],hosts[0])); check(pool->acquire(leases[1],hosts[1]));
        require(background.jobs.load()==1 && pool->stats().preparing==4,"Growth was not handed to the game's background function.");
        for (auto i=2u;i<10;++i) check(pool->acquire(leases[i],hosts[i]));
        for (auto i=0u;i<10;++i) for (auto j=i+1;j<10;++j) require(hosts[i]!=hosts[j],"Background growth handed out one host twice.");
        require(pool->stats().capacity==10 && pool->stats().growths==2,"Background growth did not reach the maximum.");
        for (auto i=0u;i<10;++i) check(pool->release(leases[i]));
        const auto before=background.jobs.load();
        check(pool->trim(2));
        require(background.jobs.load()==before+1 && pool->stats().capacity==2,"Trimmed hosts were not freed by a background job.");
        check(pool->acquire(leases[0],hosts[0])); check(pool->acquire(leases[1],hosts[1]));
        pool.reset(); // a growth job may still run: the pool waits for it
        require(background.offOwner.load()==background.jobs.load(),"A background job ran on the owner thread.");
    }
    {
        auto refusing=GameBackground{}; refusing.accept=false;
        options.threads.background=&GameBackground::run; options.threads.backgroundUser=&refusing;
        auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),options,pool));
        std::array<SpawnableHostLease,3> leases{}; std::array<SpawnableHost*,3> hosts{};
        check(pool->acquire(leases[0],hosts[0])); check(pool->acquire(leases[1],hosts[1]));
        require(pool->stats().preparing==0 && pool->stats().capacity==2,"A refused job left growth pending.");
        check(pool->acquire(leases[2],hosts[2]));
        require(pool->stats().capacity==6 && pool->stats().growths==1,"Without a background function, the acquire did not grow.");
        for (auto i=0u;i<3;++i) check(pool->release(leases[i]));
        check(pool->trim(2)); require(pool->stats().capacity==2,"Trim without a background function failed.");
    }
    {
        // Form B: the workers run the jobs; preparation uses them as lanes.
        auto workers=test_threads::TestWorkerThreads{2}; workers.waitReady();
        options.threads=workers.threads(); options.capacity=6; options.preparationWorkers=3;
        auto pool=std::unique_ptr<SpawnableHostPool>{}; check(SpawnableHostPool::create(basic(),options,pool));
        require(pool->stats().preparationWorkers==3,"Preparation did not use the game's lanes.");
        std::array<SpawnableHostLease,10> leases{}; std::array<SpawnableHost*,10> hosts{};
        for (auto i=0u;i<10;++i) check(pool->acquire(leases[i],hosts[i]));
        require(pool->stats().capacity==10,"Form B growth did not reach the maximum.");
        for (auto i=0u;i<10;++i) check(pool->release(leases[i]));
        check(pool->trim(6));
    }
}
}
int main(int argc,char** argv) {
    try {
        liberafx::pool_tests::instanceCleanup();
        liberafx::pool_tests::contracts();
        liberafx::pool_tests::growth();
        liberafx::pool_tests::leftovers();
        liberafx::pool_tests::gameThreads();
        fieldFrameRecycling();
        for (auto index=1;index<argc;++index) {
            if (std::strcmp(argv[index], "--hierarchy") == 0)
            {
                liberafx::pool_tests::require(index + 1 < argc, "Missing hierarchy allocation fixture.");
                hierarchicalAllocationCheck(argv[++index]);
                continue;
            }
            if (std::strcmp(argv[index], "--shared-points") == 0)
            {
                liberafx::pool_tests::require(index + 1 < argc, "Missing shared points fixture.");
                sharedPointAllocationCheck(argv[++index]);
                continue;
            }
            if (std::strcmp(argv[index], "--steady") == 0)
            {
                liberafx::pool_tests::require(index + 1 < argc, "Missing steady fixture.");
                const auto count = steadyAllocations(argv[++index]);
                if (count != 0) throw std::runtime_error(std::string(argv[index]) + ": " + std::to_string(count) + " allocations in 240 steady frames.");
                continue;
            }
            liberafx::pool_tests::fixture(argv[index],true);
            liberafx::pool_tests::fixture(argv[index],false);
            sharedAllocationCheck(argv[index]);
        }
        std::cout<<"Pool preparation, allocation-free acquire/reset, lease isolation and fresh/reused state agree.\n";
        return 0;
    } catch (const std::exception& error) { allocation_check::enabled=false; std::cerr<<error.what()<<'\n'; return 1; }
}
