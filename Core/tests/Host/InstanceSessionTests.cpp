#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Host/LbInstanceSession.h"
#include <array>
#include "../TestCheck.h"
#include <chrono>
#include <cstring>
#include <thread>
#include <utility>

namespace {
using namespace liberafx;
using Clock = std::chrono::steady_clock;
void waitUntil(Clock::time_point deadline)
{
    LIBERAFX_CHECK(Clock::now() < deadline); // A regression must fail, not hang indefinitely.
    std::this_thread::yield();
}

auto perform(InstanceSession& session, InstanceRequest request) -> InstanceCompletion
{
    auto ticket = RequestId{};
    LIBERAFX_CHECK(session.submit(request, ticket) == Result::Ok);
    auto completion = InstanceCompletion{};
    LIBERAFX_CHECK(session.takeCompletion(ticket, completion) == Result::NotReady);
    auto processed = std::size_t{};
    LIBERAFX_CHECK(session.process(1, processed) == Result::Ok && processed == 1);
    LIBERAFX_CHECK(session.takeCompletion(ticket, completion) == Result::Ok);
    LIBERAFX_CHECK(session.takeCompletion(ticket, completion) == Result::InvalidHandle);
    return completion;
}

auto scalar(double value) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + 96);
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 2;
    bytes[6] = 1;
    bytes[8] = 1;
    bytes[12] = 96;
    bytes[16 + 15] = bytes[16 + 16] = bytes[16 + 17] = 1;
    std::fill(bytes.begin() + 16 + 24, bytes.begin() + 16 + 32, 0xff);
    std::memcpy(bytes.data() + 16 + 32, &value, sizeof(value));
    return bytes;
}

