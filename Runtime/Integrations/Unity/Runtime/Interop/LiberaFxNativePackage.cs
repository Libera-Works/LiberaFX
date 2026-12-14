using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139: package metadata read by the Core loader (liberafx/LbInteropPackage.h), so Unity keeps no header parser.
    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    internal unsafe struct NativePackageInfo
    {
        public uint structSize, packageVersion, templateCount, gameIoPortCount, flags, targetEngineLength;
        public fixed byte targetEngine[68];
    }

    /// <summary>What a compiled .lfxp package says about itself.</summary>
    public readonly struct LiberaFxPackageInfo
    {
        internal LiberaFxPackageInfo(uint version, uint templates, uint ports, uint flags, string engine)
        {
            PackageVersion = version; TemplateCount = templates; GameIoPortCount = ports; Flags = flags; TargetEngine = engine;
        }

        public uint PackageVersion { get; }
        /// <summary>Child templates (the root is not counted).</summary>
        public uint TemplateCount { get; }
        public uint GameIoPortCount { get; }
        /// <summary>LIBERA_PACKAGE_* bits (auto destroy when idle, deferred signals, On Start, On Destroy, root emission keep-alive).</summary>
        public uint Flags { get; }
        public bool AutoDestroyWhenIdle => (Flags & 1u) != 0;
        /// <summary>The root stays alive while its emission can continue (LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE).</summary>
        public bool RootEmissionKeepAlive => (Flags & (1u << 4)) != 0;
        /// <summary>The engine the package was exported for ("" when not engine-specific).</summary>
        public string TargetEngine { get; }
    }

    public static class LiberaFxPackage
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_read_info")]
        private static extern unsafe NativeResult ReadInfo(byte* bytes, ulong count, NativePackageInfo* info);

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
            return new LiberaFxPackageInfo(info.packageVersion, info.templateCount, info.gameIoPortCount, info.flags, engine);
        }
    }
}
