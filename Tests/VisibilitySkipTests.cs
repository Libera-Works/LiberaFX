using System.Runtime.InteropServices;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #135 (docs/design/sort-order.md §4): the draw visibility tracker through the C ABI the engines use. Counts of
// built and skipped render data builds: grace frames, immediate resume, thinned refresh builds, debug switch.
internal static class VisibilitySkipTests
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Counters
    {
        public ulong Built;
        public ulong Skipped;
        public uint UnseenFrames;
        public uint State;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Create(out ulong tracker);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Release(ulong tracker);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Update(ulong tracker, ulong draw, byte seen, out byte build);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int BeginFrame(ulong tracker, ulong frame, byte enabled);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Read(ulong tracker, ulong draw, out Counters counters);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Totals(ulong tracker, out Counters counters);

    public static void Run()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_draw_visibility_create");
        var release = Export<Release>("libera_draw_visibility_release");
        var update = Export<Update>("libera_draw_visibility_update");
        var beginFrame = Export<BeginFrame>("libera_draw_visibility_begin_frame");
        var read = Export<Read>("libera_draw_visibility_counters");
        var totals = Export<Totals>("libera_draw_visibility_totals");
        if (Marshal.SizeOf<Counters>() != 24) throw new Exception("LiberaDrawVisibilityCounters must be 24 bytes.");

        Require(create(out var tracker) == 0 && tracker != 0, "create failed");
        var number = 0ul;
        var skips = (byte)1;
        bool Frame(ulong draw, bool seen)
        {
            Require(beginFrame(tracker, ++number, skips) == 0, "begin_frame failed");
            Require(update(tracker, draw, seen ? (byte)1 : (byte)0, out var build) == 0, "update failed");
            return build == 1;
        }
        Counters Of(ulong draw)
        {
            Require(read(tracker, draw, out var value) == 0, "counters failed");
            return value;
        }

        // Out of view: frame 1 still builds (grace), frames 2..8 skip, frame 9 is a refresh build.
        const ulong sprite = 1, model = 2;
        Require(Frame(sprite, true), "a seen draw must build");
        var built = new List<bool>();
        for (var frame = 1; frame <= 9; ++frame) built.Add(Frame(sprite, false));
        Require(built.SequenceEqual([true, false, false, false, false, false, false, false, true]),
            "unseen frames: grace 1, skip 2..8, refresh at 9; got " + string.Join(",", built));
        var counters = Of(sprite);
        Require(counters.Built == 3 && counters.Skipped == 7 && counters.UnseenFrames == 9 && counters.State == 1,
            $"counters after 9 unseen frames: built {counters.Built}, skipped {counters.Skipped}, state {counters.State}");
        Require(!Frame(sprite, false) && Of(sprite).State == 2, "frame 10 must skip with state Skipped");

        // Back in view: builds in the same frame.
        Require(Frame(sprite, true) && Of(sprite).State == 0 && Of(sprite).UnseenFrames == 0, "seen again must build at once");

        // Debug switch: always build while off. Nobody asks about the sprite any more: it is gone, and the totals keep its 4 builds.
        skips = 0;
        for (var frame = 0; frame < 5; ++frame) Require(Frame(model, false), "disabled tracker must always build");
        Require(Of(model).Skipped == 0 && Of(model).Built == 5, "disabled tracker must not count skips");
        skips = 1;
        Require(!Frame(model, false), "enabled tracker must skip a long-unseen draw");

        Require(totals(tracker, out var sum) == 0 && sum.Skipped == 9 && sum.State == 1 &&
                sum.Built == 9 && Of(sprite).Built == 0, $"totals: skipped {sum.Skipped}, skipping draws {sum.State}");
        Require(release(tracker) == 0 && release(tracker) != 0, "release must be single-use");
        Require(update(tracker, sprite, 1, out _) != 0, "a released tracker must be rejected");
        Console.WriteLine("Visibility skip: grace 2 frames, refresh every 8, immediate resume, debug switch, counts via the C ABI.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception("Visibility skip: " + message);
    }
}