void nativeTransactions()
{
    auto firstBytes = scalar(3);
    auto secondBytes = scalar(9);
    auto failureBytes = scalar(9);
    failureBytes[16 + 16] = 6; // Divide defaults 9 / 0: valid graph, failed initial evaluation.
    firstBytes = runtime_test_fixture::promoteSimpleProgram(firstBytes);
    secondBytes = runtime_test_fixture::promoteSimpleProgram(secondBytes);
    failureBytes = runtime_test_fixture::promoteSimpleProgram(failureBytes);
    auto firstProgram = Program{}, secondProgram = Program{}, failureProgram = Program{};
    LIBERAFX_CHECK(Program::load(firstBytes.data(), firstBytes.size(), firstProgram) == Result::Ok);
    LIBERAFX_CHECK(Program::load(secondBytes.data(), secondBytes.size(), secondProgram) == Result::Ok);
    LIBERAFX_CHECK(Program::load(failureBytes.data(), failureBytes.size(), failureProgram) == Result::Ok);
    alignas(16) auto firstWork = std::array<double, 128>{}, secondWork = std::array<double, 128>{};
    alignas(16) auto firstDefaults = std::array<double, 128>{}, secondDefaults = std::array<double, 128>{};
    alignas(16) auto failureWork = std::array<double, 128>{}, failureDefaults = std::array<double, 128>{};
    auto duration = Lifetime{};
    LIBERAFX_CHECK(Lifetime::finite(2, duration) == Result::Ok);
    auto first = LifecycleSessionEffect(firstProgram, firstWork.data(), firstWork.size(),
        firstDefaults.data(), firstDefaults.size(), duration);
    auto second = LifecycleSessionEffect(secondProgram, secondWork.data(), secondWork.size(),
        secondDefaults.data(), secondDefaults.size(), duration);
    auto invalid = LifecycleSessionEffect(secondProgram, nullptr, 0, nullptr, 0);
    auto alias = LifecycleSessionEffect(secondProgram, firstWork.data(), firstWork.size(),
        firstDefaults.data(), firstDefaults.size());
    auto failing = LifecycleSessionEffect(failureProgram, failureWork.data(), failureWork.size(),
        failureDefaults.data(), failureDefaults.size());
    auto slots = std::array<InstanceSlot, 1>{};
    auto queue = std::array<InstanceRequestStorage, 4>{};
    auto session = InstanceSession({123, 456}, slots.data(), slots.size(), queue.data(), queue.size());
    auto created = perform(session, {InstanceRequestKind::Create, {}, &first});
    LIBERAFX_CHECK(created.result == Result::Ok && !created.returnedEffect);
    auto id = created.instance;
    auto value = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto read = [&]() {
        LIBERAFX_CHECK(session.read(id, runtime_test_fixture::nodeIdAt(firstBytes, 0), value.data(), width) == Result::Ok);
        LIBERAFX_CHECK(width == 1);
        return value[0];
    };
    LIBERAFX_CHECK(read() == 3);
    auto replacement = perform(session, {InstanceRequestKind::Replace, id, &second,
        ReplacementPolicy::PreserveState});
    LIBERAFX_CHECK(replacement.result == Result::UnsupportedBinary && replacement.returnedEffect == &second);
    LIBERAFX_CHECK(read() == 3);
    replacement = perform(session, {InstanceRequestKind::Replace, id, &invalid, ReplacementPolicy::Restart});
    LIBERAFX_CHECK(replacement.result != Result::Ok && replacement.returnedEffect == &invalid);
    LIBERAFX_CHECK(read() == 3);
    replacement = perform(session, {InstanceRequestKind::Replace, id, &alias, ReplacementPolicy::Restart});
    LIBERAFX_CHECK(replacement.result == Result::InvalidArgument && replacement.returnedEffect == &alias);
    LIBERAFX_CHECK(read() == 3);
    auto finished = false;
    LIBERAFX_CHECK(session.advance(id, 1, 1, finished) == Result::Ok && !finished);
    replacement = perform(session, {InstanceRequestKind::Replace, id, &failing, ReplacementPolicy::Restart});
    LIBERAFX_CHECK(replacement.result == Result::DivideByZero && replacement.returnedEffect == &failing);
    LIBERAFX_CHECK(read() == 3 && runtime_test_fixture::workFloat(firstDefaults, 0) == 3);
    LIBERAFX_CHECK(session.advance(id, 0.5, 0.5, finished) == Result::InvalidArgument); // Old age was preserved too.
    replacement = perform(session, {InstanceRequestKind::Replace, id, &second, ReplacementPolicy::Restart});
    LIBERAFX_CHECK(replacement.result == Result::Ok && replacement.returnedEffect == &first);
    LIBERAFX_CHECK(read() == 9); // Same opaque ID; new graph, fresh lifetime starting at zero.
    LIBERAFX_CHECK(session.advance(id, 1, 1, finished) == Result::Ok && !finished);
    LIBERAFX_CHECK(session.advance(id, 2, 1, finished) == Result::Ok && finished);
    LIBERAFX_CHECK(read() == 9); // Natural expiry did NOT release the slot or its memory.
    auto foreign = id;
    ++foreign.session.high;
    LIBERAFX_CHECK(session.read(foreign, runtime_test_fixture::nodeIdAt(firstBytes, 0), value.data(), width) == Result::InvalidHandle);
    auto destroyed = perform(session, {InstanceRequestKind::Destroy, id});
    LIBERAFX_CHECK(destroyed.result == Result::Ok && destroyed.returnedEffect == &second);
    LIBERAFX_CHECK(session.read(id, runtime_test_fixture::nodeIdAt(firstBytes, 0), value.data(), width) == Result::InvalidHandle);
    auto recreated = perform(session, {InstanceRequestKind::Create, {}, &first});
    LIBERAFX_CHECK(recreated.result == Result::Ok && recreated.instance.slot == id.slot &&
        recreated.instance.generation != id.generation);
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Destroy, id}).result == Result::InvalidHandle);
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Destroy, recreated.instance}).result == Result::Ok);
    LIBERAFX_CHECK(session.close() == Result::Ok);
}

