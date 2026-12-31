using System;
using System.IO;
using System.Text;
using System.Globalization;

namespace LiberaFx.Unity.Tests
{
    public static class InteropContractTests
    {
        private static void Assert(bool condition)
        {
            if (!condition) throw new InvalidOperationException("LiberaFx native ABI contract failed.");
        }
        private static void Same<TOurs, TGenerated>() where TOurs : struct where TGenerated : struct
        {
            const System.Reflection.BindingFlags every = System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.Public |
                System.Reflection.BindingFlags.NonPublic;
            System.Reflection.FieldInfo[] ours = typeof(TOurs).GetFields(every), generated = typeof(TGenerated).GetFields(every);
            var same = ours.Length == generated.Length && System.Runtime.InteropServices.Marshal.SizeOf<TOurs>() ==
                System.Runtime.InteropServices.Marshal.SizeOf<TGenerated>();
            for (var index = 0; same && index < ours.Length; ++index)
                same = string.Equals(ours[index].Name, generated[index].Name, StringComparison.OrdinalIgnoreCase) &&
                    ours[index].FieldType == generated[index].FieldType &&
                    System.Runtime.InteropServices.Marshal.OffsetOf<TOurs>(ours[index].Name) ==
                    System.Runtime.InteropServices.Marshal.OffsetOf<TGenerated>(generated[index].Name);
            if (!same) throw new InvalidOperationException(typeof(TOurs).FullName + " is not " + typeof(TGenerated).FullName + ".");
        }
        private static string Required(string name) => Environment.GetEnvironmentVariable(name) is { Length: > 0 } path ? path
            : throw new InvalidOperationException($"Set {name}: the unity-interop suite of Tools/Select-Tests.py does.");

