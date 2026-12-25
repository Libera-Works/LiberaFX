using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139: package metadata read by the Core loader (liberafx/Package.h), so Unity keeps no header parser.
    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    internal unsafe struct NativePackageInfo
    {
        public uint structSize, packageVersion, templateCount, gameIoPortCount, flags, targetEngineLength;
        public fixed byte targetEngine[68];
        public fixed byte assetId[16];
        public uint dependencyCount; // #203
        public uint softLibraryCount, missingLibraryCount; // #215
    }

    // #424 (liberafx/Package.h): one root Game I/O port.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativePackageGameIoPort
    {
        internal const byte Color = 1, Bool = 2, World = 4, SignalValue = 8, Settable = 16; // LIBERA_GAME_IO_PORT_*
        public uint structSize;
        public byte kind, width, flags, reserved;
        public fixed double initial[16];
        public uint nameLength;
        public fixed byte name[132];
    }

    // #215 (liberafx/Package.h): a soft Point Set library file's header.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeLibraryInfo
    {
        public uint structSize;
        public byte kind, pointKind, reserved0, reserved1;
        public fixed byte id[16];
        public fixed byte key[16];
        public ulong revision;
        public uint nameLength;
        public fixed byte name[1028];
        public uint outputLength; // #244
        public fixed byte output[1028];
    }

    // #203 (liberafx/Package.h): one entry of a package's dependency table.
    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    internal unsafe struct NativePackageDependency
    {
        public uint structSize;
        public byte kind, strength, category, reserved;
        public fixed byte id[16];
        public uint nameLength;
        public fixed byte name[516];
    }

    public enum LiberaFxDependencyKind : byte { EmbeddedEffect = 1, Resource = 2, Read = 3, Publish = 4, Library = 5 }
    public enum LiberaFxDependencyStrength : byte { Hard = 0, Soft = 1, Copy = 2 }
    public enum LiberaFxDependencyChannel : byte { None = 0, Particles = 1, Fields = 2, Fluids = 3, Game = 4, Points = 5 }

    /// <summary>#203: what a package's effect references (embedded effects, resources), reads and publishes.</summary>
    public readonly struct LiberaFxPackageDependency
    {
        internal LiberaFxPackageDependency(LiberaFxDependencyKind kind, LiberaFxDependencyStrength strength,
            LiberaFxDependencyChannel channel, Guid id, string name)
        {
            Kind = kind; Strength = strength; Channel = channel; Id = id; Name = name;
        }

        public LiberaFxDependencyKind Kind { get; }
        public LiberaFxDependencyStrength Strength { get; }
        /// <summary>The channel a read or publish uses (Points: a shared Point Set name, #201).</summary>
        public LiberaFxDependencyChannel Channel { get; }
        /// <summary>The asset, resource or shared name registry id; empty for a channel tag or a path fallback.</summary>
        public Guid Id { get; }
        /// <summary>A channel's tag or a reference's display name.</summary>
        public string Name { get; }
    }

    /// <summary>What a compiled .lfxp package says about itself.</summary>
    public readonly struct LiberaFxPackageInfo
    {
        internal LiberaFxPackageInfo(uint version, uint templates, uint ports, uint flags, string engine, uint dependencies,
            uint softLibraries = 0, uint missingLibraries = 0, Guid assetId = default)
        {
            PackageVersion = version; TemplateCount = templates; GameIoPortCount = ports; Flags = flags; TargetEngine = engine;
            DependencyCount = dependencies; SoftLibraryCount = softLibraries; MissingLibraryCount = missingLibraries; AssetId = assetId;
        }

        /// <summary>#141: the saved effect the package was exported from; Guid.Empty for a project that was never saved.</summary>
        public Guid AssetId { get; }

        /// <summary>#215: the package's soft Point Set libraries, and how many are not registered now (it starts at 0).</summary>
        public uint SoftLibraryCount { get; }
        public uint MissingLibraryCount { get; }

        /// <summary>#203: entries of the package's dependency table (<see cref="LiberaFxPackage.ReadDependencies"/>).</summary>
        public uint DependencyCount { get; }

        public uint PackageVersion { get; }
        /// <summary>Child templates (the root is not counted).</summary>
        public uint TemplateCount { get; }
        public uint GameIoPortCount { get; }
        /// <summary>LIBERA_PACKAGE_* bits (auto destroy when idle, deferred signals, On Start, On Destroy, root emission keep-alive).</summary>
        public uint Flags { get; }
        public bool AutoDestroyWhenIdle => (Flags & 1u) != 0;
        /// <summary>The root stays alive while its emission can continue (LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE).</summary>
        public bool RootEmissionKeepAlive => (Flags & (1u << 4)) != 0;
        /// <summary>#290: every GPU particle at the root has a known longest lifetime, so Finish and the automatic end can wait for it.</summary>
        public bool RootGpuLifetimeKnown => (Flags & (1u << 5)) != 0;
        /// <summary>The engine the package was exported for ("" when not engine-specific).</summary>
        public string TargetEngine { get; }
    }

    public static partial class LiberaFxPackage
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_read_info")]
        private static extern unsafe NativeResult ReadInfo(byte* bytes, ulong count, NativePackageInfo* info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_seed_source")]
        private static extern unsafe NativeResult ReadSeedSource(byte* bytes, ulong count, uint* source, byte* takesShared, byte* takesTrulyRandom);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_read_needs")]
        private static extern unsafe NativeResult ReadNeeds(byte* bytes, ulong count, byte* renderer, uint* needs);

        /// <summary>#391: what the package needs of a renderer ("urp"), as LIBERA_PACKAGE_NEEDS_* bits; 0 when it is no package.</summary>
        internal static unsafe uint ReadNeeds(byte[] bytes, string renderer)
        {
            if (bytes == null || bytes.Length == 0) return 0;
            uint needs = 0;
            fixed (byte* data = bytes)
            fixed (byte* id = Encoding.UTF8.GetBytes(renderer + "\0"))
                return ReadNeeds(data, (ulong)bytes.LongLength, id, &needs) == NativeResult.Ok ? needs : 0;
        }
        internal const uint SeedShared = 1, SeedTrulyRandom = 2; // LIBERA_SEED_*

        /// <summary>#416: where the seed of a play comes from when the placed effect sets none; false when it is no package.</summary>
        internal static unsafe bool ReadSeedSource(byte[] bytes, out uint source, out bool takesShared, out bool takesTrulyRandom)
        {
            uint from = 0;
            byte takes = 0, takesRandom = 0;
            NativeResult result;
            fixed (byte* data = bytes) result = ReadSeedSource(data, (ulong)bytes.Length, &from, &takes, &takesRandom);
            source = from;
            takesShared = takes != 0;
            takesTrulyRandom = takesRandom != 0;
            return result == NativeResult.Ok;
        }
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_read_dependency")]
        private static extern unsafe NativeResult ReadDependency(byte* bytes, ulong count, uint index, NativePackageDependency* dependency);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_read_game_io_port")]
        private static extern unsafe NativeResult ReadGameIoPort(byte* bytes, ulong count, uint index, NativePackageGameIoPort* port);

        /// <summary>#424: the Signals and properties of a package, read without a playing effect; empty when it is none.</summary>
        public static unsafe List<LiberaFxGameIoPort> ReadGameIoPorts(byte[] bytes)
        {
            var ports = new List<LiberaFxGameIoPort>();
            if (bytes == null || bytes.Length == 0) return ports;
            fixed (byte* data = bytes)
            {
                for (var index = 0u; ; ++index)
                {
                    var entry = new NativePackageGameIoPort { structSize = (uint)sizeof(NativePackageGameIoPort) };
                    if (ReadGameIoPort(data, (ulong)bytes.LongLength, index, &entry) != NativeResult.Ok) return ports;
                    var name = Encoding.UTF8.GetString(entry.name, (int)Math.Min(entry.nameLength, 131u));
                    // The value or the position of the Signal of this name, not a property of the game.
                    if (ports.Count != 0 && ports[ports.Count - 1] is var last && last.Name == name && last.IsSignal)
                    {
                        if (last.Width == 0 && (entry.flags & NativePackageGameIoPort.SignalValue) != 0)
                            ports[ports.Count - 1] = new LiberaFxGameIoPort(name, last.Kind, entry.width, (entry.flags & NativePackageGameIoPort.Color) != 0, false, null);
                        continue;
                    }
                    double[] initial = null;
                    if ((entry.flags & NativePackageGameIoPort.Settable) != 0)
                    {
                        initial = new double[entry.width];
                        for (var lane = 0; lane < initial.Length; ++lane) initial[lane] = entry.initial[lane];
                    }
                    ports.Add(new LiberaFxGameIoPort(name, (LiberaFxGameIoPortKind)entry.kind, entry.width, (entry.flags & NativePackageGameIoPort.Color) != 0,
                        (entry.flags & NativePackageGameIoPort.Bool) != 0, initial));
                }
            }
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_library_read_info")]
        private static extern unsafe NativeResult ReadLibraryInfo(byte* bytes, ulong count, NativeLibraryInfo* info);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_library_register")]
        private static extern unsafe NativeResult RegisterLibrary(byte* bytes, ulong count, byte* key);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_library_unregister")]
        private static extern unsafe NativeResult UnregisterLibrary(byte* key);

        /// <summary>#215: a .lfxpts file's library id, name and revision; false when it is not a library file.</summary>
        public static bool ReadLibrary(byte[] bytes, out Guid id, out string name, out long revision) =>
            ReadLibrary(bytes, out id, out name, out revision, out _, out _);

        /// <summary>#244: also the Point Set Output the file holds and its point kind (1 points, 2 a curve).</summary>
        public static unsafe bool ReadLibrary(byte[] bytes, out Guid id, out string name, out long revision, out string output, out int pointKind)
        {
            id = Guid.Empty; name = ""; revision = 0; output = ""; pointKind = 0;
            if (bytes == null || bytes.Length == 0) return false;
            var info = new NativeLibraryInfo { structSize = (uint)sizeof(NativeLibraryInfo) };
            NativeResult result;
            fixed (byte* data = bytes) result = ReadLibraryInfo(data, (ulong)bytes.LongLength, &info);
            if (result != NativeResult.Ok) return false;
            var raw = new byte[16];
            for (var i = 0; i < 16; ++i) raw[i] = info.id[i];
            Array.Reverse(raw, 0, 4); Array.Reverse(raw, 4, 2); Array.Reverse(raw, 6, 2);
            id = new Guid(raw);
            name = Encoding.UTF8.GetString(info.name, (int)Math.Min(info.nameLength, 1024u));
            revision = (long)info.revision;
            output = Encoding.UTF8.GetString(info.output, (int)Math.Min(info.outputLength, 1024u));
            pointKind = info.pointKind;
            return true;
        }

        /// <summary>#215: registers a .lfxpts file's content (counted); returns its content key, or null when refused.</summary>
        public static unsafe byte[] RegisterLibrary(byte[] bytes)
        {
            if (bytes == null || bytes.Length == 0) return null;
            var key = new byte[16];
            NativeResult result;
            fixed (byte* data = bytes) fixed (byte* output = key) result = RegisterLibrary(data, (ulong)bytes.LongLength, output);
            return result == NativeResult.Ok ? key : null;
        }

        /// <summary>#215: undoes one registration.</summary>
        public static unsafe void UnregisterLibrary(byte[] key)
        {
            if (key == null || key.Length != 16) return;
            fixed (byte* data = key) UnregisterLibrary(data);
        }

        /// <summary>Reads a package's metadata; throws when the bytes are not a loadable .lfxp package.</summary>
        public static unsafe LiberaFxPackageInfo ReadInfo(byte[] bytes)
        {
            if (bytes == null) throw new ArgumentNullException(nameof(bytes));
            var info = new NativePackageInfo { structSize = (uint)sizeof(NativePackageInfo) };
            NativeResult result;
            fixed (byte* data = bytes) result = ReadInfo(data, (ulong)bytes.LongLength, &info);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("liberafx_native refused the package: " + result);
            var length = (int)Math.Min(info.targetEngineLength, 67u);
            var engine = length == 0 ? "" : Encoding.UTF8.GetString(info.targetEngine, length);
            // Big-endian GUID bytes.
            var id = new byte[16];
            for (var i = 0; i < 16; ++i) id[i] = info.assetId[i];
            Array.Reverse(id, 0, 4); Array.Reverse(id, 4, 2); Array.Reverse(id, 6, 2);
            return new LiberaFxPackageInfo(info.packageVersion, info.templateCount, info.gameIoPortCount, info.flags, engine,
                info.dependencyCount, info.softLibraryCount, info.missingLibraryCount, new Guid(id));
        }

        /// <summary>#203: the package's dependency table; throws when the bytes are not a loadable .lfxp package.</summary>
        public static unsafe IReadOnlyList<LiberaFxPackageDependency> ReadDependencies(byte[] bytes)
        {
            var info = ReadInfo(bytes);
            var list = new List<LiberaFxPackageDependency>((int)info.DependencyCount);
            for (var index = 0u; index < info.DependencyCount; ++index)
            {
                var entry = new NativePackageDependency { structSize = (uint)sizeof(NativePackageDependency) };
                NativeResult result;
                fixed (byte* data = bytes) result = ReadDependency(data, (ulong)bytes.LongLength, index, &entry);
                if (result != NativeResult.Ok) throw new InvalidOperationException("liberafx_native refused dependency " + index + ": " + result);
                var id = new byte[16];
                for (var i = 0; i < 16; ++i) id[i] = entry.id[i];
                // Big-endian GUID bytes, as the editor writes them.
                Array.Reverse(id, 0, 4); Array.Reverse(id, 4, 2); Array.Reverse(id, 6, 2);
                var name = Encoding.UTF8.GetString(entry.name, (int)Math.Min(entry.nameLength, 515u));
                list.Add(new LiberaFxPackageDependency((LiberaFxDependencyKind)entry.kind, (LiberaFxDependencyStrength)entry.strength,
                    (LiberaFxDependencyChannel)entry.category, new Guid(id), name));
            }
            return list;
        }

        /// <summary>#203: one line naming what the package depends on ("" when its table is empty).</summary>
        public static string DescribeDependencies(IReadOnlyList<LiberaFxPackageDependency> dependencies)
        {
            if (dependencies == null || dependencies.Count == 0) return "";
            int embedded = 0, resources = 0, libraries = 0;
            var reads = new List<string>();
            var publishes = new List<string>();
            foreach (var item in dependencies)
            {
                if (item.Kind == LiberaFxDependencyKind.EmbeddedEffect) ++embedded;
                else if (item.Kind == LiberaFxDependencyKind.Resource) ++resources;
                else if (item.Kind == LiberaFxDependencyKind.Library) ++libraries;
                else (item.Kind == LiberaFxDependencyKind.Read ? reads : publishes).Add(item.Channel.ToString().ToLowerInvariant() + " " + item.Name);
            }
            return $"depends on {dependencies.Count}: {embedded} embedded effect(s), {resources} resource(s), {libraries} library asset(s); " +
                   $"reads [{string.Join(", ", reads)}]; publishes [{string.Join(", ", publishes)}]";
        }
    }
}