struct Probe final : SessionEffect {
    unsigned starts = 0, stops = 0, releases = 0, advances = 0;
    bool ending = false, done = false;
    std::atomic<bool>* entered = nullptr;
    std::atomic<bool>* resume = nullptr;
    Result start() noexcept override { ++starts; ending = done = false; return Result::Ok; }
    Result advance(double, double) noexcept override
    {
        ++advances;
        if (entered) {
            entered->store(true);
            auto deadline = Clock::now() + std::chrono::seconds(30);
            while (!resume->load()) waitUntil(deadline);
        }
        done = ending && advances >= 2; // Simulates pending owned work.
        return Result::Ok;
    }
    Result finish(double) noexcept override { ending = true; return Result::Ok; }
    Result forceStop() noexcept override { ++stops; return Result::Ok; }
    Result read(const std::uint8_t[16], double[4], std::uint8_t&) const noexcept override { return Result::Ok; }
    bool finished() const noexcept override { return done; }
    void release() noexcept override { ++releases; }
};

void boundedAndForeign()
{
    auto a = Probe{}, b = Probe{};
    auto slots = std::array<InstanceSlot, 1>{}, otherSlots = std::array<InstanceSlot, 1>{};
    auto queue = std::array<InstanceRequestStorage, 2>{}, otherQueue = std::array<InstanceRequestStorage, 2>{};
    // Same host nonce still cannot cross two manager incarnations.
    auto session = InstanceSession({1, 2}, slots.data(), slots.size(), queue.data(), queue.size());
    auto other = InstanceSession({1, 2}, otherSlots.data(), otherSlots.size(), otherQueue.data(), otherQueue.size());
    auto ticket = RequestId{}, second = RequestId{}, rejected = RequestId{};
    LIBERAFX_CHECK(session.submit({InstanceRequestKind::Create, {}, &a}, ticket) == Result::Ok);
    LIBERAFX_CHECK(other.submit({InstanceRequestKind::Create, {}, &a}, rejected) == Result::Busy);
    LIBERAFX_CHECK(session.submit({InstanceRequestKind::Create, {}, &b}, second) == Result::Ok);
    auto processed = std::size_t{};
    LIBERAFX_CHECK(session.process(2, processed) == Result::Ok && processed == 2);
    // Unconsumed completion cells also count against the bound.
    LIBERAFX_CHECK(session.submit({InstanceRequestKind::Create, {}, &b}, rejected) == Result::QueueRejected);
    auto completion = InstanceCompletion{};
    LIBERAFX_CHECK(other.takeCompletion(ticket, completion) == Result::InvalidHandle);
    LIBERAFX_CHECK(session.takeCompletion(ticket, completion) == Result::Ok && completion.result == Result::Ok);
    auto id = completion.instance;
    LIBERAFX_CHECK(other.submit({InstanceRequestKind::Destroy, id}, rejected) == Result::InvalidHandle);
    LIBERAFX_CHECK(session.takeCompletion(second, completion) == Result::Ok &&
        completion.result == Result::InsufficientWork && completion.returnedEffect == &b);
    LIBERAFX_CHECK(b.starts == 0); // Full instance table did not initialize a resource.
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Finish, id}).result == Result::Ok);
    auto finished = false;
    LIBERAFX_CHECK(session.advance(id, 1, 1, finished) == Result::Ok && !finished && a.stops == 0);
    LIBERAFX_CHECK(session.close() == Result::NotReady); // Never force-stop on shutdown.
    LIBERAFX_CHECK(session.advance(id, 2, 1, finished) == Result::Ok && finished && a.stops == 0);
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Destroy, id}).result == Result::Ok);
    LIBERAFX_CHECK(a.stops == 1 && a.releases == 1);
    LIBERAFX_CHECK(session.close() == Result::Ok && other.close() == Result::Ok);
}