        private static void Main()
        {
            // The program checks everything; only Unity's menu item runs the contracts without fixtures (#305).
            foreach (var name in new[] { "LIBERAFX_UNITY_SPAWNABLE_FIXTURE", "LIBERAFX_UNITY_SPAWNABLE_PAYLOAD_FIXTURE",
                         "LIBERAFX_UNITY_GAMEIO_FIXTURE" }) Required(name);
            Run();
#if NET8_0
            VerifyInstanceGameIo(Required("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
            VerifyNames(Required("LIBERAFX_UNITY_GAMEIO_FIXTURE"), Required("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
            VerifyPreparedWorld(Required("LIBERAFX_EFFECT_WORLD_FIXTURE"));
            VerifyAnswers(Required("LIBERAFX_UNITY_GAMEIO_FIXTURE"), Required("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
#endif
            Console.WriteLine("LiberaFx POD layout, P/Invoke and allocation contracts passed.");
        }

#if NET8_0
        // #574: what a wrong call returns stays what it is.
        private static void VerifyAnswers(string gameIo, string directory)
        {
            var packages = new[] { gameIo, Path.Combine(directory, "InstanceGameIo.lfxp"), Required("LIBERAFX_EFFECT_WORLD_FIXTURE") };
            if (Environment.GetEnvironmentVariable("LIBERAFX_INTEROP_ANSWERS_ALL") is { Length: > 0 } every) File.WriteAllText(every, InteropAnswers.Table(packages, true));
            var table = InteropAnswers.Table(new[] { packages[1] }, false);
            if (Environment.GetEnvironmentVariable("LIBERAFX_INTEROP_ANSWERS") is { Length: > 0 } target) File.WriteAllText(target, table);
            var now = table.Split('\n');
            var kept = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "InteropAnswers.txt")).Replace("\r\n", "\n").Split('\n');
            for (var line = 0; line < Math.Max(now.Length, kept.Length); ++line)
                if (line >= now.Length || line >= kept.Length || now[line] != kept[line])
                    throw new InvalidOperationException($"InteropAnswers.txt line {line + 1}: a host answers in another way. Kept: " +
                        $"{(line < kept.Length ? kept[line] : "-")} Now: {(line < now.Length ? now[line] : "-")}");
            Console.WriteLine($"The answers to wrong calls are the kept ones ({now.Length} lines).");
        }

        private static unsafe void VerifyPreparedWorld(string path)
        {
            var options = new PreparedHostOptions { capacity = 2, preparationWorkers = 2, eventCapacity = 128, instructionBudget = 10000 };
            Assert(NativePreparedHostPool.Create(File.ReadAllBytes(path), options, out var pool) == NativeResult.Ok);
            using (pool)
            {
                Assert(pool.Acquire(out var first) == NativeResult.Ok);
                Assert(pool.Acquire(out var second) == NativeResult.Ok);
                Assert(pool.Acquire(out var excess) == NativeResult.InsufficientWork && excess == null);
                Assert(pool.Release() == NativeResult.Busy);
                using (first) using (second)
                {
                    Assert(LiberaNative.libera_effect_world_create(2, 0, out var world) == NativeResult.Ok);
                    try
                    {
                        var frames = new NativeEffectFrame[2];
                        for (var step = 0; step < 60; ++step)
                        {
                            frames[0] = new NativeEffectFrame { host = first.RuntimeHandle, time = step / 60d, delta = step == 0 ? 0 : 1d / 60 };
                            frames[1] = new NativeEffectFrame { host = second.RuntimeHandle, time = step / 60d, delta = step == 0 ? 0 : 1d / 60 };
                            fixed (NativeEffectFrame* data = frames)
                                Assert(LiberaNative.libera_effect_world_advance(world, data, 2, step == 0 ? 0 : 1d / 60) == NativeResult.Ok);
                            Assert(frames[0].result == NativeResult.Ok && frames[1].result == NativeResult.Ok);
                            Assert(first.GetTimeSnapshot(out var a) == NativeResult.Ok && second.GetTimeSnapshot(out var b) == NativeResult.Ok &&
                                a.realTime == b.realTime && a.effectTime == b.effectTime);
                        }
                    }
                    finally { Assert(LiberaNative.libera_effect_world_release(world) == NativeResult.Ok); }
                }
                Assert(pool.Acquire(out var recycled) == NativeResult.Ok);
                using (recycled) Assert(recycled.Advance(0, 0) == NativeResult.Ok);
            }
            Console.WriteLine("Managed prepared-host pooling and shared-frame P/Invoke passed.");
        }

        // #593: a call by name allocates nothing, and the hosts of one package share the texts of its events.
        private static void VerifyNames(string fixture, string directory)
        {
            Span<byte> room = stackalloc byte[LiberaFxPackageNames.TextRoom];
            foreach (var text in new[] { "", "Speed", "\u8272 \ud83c\udf86", "a\0b", new string('\u8272', 133), new string('x', 399), new string('x', 400), new string('x', 5000) })
                Assert(LiberaFxPackageNames.Text(text, room, Encoding.UTF8).Slice(0, Encoding.UTF8.GetByteCount(text) + 1)
                    .SequenceEqual(Encoding.UTF8.GetBytes(text + "\0")));

            // The known answers of Core/tests/Math/NameIdTests.cpp.
            Assert(new LiberaFxName("Speed").Id == 0xe24130f1123560a0 && new LiberaFxName("\u8272").Id == 0x8a50e21ba5d49f18 &&
                default(LiberaFxName).Id == 0 && new LiberaFxName("") == default && new LiberaFxName(null) == default && default(LiberaFxName).Text == "" &&
                new LiberaFxName(new string('x', 5000)) != new LiberaFxName(new string('x', 4999)));

            var package = File.ReadAllBytes(fixture);
            var number = new[] { 3d };
            var position = new LiberaFxName("position");
            var signal = new LiberaFxName("spawn");
            using (var host = new NativeSpawnableHost(package))
            using (var other = new NativeSpawnableHost(package))
            {
                Assert(host.Advance(0, 0) == NativeResult.Ok);
                Assert(Allocated(() => Assert(host.SetGameProperty("position", number) == NativeResult.Ok)) == 0);
                Assert(Allocated(() => Assert(host.SetGameProperty(position, number) == NativeResult.Ok && host.FireGameSignal(signal) == NativeResult.Ok)) == 0);
                Assert(host.GetGameProperty(position, out var byNumber) == NativeResult.Ok && host.GetGameProperty("position", out var byText) == NativeResult.Ok &&
                    byNumber.Length == 1 && byNumber[0] == 3 && byText[0] == 3);
                Assert(host.SetGameProperty(default(LiberaFxName), number) == NativeResult.NodeNotFound && host.SetGameProperty("", number) == NativeResult.NodeNotFound &&
                    host.FireGameSignal(position) == NativeResult.NodeNotFound && host.SetGameProperty((string)null, number) == NativeResult.InvalidArgument);
                Assert(Allocated(() => Assert(host.FireGameSignal("spawn") == NativeResult.Ok)) == 0);
                Assert(Allocated(() => Assert(host.FireGameSignal("no such name") == NativeResult.NodeNotFound)) == 0);
                Assert(Allocated(() => Assert(host.ClearGameProperty("position") == NativeResult.Ok)) == 0);
                Assert(host.GetGameIoPortName(2, out var first) == NativeResult.Ok && other.GetGameIoPortName(2, out var second) == NativeResult.Ok &&
                    first == "echo" && ReferenceEquals(first, second));
                Assert(Allocated(() => Assert(other.GetGameIoPortName(1, out var spawn) == NativeResult.Ok && spawn == "spawn")) == 0);
            }

            var container = File.ReadAllBytes(Path.Combine(directory, "InstanceGameIo.container"));
            using (var host = new NativeSpawnableHost(File.ReadAllBytes(Path.Combine(directory, "InstanceGameIo.lfxp"))))
            {
                Assert(host.Advance(0, 0) == NativeResult.Ok && host.FireGameSignal("spawn") == NativeResult.Ok);
                Assert(host.PopEvent(out var spawned) == NativeResult.Ok && spawned != null);
                var instance = spawned.InstanceId;
                Assert(host.GetInstanceTarget(container, instance, out var generation) == NativeResult.Ok);
                Assert(Allocated(() => Assert(host.SetInstanceProperty(generation, container, instance, "speed", number) == NativeResult.Ok)) == 0);
                Assert(Pong() == "pong" && ReferenceEquals(Pong(), Pong()));

                string Pong()
                {
                    Assert(host.FireInstanceSignal(generation, container, instance, "ping") == NativeResult.Ok);
                    Assert(host.PopGameIoEvent(out var sent) == NativeResult.Ok && sent != null);
                    return sent.Name;
                }
            }
        }

        // The bytes of 50 calls after the first ones; throws when it does not see a known allocation.
        private static long Allocated(Action call)
        {
            static long Bytes(Action measured)
            {
                for (var index = 0; index < 50; ++index) measured();
                var before = GC.GetAllocatedBytesForCurrentThread();
                for (var index = 0; index < 50; ++index) measured();
                return GC.GetAllocatedBytesForCurrentThread() - before;
            }
            Assert(Bytes(() => GC.KeepAlive(new byte[64])) >= 50 * 64);
            return Bytes(call);
        }

        private static void VerifyInstanceGameIo(string directory)
        {
            using var host = new NativeSpawnableHost(File.ReadAllBytes(Path.Combine(directory, "InstanceGameIo.lfxp")));
            var container = File.ReadAllBytes(Path.Combine(directory, "InstanceGameIo.container"));
            Assert(host.Advance(0, 0) == NativeResult.Ok && host.FireGameSignal("spawn") == NativeResult.Ok);
            Assert(host.PopEvent(out var spawned) == NativeResult.Ok && spawned != null && spawned.InstanceId != 0);
            Assert(host.GetInstanceTarget(container, spawned.InstanceId, out var generation) == NativeResult.Ok);
            Assert(host.SetInstanceProperty(generation, container, spawned.InstanceId, "speed", new[] { 17d }) == NativeResult.Ok);
            Assert(host.Advance(1, 1) == NativeResult.Ok &&
                host.GetInstanceProperty(generation, container, spawned.InstanceId, "result", out var values) == NativeResult.Ok &&
                values.Length == 1 && values[0] == 17);
            Assert(host.FireInstanceSignal(generation, container, spawned.InstanceId, "ping") == NativeResult.Ok &&
                host.PopGameIoEvent(out var signal) == NativeResult.Ok && signal != null &&
                signal.InstanceId == spawned.InstanceId && signal.Name == "pong");
            Assert(host.SetInstanceProperty(generation, container, spawned.InstanceId, "speed\0wrong", new[] { 5d }) ==
                NativeResult.InvalidArgument);
        }

#endif
#if UNITY_EDITOR
        [UnityEditor.MenuItem("LiberaFx/Verify native ABI contracts")]
#endif
        public static void Run()
        {
            NativeAbi.ValidateLayout();
            // The records that Unity has under names of its own, member by member.
            Same<NativeValue, LiberaFx.NativeValue>();
            Same<NativeLifetimeSample, LiberaFx.NativeLifetimeSample>();
            Same<AtlasFrame, NativeAtlasFrame>();
            Same<SpriteVertex, NativeSpriteVertex>();
            Same<EffectTimeSnapshot, NativeEffectTimeSnapshot>();
            Same<FixedStepInfo, NativeFixedStepInfo>();
            Same<CoordinateBasis, NativeCoordinateBasis>();
#if UNITY_5_3_OR_NEWER
            Same<LiberaFxTopologyStatus, NativeTopologyStatus>();
#endif
            var atlasResult = NativeInstance.SampleAtlas(-1, 4, 4, out var atlas);
            Assert(atlasResult == NativeResult.Ok && atlas.FrameIndex == 15 &&
                atlas.U == 0.75f && atlas.V == 0.75f && atlas.Width == 0.25f && atlas.Height == 0.25f);
            var quad = new SpriteVertex[4];
            Assert(NativeInstance.MakeQuad(in atlas, 2, 4, quad) == NativeResult.Ok &&
                quad[0].X == -1 && quad[0].Y == 2 && quad[2].X == 1 && quad[2].Y == -2);
            var fixture = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SPAWNABLE_FIXTURE");
            if (!string.IsNullOrEmpty(fixture)) VerifySpawnableHost(fixture);
            var payloadFixture = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SPAWNABLE_PAYLOAD_FIXTURE");
            if (!string.IsNullOrEmpty(payloadFixture)) VerifyPackagePayloadFixtures(payloadFixture);
            var gameIoFixture = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_GAMEIO_FIXTURE");
            if (!string.IsNullOrEmpty(gameIoFixture)) VerifyGameIoPortNames(gameIoFixture);
#if UNITY_EDITOR
            UnityEngine.Debug.Log("LiberaFx package interop and POD contracts passed.");
#endif
        }

        private static unsafe void VerifyGameIoPortNames(string fixture)
        {
            var packageBytes = File.ReadAllBytes(fixture);
            VerifyRawGameIoNameAbi(packageBytes);
            using (var host = new NativeSpawnableHost(packageBytes))
            {
                Assert(host.GetGameIoPortName(0, out var position) == NativeResult.Ok && position == "position");
                Assert(host.GetGameIoPortName(1, out var spawn) == NativeResult.Ok && spawn == "spawn");
                Assert(host.GetGameIoPortName(2, out var echo) == NativeResult.Ok && echo == "echo");
                Assert(host.GetGameIoPortName(3, out _) == NativeResult.InvalidArgument);

                Assert(host.SetGameProperty("position", new[] { 2.0 }) == NativeResult.Ok);
                Assert(host.Advance(0, 0) == NativeResult.Ok);
                var sawEcho = false;
                while (host.PopGameIoEvent(out var gameIoEvent) == NativeResult.Ok && gameIoEvent != null)
                    sawEcho |= gameIoEvent.PortIndex == 2 && gameIoEvent.Name == "echo" &&
                        gameIoEvent.Values[0] == 2.0;
                Assert(sawEcho);
            }
        }

        private static unsafe void VerifyRawGameIoNameAbi(byte[] packageBytes)
        {
            ulong host = 0;
            fixed (byte* package = packageBytes)
                Assert(LiberaNative.libera_spawnable_host_create(package, (ulong)packageBytes.LongLength,
                    32, 4 * 1024 * 1024, 128, 10000, out host) == NativeResult.Ok && host != 0);

            try
            {
                Assert(LiberaNative.libera_spawnable_host_copy_game_io_port_name(
                    host, 0, null, 0, out var required) == NativeResult.Ok && required == 8);

                Assert(LiberaNative.libera_spawnable_host_copy_game_io_port_name(
                    host, 0, null, 1, out var mismatchCount) == NativeResult.InvalidArgument &&
                    mismatchCount == 0);

                var shortBuffer = new byte[7];
                for (var index = 0; index < shortBuffer.Length; ++index) shortBuffer[index] = 0xa5;
                fixed (byte* destination = shortBuffer)
                    Assert(LiberaNative.libera_spawnable_host_copy_game_io_port_name(
                        host, 0, destination, (ulong)shortBuffer.Length, out var shortCount) ==
                        NativeResult.InsufficientWork && shortCount == 8);
                foreach (var value in shortBuffer) Assert(value == 0xa5);

                var exactBuffer = new byte[8];
                fixed (byte* destination = exactBuffer)
                    Assert(LiberaNative.libera_spawnable_host_copy_game_io_port_name(
                        host, 0, destination, (ulong)exactBuffer.Length, out var copied) ==
                        NativeResult.Ok && copied == 8);
                Assert(System.Text.Encoding.UTF8.GetString(exactBuffer) == "position");
                Assert(LiberaNative.libera_spawnable_host_copy_game_io_port_name(
                    host, 3, null, 0, out var invalidIndexCount) == NativeResult.InvalidArgument &&
                    invalidIndexCount == 0);

                var staleHost = host;
                Assert(LiberaNative.libera_spawnable_host_release(host) == NativeResult.Ok);
                host = 0;
                Assert(LiberaNative.libera_spawnable_host_copy_game_io_port_name(
                    staleHost, 0, null, 0, out var staleCount) == NativeResult.InvalidHandle &&
                    staleCount == 0);
            }
            finally
            {
                if (host != 0) LiberaNative.libera_spawnable_host_release(host);
            }
        }

        private static void VerifySpawnableHost(string fixture)
        {
            var folder = Path.GetDirectoryName(fixture);
            var bytes = File.ReadAllBytes(fixture);
            var identities = File.ReadAllBytes(Path.Combine(folder, "Fireworks.native-fixture"));
            Assert(identities.Length == 8 + 11 * 16);
            VerifyTemplatePayloads(bytes);
            VerifyTemplatePayloadBuffers(bytes);
            VerifyRootPayloads(bytes);
            foreach (var suffix in new[] { ".root.lfxp",
                         ".gpu-programs.lfxp", ".adapter.lfxp", ".adapter-gpu.lfxp" })
            {
                var additional = Path.ChangeExtension(fixture, suffix);
                if (File.Exists(additional)) VerifyRootPayloads(File.ReadAllBytes(additional));
            }
            using (var host = new NativeSpawnableHost(bytes))
            {
                Assert(host.Advance(0, 0) == NativeResult.Ok);
                Assert(host.GetActiveCount(out var active) == NativeResult.Ok && active == 1);
                Assert(host.PopEvent(out var started) == NativeResult.Ok &&
                    started != null && started.Kind == 1 && started.Time == 0 &&
                    started.ContainerId[0] == identities[24]);
                Assert(host.Advance(2, 1) == NativeResult.Ok);
                Assert(host.PopEvent(out var destroyed) == NativeResult.Ok && destroyed != null &&
                    destroyed.Kind == 3 && destroyed.Time == 2);
                Assert(host.PopEvent(out var stopped) == NativeResult.Ok && stopped != null &&
                    stopped.Kind == 2 && stopped.Time == 2);
                Assert(host.PopEvent(out var burst) == NativeResult.Ok && burst != null &&
                    burst.Kind == 1 && burst.Time == 2 && burst.ContainerId[0] == identities[104]);
                Assert(host.Advance(3.5, 1.5) == NativeResult.Ok);
                Assert(host.PopEvent(out var burstDestroyed) == NativeResult.Ok &&
                    burstDestroyed != null && burstDestroyed.Kind == 3 && burstDestroyed.Time == 3.5);
                Assert(host.PopEvent(out var burstStopped) == NativeResult.Ok &&
                    burstStopped != null && burstStopped.Kind == 2 && burstStopped.Time == 3.5);
                Assert(host.IsRootFinished(out var finished) == NativeResult.Ok && finished);
            }
            using (var host = new NativeSpawnableHost(bytes))
            {
                Assert(host.Advance(0, 0) == NativeResult.Ok);
                Assert(host.PopEvent(out var started) == NativeResult.Ok && started != null);
                Assert(host.Stop() == NativeResult.Ok);
                Assert(host.PopEvent(out var stopped) == NativeResult.Ok &&
                    stopped != null && stopped.Kind == 2);
            }
        }

        private static void VerifyTemplatePayloads(byte[] bytes)
        {
            byte[] owned = null;
            byte first = 0;
            using (var host = new NativeSpawnableHost(bytes))
            {
                Assert(host.GetTemplateCount(out var count) == NativeResult.Ok && count == 2);
                for (ulong index = 0; index < count; ++index)
                {
                    Assert(host.GetTemplateId(index, out var id) == NativeResult.Ok);
                    Assert(host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.RenderConfiguration,
                        out var render) == NativeResult.Ok && render.Length > 0);
                    Assert(System.Text.Encoding.ASCII.GetString(render, 0, 4) == "LFDR");
                    first = render[0];
                    render[0] ^= 0xff;
                    Assert(host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.RenderConfiguration,
                        out owned) == NativeResult.Ok && owned[0] == first);
                    Assert(host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.Gpu,
                        out var gpu) == NativeResult.Ok && gpu.Length == 0);
                    Assert(host.GetTemplatePayload(id, (SpawnableTemplatePayloadKind)99, out _) ==
                        NativeResult.InvalidArgument);
                }
                Assert(host.GetTemplateId(count, out _) == NativeResult.InvalidArgument);
                Assert(host.GetTemplatePayload(new byte[15], SpawnableTemplatePayloadKind.RenderConfiguration,
                    out _) == NativeResult.InvalidArgument);
                Assert(host.GetTemplatePayload(new byte[16], SpawnableTemplatePayloadKind.RenderConfiguration,
                    out _) == NativeResult.NodeNotFound);
                Assert(host.Stop() == NativeResult.Ok);
                Assert(host.GetTemplateId(0, out var stoppedId) == NativeResult.Ok &&
                    host.GetTemplatePayload(stoppedId, SpawnableTemplatePayloadKind.RenderConfiguration,
                        out _) == NativeResult.Ok);
            }
            Assert(owned != null && owned[0] == first);
        }

        private static unsafe void VerifyTemplatePayloadBuffers(byte[] bytes)
        {
            ulong host;
            fixed (byte* source = bytes)
                Assert(LiberaNative.libera_spawnable_host_create(source, (ulong)bytes.Length,
                    32, 4 * 1024 * 1024, 128, 10000, out host) == NativeResult.Ok);
            try
            {
                var id = new byte[16];
                fixed (byte* container = id)
                {
                    Assert(LiberaNative.libera_spawnable_host_template_id(host, 0, container) == NativeResult.Ok);
                    Assert(LiberaNative.libera_spawnable_host_copy_template_payload(host, container,
                        (uint)SpawnableTemplatePayloadKind.RenderConfiguration, null, 0, out var required) ==
                        NativeResult.Ok && required > 1);
                    var buffer = new byte[checked((int)required)];
                    for (var index = 0; index < buffer.Length; ++index) buffer[index] = 0x5a;
                    fixed (byte* destination = buffer)
                    {
                        Assert(LiberaNative.libera_spawnable_host_copy_template_payload(host, container,
                            (uint)SpawnableTemplatePayloadKind.RenderConfiguration, destination, required - 1,
                            out var actual) == NativeResult.InsufficientWork && actual == required);
                        foreach (var value in buffer) Assert(value == 0x5a);
                        Assert(LiberaNative.libera_spawnable_host_copy_template_payload(host, container,
                            (uint)SpawnableTemplatePayloadKind.RenderConfiguration, destination, required,
                            out actual) == NativeResult.Ok && actual == required && buffer[0] == 'L');
                    }
                    Assert(LiberaNative.libera_spawnable_host_copy_template_payload(host, container,
                        (uint)SpawnableTemplatePayloadKind.RenderConfiguration, null, 1, out var invalidCount) ==
                        NativeResult.InvalidArgument && invalidCount == 0);
                }
            }
            finally { Assert(LiberaNative.libera_spawnable_host_release(host) == NativeResult.Ok); }
            Assert(LiberaNative.libera_spawnable_host_template_count(host, out var staleCount) ==
                NativeResult.InvalidHandle && staleCount == 0);
        }

        private static void VerifyPackagePayloadFixtures(string fixture)
        {
            VerifyPackagePayloads(File.ReadAllBytes(fixture));
            foreach (var suffix in new[] { ".gpu-programs.lfxp",
                         ".adapter.lfxp", ".adapter-gpu.lfxp", ".gpu.lfxp" })
            {
                var additional = Path.ChangeExtension(fixture, suffix);
                if (File.Exists(additional)) VerifyPackagePayloads(File.ReadAllBytes(additional));
            }
        }

        // A scope without GPU work has no block.
        private static bool IsGpuBlockOrEmpty(byte[] bytes) =>
            bytes.Length == 0 || (bytes.Length >= 32 && System.Text.Encoding.ASCII.GetString(bytes, 0, 4) == "LFGE");

        private static unsafe void VerifyPackagePayloads(byte[] bytes)
        {
            using (var host = new NativeSpawnableHost(bytes))
            {
                Assert(host.GetTemplateCount(out var count) == NativeResult.Ok && count > 0);
                for (ulong index = 0; index < count; ++index)
                {
                    Assert(host.GetTemplateId(index, out var id) == NativeResult.Ok);
                    Assert(host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.Gpu, out var gpu) == NativeResult.Ok);
                    Assert(IsGpuBlockOrEmpty(gpu));
                }
                Assert(host.GetRootPayload(SpawnableTemplatePayloadKind.Gpu, out var rootGpu) == NativeResult.Ok);
                Assert(IsGpuBlockOrEmpty(rootGpu));
            }

            ulong handle;
            fixed (byte* source = bytes)
                Assert(LiberaNative.libera_spawnable_host_create(source, (ulong)bytes.Length,
                    32, 4 * 1024 * 1024, 128, 10000, out handle) == NativeResult.Ok);
            try
            {
                var id = new byte[16];
                fixed (byte* container = id)
                {
                    Assert(LiberaNative.libera_spawnable_host_template_id(handle, 0, container) == NativeResult.Ok);
                    Assert(LiberaNative.libera_spawnable_host_copy_template_payload(handle, container,
                        (uint)SpawnableTemplatePayloadKind.Gpu, null, 0, out var required) == NativeResult.Ok);
                    if (required != 0)
                    {
                        var copied = new byte[checked((int)required)];
                        fixed (byte* destination = copied)
                            Assert(LiberaNative.libera_spawnable_host_copy_template_payload(handle, container,
                                (uint)SpawnableTemplatePayloadKind.Gpu, destination, required,
                                out var actual) == NativeResult.Ok && actual == required && IsGpuBlockOrEmpty(copied));
                    }
                }
                Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                    (uint)SpawnableTemplatePayloadKind.Gpu, null, 0, out var rootRequired) == NativeResult.Ok);
                if (rootRequired != 0)
                {
                    var copiedRoot = new byte[checked((int)rootRequired)];
                    fixed (byte* destination = copiedRoot)
                        Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                            (uint)SpawnableTemplatePayloadKind.Gpu, destination, rootRequired,
                            out var actual) == NativeResult.Ok && actual == rootRequired && IsGpuBlockOrEmpty(copiedRoot));
                }
            }
            finally { Assert(LiberaNative.libera_spawnable_host_release(handle) == NativeResult.Ok); }
        }

        private static unsafe void VerifyRootPayloads(byte[] bytes)
        {
            using (var host = new NativeSpawnableHost(bytes))
            {
                foreach (var kind in new[] { SpawnableTemplatePayloadKind.RenderConfiguration,
                    SpawnableTemplatePayloadKind.Gpu })
                {
                    Assert(host.GetRootPayload(kind, out var owned) == NativeResult.Ok);
                    Assert(kind == SpawnableTemplatePayloadKind.Gpu ? IsGpuBlockOrEmpty(owned) : owned.Length > 0 && owned[0] == 'L');
                    if (owned.Length == 0) continue;
                    var first = owned[0];
                    owned[0] ^= 0xff;
                    Assert(host.GetRootPayload(kind, out var second) == NativeResult.Ok && second[0] == first);
                }
                Assert(host.GetRootPayload((SpawnableTemplatePayloadKind)99, out _) == NativeResult.InvalidArgument);
                Assert(host.Stop() == NativeResult.Ok &&
                    host.GetRootPayload((uint)SpawnableTemplatePayloadKind.RenderConfiguration, out var stopped) ==
                    NativeResult.Ok && stopped[0] == 'L');
            }
            ulong handle;
            fixed (byte* source = bytes)
                Assert(LiberaNative.libera_spawnable_host_create(source, (ulong)bytes.Length,
                    32, 4 * 1024 * 1024, 128, 10000, out handle) == NativeResult.Ok);
            var buffer = new byte[1];
            try
            {
                Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                    (uint)SpawnableTemplatePayloadKind.RenderConfiguration, null, 0, out var size) == NativeResult.Ok);
                if (size > 0)
                {
                    buffer = new byte[checked((int)size)];
                    for (var index = 0; index < buffer.Length; ++index) buffer[index] = 0x5a;
                    fixed (byte* destination = buffer)
                    {
                        Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                            (uint)SpawnableTemplatePayloadKind.RenderConfiguration, destination, size - 1, out var actual) ==
                            NativeResult.InsufficientWork && actual == size);
                        foreach (var value in buffer) Assert(value == 0x5a);
                        Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                            (uint)SpawnableTemplatePayloadKind.RenderConfiguration, destination, size, out actual) ==
                            NativeResult.Ok && actual == size && buffer[0] == 'L');
                    }
                }
                Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                    (uint)SpawnableTemplatePayloadKind.RenderConfiguration, null, 1, out var invalid) ==
                    NativeResult.InvalidArgument && invalid == 0);
            }
            finally { Assert(LiberaNative.libera_spawnable_host_release(handle) == NativeResult.Ok); }
            Assert(LiberaNative.libera_spawnable_host_copy_root_payload(handle,
                (uint)SpawnableTemplatePayloadKind.RenderConfiguration, null, 0, out var stale) ==
                NativeResult.InvalidHandle && stale == 0);
            Assert(buffer.Length > 0 && buffer[0] == 'L');
        }
    }
}
