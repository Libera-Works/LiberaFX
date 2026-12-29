using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Preview;

/// <summary>#300: a renderer whose material each effect keeps for itself, and Core's reason (the engines report the same).</summary>
public sealed record MaterialMergeRow(Guid NodeId, string Name, string Reason);

/// <summary>
/// #300 (docs/design/shared-materials.md, section 6): the Sprite, Model and Decal Renderers of a package whose draws cannot
/// merge with other effects, read through Core (draw::Draw::unmerged), so the editor and the engines say the same.
/// </summary>
public static class MaterialMergeReport
{
    private const uint UnmergedString = 6; // LIBERA_DRAW_STRING_UNMERGED

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    private struct DescriptionInfo
    {
        public uint StructSize, DrawCount;
    }

    // The leading members of LiberaDrawInfo (Core writes only what fits).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct DrawInfo
    {
        public uint StructSize, Kind;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] NodeId;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Describe(byte[] json, ulong byteCount, uint includePreview, uint featureLevel, out IntPtr description, byte[] message, ulong capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void Destroy(IntPtr description);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Info(IntPtr description, ref DescriptionInfo info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Draw(IntPtr description, uint draw, ref DrawInfo info);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int DrawString(IntPtr description, uint draw, uint which, byte[]? destination, ulong capacity, out ulong byteCount);

    public static IReadOnlyList<MaterialMergeRow> Read(SpawnableGroupPackage package, string nativeLibrary,
        IReadOnlyDictionary<Guid, string> names)
    {
        var rows = new List<MaterialMergeRow>();
        var library = NativeLibrary.Load(nativeLibrary);
        try
        {
            T Function<T>(string name) where T : Delegate =>
                Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var describe = Function<Describe>("libera_render_describe");
            var destroy = Function<Destroy>("libera_render_description_destroy");
            var info = Function<Info>("libera_render_description_info");
            var draw = Function<Draw>("libera_render_description_draw");
            var text = Function<DrawString>("libera_render_description_draw_string");
            foreach (var configuration in package.Templates.Select(template => template.RenderConfiguration).Prepend(package.RootRenderConfiguration).Select(SpawnableGroupPackageBinary.DrawBlock))
            {
                if (configuration.Length == 0) continue;
                var message = new byte[512];
                if (describe(configuration, (ulong)configuration.Length, 0, 0, out var description, message, (ulong)message.Length) != 0)
                    throw new InvalidOperationException("Core rejected a render configuration: " +
                        Encoding.UTF8.GetString(message, 0, Math.Max(0, Array.IndexOf(message, (byte)0))));
                try
                {
                    var scope = new DescriptionInfo { StructSize = (uint)Marshal.SizeOf<DescriptionInfo>() };
                    if (info(description, ref scope) != 0) continue;
                    for (var index = 0u; index < scope.DrawCount; ++index)
                    {
                        _ = text(description, index, UnmergedString, null, 0, out var count);
                        if (count == 0) continue;
                        var reason = new byte[count];
                        var item = new DrawInfo { StructSize = (uint)Marshal.SizeOf<DrawInfo>(), NodeId = new byte[16] };
                        if (text(description, index, UnmergedString, reason, count, out _) != 0 || draw(description, index, ref item) != 0) continue;
                        var id = new Guid(item.NodeId, bigEndian: true);
                        rows.Add(new(id, names.GetValueOrDefault(id) ?? id.ToString("D"), Encoding.UTF8.GetString(reason)));
                    }
                }
                finally
                {
                    destroy(description);
                }
            }
        }
        finally
        {
            NativeLibrary.Free(library);
        }
        return rows;
    }
}
