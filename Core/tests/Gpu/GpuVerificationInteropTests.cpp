#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuVerificationInterop.h"
#include "liberafx/engine/Gpu/LbGpuVerificationHost.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "../Vm/ProgramFixture.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <thread>

// CPU/ABI ownership tests ONLY. Receipts below are synthetic; no GPU
// completion or selected draw is established here. The terminal batch below
// comes from the REAL Host, not synthetic event DATA.
auto main() -> int
{
    using liberafx::Result;
    const auto ok = std::int32_t(Result::Ok);
    auto source = std::uint64_t{}, candidate = std::uint64_t{};
    auto sourceState = LiberaGpuVerificationHostSnapshot{}, nextState = sourceState;
    if (libera_gpu_verification_host_abi_version() != 3 ||
        libera_gpu_verification_host_create(0, 0, 1, &source, &sourceState) != ok ||
        source == 0 || sourceState.generation == 0 || sourceState.revision != 1 ||
        sourceState.effectTime != 0 || sourceState.pendingEvents != 0 ||
        libera_gpu_verification_host_prepare(source, 0.125, 0.125, 2, &candidate, &nextState) != ok ||
        nextState.generation != sourceState.generation || nextState.revision != 2 ||
        nextState.inputRevision != 2 || nextState.effectTime != 0.125)
    {
        return 1;
    }
    auto receipt = std::array<std::uint32_t, 9>{1, 7, 0, 1, 0, 1, 2, 9, 0};
    if (libera_gpu_verification_host_validate(candidate, source, 2, 0, receipt.data(), receipt.data(), 5) != ok ||
        libera_gpu_verification_host_validate(candidate, source, 1, 0, receipt.data(), receipt.data(), 5) !=
            std::int32_t(Result::NotReady))
    {
        return 2;
    }
    auto cursor = LiberaGpuVerificationEventCursor{0, 0, 0, 0, 42};
    auto event = LiberaSpawnableHostEvent{};
    event.seed = 123;
    if (libera_gpu_verification_host_claim(candidate, &cursor, &event) != std::int32_t(Result::NotReady) ||
        cursor.sequence != 42 || event.seed != 123 ||
        libera_gpu_verification_host_ack(candidate, &cursor) != std::int32_t(Result::NotReady))
    {
        return 3;
    }
    auto wrongThread = std::int32_t{};
    auto unchanged = std::uint64_t{123};
    auto thread = std::thread([&]()
    {
        auto state = LiberaGpuVerificationHostSnapshot{};
        wrongThread = libera_gpu_verification_host_prepare(source, 0.125, 0.125, 1, &unchanged, &state);
    });
    thread.join();
    if (wrongThread != std::int32_t(Result::Busy) || unchanged != 123 ||
        libera_gpu_verification_host_release(source) != ok ||
        libera_gpu_verification_host_release(source) != std::int32_t(Result::InvalidHandle))
    {
        return 4;
    }
    // Physical source release is NOT logical cancellation of descendants.
    auto descendant = std::uint64_t{};
    if (libera_gpu_verification_host_prepare(candidate, 0.25, 0.125, 2, &descendant, &nextState) != ok ||
        nextState.revision != 3 || nextState.effectTime != 0.25 ||
        libera_gpu_verification_host_cancel(candidate) != ok ||
        libera_gpu_verification_host_prepare(descendant, 0.375, 0.125, 2, &unchanged, &nextState) !=
            std::int32_t(Result::NotReady) || unchanged != 123)
    {
        return 5;
    }
    // Native finalizer release is portable CPU destruction, never SDK cleanup.
    thread = std::thread([&]() { wrongThread = libera_gpu_verification_host_release(candidate); });
    thread.join();
    if (wrongThread != ok || libera_gpu_verification_host_release(descendant) != ok)
    {
        return 6;
    }
    if (libera_gpu_verification_host_create(0, 0, 1, &source, &sourceState) != ok ||
        libera_gpu_verification_host_prepare_force(source, 1, &candidate, &nextState) != ok ||
        nextState.flags != 1 || nextState.pendingEvents != 1 || sourceState.flags != 0 ||
        libera_gpu_verification_host_release(candidate) != ok ||
        libera_gpu_verification_host_prepare_force(source, 2, &candidate, &nextState) != ok)
    {
        return 7; // Releasing an aborted candidate never terminates the source.
    }
    receipt = {1, 7, 0, 0, 0, 0, 2, 9, 0};
    if (libera_gpu_verification_host_validate(candidate, source, 2, 0, receipt.data(), receipt.data(), 5) != ok ||
        libera_gpu_verification_host_claim(candidate, &cursor, &event) != ok ||
        event.kind != 5 || event.instanceId != 0 || event.time != 0 || cursor.sequence != 1 ||
        libera_gpu_verification_host_claim(candidate, &cursor, &event) != std::int32_t(Result::Busy))
    {
        return 8;
    }
    auto wrongCursor = cursor;
    ++wrongCursor.sequence;
    if (libera_gpu_verification_host_ack(candidate, &wrongCursor) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_ack(candidate, &cursor) != ok ||
        libera_gpu_verification_host_ack(candidate, &cursor) != ok ||
        libera_gpu_verification_host_prepare(candidate, 0.125, 0.125, 2, &unchanged, &nextState) !=
            std::int32_t(Result::NotReady) || unchanged != 123 ||
        libera_gpu_verification_host_cancel(source) != ok ||
        libera_gpu_verification_host_ack(candidate, &cursor) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_release(source) != ok ||
        libera_gpu_verification_host_release(candidate) != ok)
    {
        return 9;
    }
    if (libera_gpu_verification_host_create_events(1, &source, &sourceState) != ok ||
        sourceState.flags != 2 || sourceState.pendingEvents != 0 ||
        libera_gpu_verification_host_prepare_event(source, 0.125, 0.125, 2, &candidate, &nextState) != ok ||
        nextState.flags != 2 || nextState.pendingEvents != 1 ||
        libera_gpu_verification_host_prepare(candidate, 0.375, 0.25, 2, &unchanged, &nextState) !=
            std::int32_t(Result::Busy) || unchanged != 123 ||
        libera_gpu_verification_host_claim(candidate, &cursor, &event) != ok || event.kind != 1 ||
        event.time != 0.125 || libera_gpu_verification_host_ack(candidate, &cursor) != ok ||
        libera_gpu_verification_host_prepare(candidate, 0.375, 0.25, 3, &descendant, &nextState) != ok ||
        nextState.pendingEvents != 2 ||
        libera_gpu_verification_host_claim(descendant, &cursor, &event) != ok || event.kind != 3 ||
        libera_gpu_verification_host_ack(descendant, &cursor) != ok ||
        libera_gpu_verification_host_claim(descendant, &cursor, &event) != ok || event.kind != 2 ||
        libera_gpu_verification_host_cancel(source) != ok ||
        libera_gpu_verification_host_ack(descendant, &cursor) != std::int32_t(Result::NotReady))
    {
        return 10; // Real normal-progress Host events, no GPU proof asserted.
    }
    if (libera_gpu_verification_host_release(source) != ok ||
        libera_gpu_verification_host_release(candidate) != ok ||
        libera_gpu_verification_host_release(descendant) != ok)
    {
        return 11;
    }
    // SYNTHETIC readback bytes exercise the native ABI/CPU consumer only.
    // These are not a GPU completion witness or actual engine Ribbon pixels.
    auto before = std::array<std::uint8_t, 2 * liberafx::gpu::kLbGpuParticleStrideBytes>{}, after = before;
    const auto put = [](auto& bytes, std::size_t offset, std::uint32_t value)
    {
        for (auto index = 0u; index < 4; ++index)
        {
            bytes[offset + index] = std::uint8_t(value >> (index * 8));
        }
    };
    for (auto slot = 0u; slot < 2; ++slot)
    {
        auto particle = liberafx::gpu::LbGpuParticleValues{{float(slot), 0, 0}, {}, {1, 1, 1, 1}, {1, 0}};
        particle.alive = true;
        liberafx::gpu::writeGpuParticle(after.data(), slot, particle);
    }
    const auto ids = std::array<std::uint32_t, 4>{1,0,2,0};
    const auto plan = std::array<std::uint32_t, 2>{1,1};
    receipt = {1,7,0,2,0,2,2,9,0};
    auto vertices = std::array<LiberaSpriteVertex, 4>{};
    auto indices = std::array<std::uint32_t, 6>{};
    auto vertexCount = std::uint32_t{}, indexCount = std::uint32_t{};
    vertices[0].r = 123;
    indices[0] = 42;
    if (libera_gpu_verification_host_create(0, 0, 1, &source, &sourceState) != ok ||
        libera_gpu_verification_host_prepare(source, 0.125, 0.125, 1, &candidate, &nextState) != ok ||
        libera_gpu_verification_topology_prepare(candidate, source, before.data(), after.data(), ids.data(),
            plan.data(), 2, 0, 2, 0, receipt.data()) != ok ||
        libera_gpu_verification_host_validate(candidate, source, 1, 0, receipt.data(), receipt.data(), 5) != ok ||
        libera_gpu_verification_topology_prepare(candidate, source, before.data(), after.data(), ids.data(),
            plan.data(), 2, 0, 2, 0, receipt.data()) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_ribbon_copy(candidate, vertices.data(), 1, indices.data(), 1,
            &vertexCount, &indexCount) != std::int32_t(Result::InsufficientWork) ||
        vertexCount != 4 || indexCount != 6 || vertices[0].r != 123 || indices[0] != 42 ||
        libera_gpu_verification_ribbon_copy(candidate, vertices.data(), 4, indices.data(), 6,
            &vertexCount, &indexCount) != ok || vertices[0].r != 1)
    {
        return 12;
    }
    auto wrongReceipt = receipt;
    ++wrongReceipt[7];
    if (libera_gpu_verification_host_validate(candidate, source, 1, 0,
            wrongReceipt.data(), wrongReceipt.data(), 5) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_cancel(source) != ok ||
        libera_gpu_verification_ribbon_copy(candidate, vertices.data(), 4, indices.data(), 6,
            &vertexCount, &indexCount) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_release(source) != ok ||
        libera_gpu_verification_host_release(candidate) != ok)
    {
        return 13;
    }
    // NEW CLOCK-ONLY control ABI. Synthetic bytes test validation only: they
    // are NOT actual asynchronous GPU acknowledgements, pixels or performance.
    auto expectedControl = std::array<std::uint32_t, 8>{7,0,9,0,2,5,0x3e000000u,2};
    auto control = std::array<std::uint32_t, 16>{
        1,1,1,7,0,1,0,1,2,9,0,5,0x3e000000u,2,9,0};
    if (libera_gpu_control_clock_abi_version() != 1 ||
        libera_gpu_verification_host_create(0,0,1,&source,&sourceState) != ok ||
        libera_gpu_verification_host_prepare(source,0.125,0.125,2,&candidate,&nextState) != ok ||
        libera_gpu_control_clock_validate(candidate,source,2,control.data(),expectedControl.data()) != ok ||
        libera_gpu_control_clock_validate(candidate,source,1,control.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady))
    {
        return 14;
    }
    for (const auto index : {0u,1u,2u,3u,4u,8u,9u,10u,11u,12u,13u,14u,15u})
    {
        auto bad = control;
        bad[index] ^= 1u;
        if (libera_gpu_control_clock_validate(candidate,source,2,bad.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady))
        {
            return 15;
        }
    }
    auto bad = control;
    bad[5] = 0; // A positive birth count cannot have zero last stable identity.
    if (libera_gpu_control_clock_validate(candidate,source,2,bad.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady))
    {
        return 17;
    }
    bad = control;
    bad[6] = 0x80000000u;
    if (libera_gpu_control_clock_validate(candidate,source,2,bad.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady) ||
        libera_gpu_control_clock_validate(candidate,source,2,nullptr,expectedControl.data()) !=
            std::int32_t(Result::InvalidArgument) ||
        libera_gpu_control_clock_validate(candidate,source,2,control.data(),nullptr) !=
            std::int32_t(Result::InvalidArgument))
    {
        return 18;
    }
    auto emptyControl = control;
    emptyControl[5] = emptyControl[6] = emptyControl[7] = 0;
    if (libera_gpu_control_clock_validate(candidate,source,2,emptyControl.data(),expectedControl.data()) != ok)
    {
        return 19; // A valid empty generation is not a failed execution.
    }
    for (const auto policy : {0u,257u,2u | (1u << 15u),2u | (9u << 11u)})
    {
        auto wrongExpected = expectedControl;
        auto wrongActual = control;
        wrongExpected[7] = wrongActual[13] = policy;
        if (libera_gpu_control_clock_validate(candidate,source,2,wrongActual.data(),wrongExpected.data()) !=
                std::int32_t(Result::NotReady))
        {
            return 20;
        }
    }
    bad = control;
    bad[7] = 3; // GPU-reported birth count beyond fixed capacity.
    if (libera_gpu_control_clock_validate(candidate,source,2,bad.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_cancel(source) != ok ||
        libera_gpu_control_clock_validate(candidate,source,2,control.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_release(source) != ok ||
        libera_gpu_verification_host_release(candidate) != ok ||
        libera_gpu_verification_host_create_events(1,&source,&sourceState) != ok ||
        libera_gpu_verification_host_prepare(source,0.125,0.125,2,&candidate,&nextState) != ok ||
        libera_gpu_control_clock_validate(candidate,source,2,control.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_release(source) != ok ||
        libera_gpu_verification_host_release(candidate) != ok)
    {
        return 16; // No lifecycle/particle event semantics silently weakened.
    }
    // Supplied noncanonical root UUID: real Host/VM, not clockFixture fallback.
    // ONLY the ABI packets are synthetic; no GPU acceptance is asserted.
    auto authored = liberafx::gpu::VerificationHostFrame::clockFixture().parentBytecode;
    authored[32 + 8 + 15] = 127; // NODE block: the node id's last byte.
    auto isolated = liberafx::gpu::VerificationHostFrame::Frame{};
    if (liberafx::gpu::VerificationHostFrame::createRootControl(authored.data(),authored.size(),isolated,1) !=
            Result::Ok || !isolated->rootControl())
    {
        return 21;
    }
    auto node = std::array<std::uint8_t,16>{};
    node[15] = 127;
    auto values = std::array<double,4>{};
    auto width = std::uint8_t{};
    auto preparedRoot = liberafx::gpu::VerificationHostFrame::Frame{};
    if (isolated->rootValue(node.data(),values.data(),width) != Result::Ok || width != 1 || values[0] != 0 ||
        liberafx::gpu::VerificationHostFrame::prepare(isolated,0.125,0.125,1,false,preparedRoot,2) != Result::Ok ||
        preparedRoot->rootValue(node.data(),values.data(),width) != Result::Ok || values[0] != 0.125 ||
        libera_gpu_control_root_abi_version() != 1 ||
        libera_gpu_control_root_create(authored.data(),std::uint32_t(authored.size()),1,&source,&sourceState) != ok ||
        sourceState.flags != 4 || sourceState.pendingEvents != 0 ||
        libera_gpu_verification_host_prepare(source,0.125,0.125,2,&candidate,&nextState) != ok ||
        nextState.flags != 4 ||
        libera_gpu_control_root_validate(candidate,source,2,control.data(),expectedControl.data()) != ok ||
        libera_gpu_control_clock_validate(candidate,source,2,control.data(),expectedControl.data()) !=
            std::int32_t(Result::NotReady))
    {
        return 22;
    }
    auto terminal = std::uint64_t{};
    auto endExpected = std::array<std::uint32_t,8>{7,0,10,0,5,6,0x3e000000u,2u|(1u<<15u)};
    auto endPacket = std::array<std::uint32_t,16>{
        1,1,1,7,0,1,0,0,5,10,0,6,0x3e000000u,2u|(1u<<15u),10,0};
    if (libera_gpu_verification_host_prepare_force(candidate,2,&terminal,&nextState) != ok ||
        nextState.flags != 5 || nextState.pendingEvents != 1 ||
        libera_gpu_control_root_validate(terminal,candidate,2,endPacket.data(),endExpected.data()) != ok ||
        libera_gpu_control_clock_validate(terminal,candidate,2,endPacket.data(),endExpected.data()) !=
            std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_claim(candidate,&cursor,&event) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_claim(terminal,&cursor,&event) != ok ||
        event.kind != 5 || event.instanceId != 0 || event.time != 0.125 || cursor.sequence != 1 ||
        libera_gpu_verification_host_claim(terminal,&wrongCursor,&event) != std::int32_t(Result::Busy) ||
        libera_gpu_verification_host_ack(terminal,&cursor) != ok ||
        libera_gpu_verification_host_ack(terminal,&cursor) != ok ||
        libera_gpu_verification_host_claim(terminal,&cursor,&event) != std::int32_t(Result::NotReady) ||
        libera_gpu_verification_host_release(terminal) != ok ||
        libera_gpu_verification_host_release(candidate) != ok ||
        libera_gpu_verification_host_release(source) != ok)
    {
        return 23; // Pull once; ACK replay is idempotent, event delivery is not.
    }
    auto rejectedBytes = authored;
    rejectedBytes[runtime_test_fixture::blockPayloadOffset(rejectedBytes,"TYPE")] ^= 1u; // No user callback descriptor or unknown node enters replay.
    if (libera_gpu_control_root_create(rejectedBytes.data(),std::uint32_t(rejectedBytes.size()),1,
            &unchanged,&sourceState) != std::int32_t(Result::NotReady) || unchanged != 123)
    {
        return 24;
    }
    return 0;
}