void jobBoundary()
{
    auto entered = std::atomic<bool>{false}, resume = std::atomic<bool>{false};
    auto effect = Probe{};
    effect.entered = &entered;
    effect.resume = &resume;
    auto slots = std::array<InstanceSlot, 1>{};
    auto queue = std::array<InstanceRequestStorage, 2>{};
    auto session = InstanceSession({3, 4}, slots.data(), slots.size(), queue.data(), queue.size());
    auto id = perform(session, {InstanceRequestKind::Create, {}, &effect}).instance;
    auto destroy = RequestId{};
    auto producer = std::thread([&]() {
        auto deadline = Clock::now() + std::chrono::seconds(30);
        while (!entered.load()) waitUntil(deadline);
        // Submission does not wait on a long-running evaluation.
        LIBERAFX_CHECK(session.submit({InstanceRequestKind::Destroy, id}, destroy) == Result::Ok);
        auto processed = std::size_t{};
        LIBERAFX_CHECK(session.process(1, processed) == Result::Busy);
        LIBERAFX_CHECK(session.close() == Result::Busy);
        LIBERAFX_CHECK(effect.stops == 0 && effect.releases == 0);
        resume.store(true);
    });
    auto finished = false;
    LIBERAFX_CHECK(session.advance(id, 1, 1, finished) == Result::Ok);
    producer.join();
    LIBERAFX_CHECK(effect.stops == 0);
    auto processed = std::size_t{};
    LIBERAFX_CHECK(session.process(1, processed) == Result::Ok && processed == 1);
    auto prematureReuse = RequestId{};
    LIBERAFX_CHECK(session.submit({InstanceRequestKind::Create, {}, &effect}, prematureReuse) == Result::Busy);
    auto completion = InstanceCompletion{};
    LIBERAFX_CHECK(session.takeCompletion(destroy, completion) == Result::Ok &&
        completion.result == Result::Ok && completion.returnedEffect == &effect);
    LIBERAFX_CHECK(effect.stops == 1 && effect.releases == 1);
    LIBERAFX_CHECK(session.close() == Result::Ok);
}

void exhaustedGenerationAndOrder()
{
    auto effect = Probe{};
    auto slots = std::array<InstanceSlot, 1>{};
    auto queue = std::array<InstanceRequestStorage, 3>{};
    auto session = InstanceSession({7, 8}, slots.data(), slots.size(), queue.data(), queue.size());
    // Controlled source-test injection, before any producer/owner operations.
    slots[0].generation = UINT64_MAX;
    auto id = perform(session, {InstanceRequestKind::Create, {}, &effect}).instance;
    LIBERAFX_CHECK(id.generation == UINT64_MAX);
    auto first = RequestId{}, second = RequestId{};
    LIBERAFX_CHECK(session.submit({InstanceRequestKind::Destroy, id}, first) == Result::Ok);
    LIBERAFX_CHECK(session.submit({InstanceRequestKind::Destroy, id}, second) == Result::Ok);
    auto processed = std::size_t{};
    LIBERAFX_CHECK(session.process(3, processed) == Result::Ok && processed == 2);
    auto completion = InstanceCompletion{};
    LIBERAFX_CHECK(session.takeCompletion(first, completion) == Result::Ok &&
        completion.result == Result::Ok && completion.returnedEffect == &effect);
    LIBERAFX_CHECK(session.takeCompletion(second, completion) == Result::Ok && completion.result == Result::InvalidHandle);
    LIBERAFX_CHECK(effect.stops == 1 && effect.releases == 1);
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Create, {}, &effect}).result == Result::InsufficientWork);
    LIBERAFX_CHECK(effect.starts == 1); // Exhausted slot never wraps.
    LIBERAFX_CHECK(session.close() == Result::Ok);
}

void concurrentChurn()
{
    constexpr auto workerCount = std::size_t{4};
    auto slots = std::array<InstanceSlot, workerCount>{};
    auto queue = std::array<InstanceRequestStorage, 2>{}; // Deliberately less than worker count.
    auto session = InstanceSession({5, 6}, slots.data(), slots.size(), queue.data(), queue.size());
    auto effects = std::array<Probe, workerCount>{};
    auto workers = std::array<std::thread, workerCount>{};
    auto completed = std::atomic<std::size_t>{0};
    for (auto index = std::size_t{}; index < workerCount; ++index) {
        workers[index] = std::thread([&, index]() {
            auto transact = [&](InstanceRequest request) {
                auto deadline = Clock::now() + std::chrono::seconds(30);
                auto ticket = RequestId{};
                auto result = Result::QueueRejected;
                while ((result = session.submit(request, ticket)) == Result::QueueRejected)
                    waitUntil(deadline);
                LIBERAFX_CHECK(result == Result::Ok);
                auto completion = InstanceCompletion{};
                while ((result = session.takeCompletion(ticket, completion)) == Result::NotReady)
                    waitUntil(deadline);
                LIBERAFX_CHECK(result == Result::Ok && completion.result == Result::Ok);
                return completion;
            };
            for (auto iteration = 0u; iteration < 64; ++iteration) {
                auto created = transact({InstanceRequestKind::Create, {}, &effects[index]});
                transact({InstanceRequestKind::Destroy, created.instance});
            }
            ++completed;
        });
    }
    auto deadline = Clock::now() + std::chrono::seconds(30);
    while (completed.load() != workerCount) {
        auto processed = std::size_t{};
        LIBERAFX_CHECK(session.process(2, processed) == Result::Ok);
        waitUntil(deadline);
    }
    for (auto& worker : workers) worker.join();
    for (auto& effect : effects)
        LIBERAFX_CHECK(effect.starts == 64 && effect.stops == 64 && effect.releases == 64);
    LIBERAFX_CHECK(session.close() == Result::Ok);
}

void existingPackageHost()
{
    auto bytes = std::array<std::uint8_t, 16 + 96>{};
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 2; bytes[6] = 1; bytes[8] = 1; bytes[12] = 96;
    bytes[16 + 15] = bytes[16 + 16] = bytes[16 + 17] = 1;
    for (auto index = 16 + 24; index < 16 + 32; ++index) bytes[index] = 0xff;
    auto scalarBytes = scalar(3);
    std::memcpy(bytes.data() + 16 + 32, scalarBytes.data() + 16 + 32, 8);
    auto makeHost = [&]() {
        auto package = SpawnablePackage{};
        package.packageVersion = liberafx::formatVersions::kLbSpawnablePackage;
        package.autoDestroyWhenIdle = false;
        package.parentBytecode = runtime_test_fixture::promoteSimpleProgram(
            std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
        auto host = std::unique_ptr<SpawnableHost>{};
        LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
        return host;
    };
    auto host = makeHost(), candidateHost = makeHost();
    auto effect = SpawnableSessionEffect(*host), candidate = SpawnableSessionEffect(*candidateHost);
    auto slots = std::array<InstanceSlot, 1>{};
    auto queue = std::array<InstanceRequestStorage, 2>{};
    auto session = InstanceSession({9, 10}, slots.data(), slots.size(), queue.data(), queue.size());
    auto created = perform(session, {InstanceRequestKind::Create, {}, &effect});
    LIBERAFX_CHECK(created.result == Result::Ok);
    auto replacement = perform(session, {InstanceRequestKind::Replace, created.instance,
        &candidate, ReplacementPolicy::Restart});
    LIBERAFX_CHECK(replacement.result == Result::UnsupportedBinary && replacement.returnedEffect == &candidate);
    LIBERAFX_CHECK(candidateHost->finish() == Result::NotReady); // Never started on rejected replacement.
    auto value = std::array<double, 4>{};
    auto width = std::uint8_t{};
    LIBERAFX_CHECK(session.read(created.instance, bytes.data() + 16, value.data(), width) == Result::Ok &&
        width == 1 && value[0] == 3);
    struct Context final {
        SessionEffect* expected;
        SpawnableHost* host;
    };
    auto context = Context{&effect, host.get()};
    LIBERAFX_CHECK(session.access(created.instance, [](void* data, SessionEffect& actual) noexcept {
        auto& context = *static_cast<Context*>(data);
        LIBERAFX_CHECK(context.expected == &actual);
        auto event = SpawnableHostEvent{};
        LIBERAFX_CHECK(!context.host->popEvent(event));
        return Result::Ok;
    }, &context) == Result::Ok);
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Finish, created.instance}).result == Result::Ok);
    auto finished = false;
    LIBERAFX_CHECK(session.advance(created.instance, 1, 1, finished) == Result::Ok && finished);
    LIBERAFX_CHECK(perform(session, {InstanceRequestKind::Destroy, created.instance}).result == Result::Ok);
    LIBERAFX_CHECK(session.close() == Result::Ok);
}
}

int main()
{
    nativeTransactions();
    boundedAndForeign();
    jobBoundary();
    concurrentChurn();
    exhaustedGenerationAndOrder();
    existingPackageHost();
}
