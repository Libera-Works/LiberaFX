using System.IO.Compression;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Native;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The cells of a repeated picture (#542). Square: Cells a side, line by line. Six-fold: hexagons, Cells from the middle to a tip, and only
/// the twelfth that the others mirror, ring by ring (libera_procedural_pixel_repeat).
/// </summary>
internal readonly record struct PictureCells(int Cells, bool SixFold, bool KeepsStart)
{
    /// <summary>The samples that stay together in one curve: a line, or a whole picture with the six-fold mirror.</summary>
    public int Line => SixFold ? (Cells + 2) * (Cells + 2) / 4 : Cells;
    public int Count => SixFold ? Line : Cells * Cells;
}

/// <summary>
/// What a Last Picture node has to read. Held is null while the steps run; InStart: before the first one, when there is no picture yet.
/// Number is the picture that is made, of several with the same steps.
/// </summary>
internal sealed record PictureLast(int Number, bool InStart, bool SixFold, PictureHeld? Held)
{
    /// <summary>Cells up as the steps count them: a square picture has its first line at the top.</summary>
    public float Up(float cells) => SixFold ? cells : 0 - cells;
}

/// <summary>One channel of the last pictures: whole numbers of up to 16 bits, or one number everywhere (Levels is null).</summary>
internal sealed record PictureChannel(ushort[]? Levels, float Unit, float Bias);

/// <summary>The pictures after their last step, one behind the other, as a program keeps them: as data, like the ranks of blue noise.</summary>
internal sealed record PictureHeld(PictureCells Cells, int Pictures, PictureChannel[] Channels, int[] Steps)
{
    /// <summary>The samples of one picture. Six-fold rings at the rim that are all the same are not kept: a curve holds its last sample.</summary>
    public int Kept => Cells.SixFold ? (Channels.FirstOrDefault(channel => channel.Levels is not null)?.Levels!.Length ?? Pictures) / Pictures : Cells.Count;

    public static PictureHeld Of(PictureCells cells, float[][] pictures, int[] steps)
    {
        var kept = cells.Count;
        if (cells.SixFold)
        {
            // Several pictures stand in one curve, so all of them must be even from there on.
            bool Same(float[] picture, int cell) => picture.AsSpan(cell * 4, 4).SequenceEqual(picture.AsSpan((cell - 1) * 4, 4));
            while (kept > 2 && pictures.All(picture => Same(picture, kept - 1))) --kept;
        }
        return new(cells, pictures.Length, [.. Enumerable.Range(0, 4).Select(lane => Channel(pictures, lane, kept))], steps);
    }

    private static PictureChannel Channel(float[][] pictures, int lane, int kept)
    {
        var values = pictures.SelectMany(picture => Enumerable.Range(0, kept).Select(cell => picture[cell * 4 + lane])).ToArray();
        var (low, high) = (values.Min(), values.Max());
        if (low == high) return new(null, 0, low);
        // Whole numbers stay exact.
        var unit = (double)high - low <= ushort.MaxValue && values.All(value => value == MathF.Floor(value)) ? 1 : ((double)high - low) / ushort.MaxValue;
        return new([.. values.Select(value => (ushort)Math.Clamp(Math.Round((value - (double)low) / unit), 0, ushort.MaxValue))], (float)unit, low);
    }
}

/// <summary>
/// Runs the steps of repeated pictures (#542, docs/design/snow-crystals.md): at export and in the editor, in Core, never in a game. A result
/// depends on nothing but the two programs, the cells and the number of steps, so it is kept under their hash: in memory, and in the folder
/// LiberaFx/RepeatedPictures of the application data, for the next start and for the command line.
/// </summary>
internal static class PictureRepeats
{
    private const long KeptInMemory = 64L << 20;
    private const int KeptFiles = 512;
    private const uint FileMark = 0x3152584Cu; // LXR1

    private sealed record Made(float[] Values, int Steps);
    /// <summary>One picture that is calculated or known. Those who wait for it are counted: when the last one goes, its steps end.</summary>
    private sealed class Calculation
    {
        public readonly CancellationTokenSource Stop = new();
        public Task<Made> Task = null!;
        public int Waiting;
        public long Used;
    }

    private static readonly Dictionary<string, Calculation> Known = new(StringComparer.Ordinal);
    // Half of the processors, for all effects together: the window, the preview and the engine beside it go on.
    private static readonly TaskFactory Turns = new(new ConcurrentExclusiveSchedulerPair(TaskScheduler.Default, Math.Max(1, Environment.ProcessorCount / 2)).ConcurrentScheduler);
    private static readonly AsyncLocal<CancellationToken> Wanted = new();
    private static long _clock;
    private static int _running, _calculated;
    private static readonly Lazy<byte[]> Evaluator = new(() => SHA256.HashData(File.ReadAllBytes(PreviewNativeLibrary.ResolveLibraryPath())));

    /// <summary>How many pictures were really calculated, and how many are at this moment, for tests.</summary>
    internal static int Calculated => Volatile.Read(ref _calculated);
    internal static int Running => Volatile.Read(ref _running);
    /// <summary>For tests: on the thread that waits for the steps.</summary>
    internal static Action? Asked { get; set; }
    internal static string Folder => Path.Combine(AppDataDirectory.Root, "LiberaFx", "RepeatedPictures");
    /// <summary>As after a start of the program.</summary>
    internal static void Forget() { lock (Known) Known.Clear(); }

    /// <summary>
    /// Until this is disposed, what is compiled here waits for steps only as long as <paramref name="token"/> is not cancelled, and then throws an
    /// <see cref="OperationCanceledException"/>: a newer edit ends the older calculation. Many layers lie between an edit and the steps, and only the steps take long.
    /// </summary>
    internal static Scope Until(CancellationToken token)
    {
        var before = Wanted.Value;
        if (token.CanBeCanceled) Wanted.Value = token;
        return new(before);
    }

    internal readonly struct Scope(CancellationToken before) : IDisposable
    {
        public void Dispose() => Wanted.Value = before;
    }

    /// <summary>The token of <see cref="Until"/>.</summary>
    internal static CancellationToken Token => Wanted.Value;

    /// <summary>The pictures after their last step. <paramref name="programs"/> gives the packets of Start and of Next for a picture, by its number.</summary>
    public static PictureHeld Run(PictureCells cells, int steps, int pictures, Func<int, (byte[] Start, byte[] Next)> programs)
    {
        Asked?.Invoke();
        var token = Wanted.Value;
        var keys = new string[pictures];
        var asked = new Calculation[pictures];
        var made = new Made[pictures];
        var joined = 0;
        try
        {
            for (; joined < pictures; ++joined)
            {
                token.ThrowIfCancellationRequested();
                var packets = programs(joined);
                keys[joined] = Key(cells, steps, packets);
                asked[joined] = Join(keys[joined], cells, steps, packets, pictures);
            }
            for (var picture = 0; picture < pictures; ++picture)
            {
                try { asked[picture].Task.Wait(token); }
                catch (AggregateException error) { ExceptionDispatchInfo.Throw(error.InnerExceptions[0]); }
                made[picture] = asked[picture].Task.Result;
            }
        }
        finally
        {
            for (var picture = 0; picture < joined; ++picture) Leave(keys[picture], asked[picture]);
        }
        return PictureHeld.Of(cells, [.. made.Select(picture => picture.Values)], [.. made.Select(picture => picture.Steps)]);
    }

    // Several pictures of the editor ask for the same one at the same time: it is calculated once.
    private static Calculation Join(string key, PictureCells cells, int steps, (byte[] Start, byte[] Next) programs, int together)
    {
        lock (Known)
        {
            if (!Known.TryGetValue(key, out var known))
            {
                Known[key] = known = new();
                var stop = known.Stop.Token;
                // Without the token of who asks first: others may still want it when that one goes.
                using (ExecutionContext.SuppressFlow())
                    known.Task = Turns.StartNew(() => Read(key, cells) ?? Write(key, Calculate(cells, steps, programs, together, stop)), stop);
            }
            ++known.Waiting;
            known.Used = ++_clock;
            return known;
        }
    }

    private static void Leave(string key, Calculation from)
    {
        lock (Known)
        {
            var goes = --from.Waiting == 0 && !from.Task.IsCompleted;
            if ((goes || from.Task.IsFaulted) && Known.TryGetValue(key, out var known) && known == from) Known.Remove(key);
            if (goes) from.Stop.Cancel();
            var kept = 0L;
            foreach (var (old, item) in Known.Where(item => item.Value.Task.IsCompletedSuccessfully).OrderByDescending(item => item.Value.Used).ToArray())
                if ((kept += item.Task.Result.Values.LongLength * sizeof(float)) > KeptInMemory) Known.Remove(old);
        }
    }

    // Core's own bytes are part of it: another version may calculate another picture.
    private static string Key(PictureCells cells, int steps, (byte[] Start, byte[] Next) programs)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.ASCII.GetBytes($"{FileMark} {cells.Cells} {cells.SixFold} {cells.KeepsStart} {steps} {programs.Start.Length} "));
        hash.AppendData(Evaluator.Value);
        hash.AppendData(programs.Start);
        hash.AppendData(programs.Next);
        return Convert.ToHexStringLower(hash.GetHashAndReset());
    }

    private static Made Calculate(PictureCells cells, int steps, (byte[] Start, byte[] Next) programs, int together, CancellationToken stop)
    {
        const int header = 48;
        var count = CoreLibrary.Function<CountCells>("libera_procedural_pixel_repeat_cells")((uint)cells.Cells, cells.SixFold ? 1u : 0);
        if (count != cells.Count) throw new InvalidDataException("The native Core counts the cells of a repeated picture in another way. Reinstall LIBERA FX.");
        var values = new float[count * 4];
        var ran = new uint[1];
        var pins = new[] { GCHandle.Alloc(programs.Start, GCHandleType.Pinned), GCHandle.Alloc(programs.Next, GCHandleType.Pinned), GCHandle.Alloc(ran, GCHandleType.Pinned) };
        // Threads for the cells of one step help only until each processor has a picture of its own.
        var threads = Math.Clamp(Environment.ProcessorCount / 2 / Math.Max(together, Interlocked.Increment(ref _running)), 1, 4);
        try
        {
            // Core looks there before each step.
            using var stops = stop.Register(() => Volatile.Write(ref ran[0], uint.MaxValue));
            var (start, next) = (pins[0].AddrOfPinnedObject(), pins[1].AddrOfPinnedObject());
            var result = CoreLibrary.Function<Repeat>("libera_procedural_pixel_repeat")(start, start + header, (uint)(programs.Start.Length - header) / 16,
                next, next + header, (uint)(programs.Next.Length - header) / 16, (uint)cells.Cells, cells.SixFold ? 1u : 0, cells.KeepsStart ? 1u : 0,
                (uint)steps, (uint)threads, values, count, pins[2].AddrOfPinnedObject());
            stop.ThrowIfCancellationRequested();
            if (result != 0) throw new InvalidDataException($"The native Core refuses the steps of a repeated picture (result {result}).");
            Interlocked.Increment(ref _calculated);
            return new(values, (int)ran[0]);
        }
        finally
        {
            Interlocked.Decrement(ref _running);
            foreach (var pin in pins) pin.Free();
        }
    }

    // ---- The files. Without them everything works, only slower, so a folder that cannot be written is no error.

    private static Made? Read(string key, PictureCells cells)
    {
        var path = Path.Combine(Folder, key);
        try
        {
            if (!File.Exists(path)) return null;
            using var reader = new BinaryReader(new BrotliStream(File.OpenRead(path), CompressionMode.Decompress));
            if (reader.ReadUInt32() != FileMark) return null;
            var steps = reader.ReadInt32();
            var bytes = reader.ReadBytes(cells.Count * 16);
            // A file that was cut off is calculated again.
            if (bytes.Length != cells.Count * 16 || !reader.ReadBytes(32).AsSpan().SequenceEqual(SHA256.HashData(bytes))) return null;
            try { File.SetLastWriteTimeUtc(path, DateTime.UtcNow); } catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
            return new(MemoryMarshal.Cast<byte, float>(bytes).ToArray(), steps);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException) { return null; }
    }

    private static Made Write(string key, Made made)
    {
        var temporary = Path.Combine(Folder, key + "." + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(Folder);
            using (var writer = new BinaryWriter(new BrotliStream(File.Create(temporary), CompressionLevel.Fastest)))
            {
                var bytes = MemoryMarshal.AsBytes(made.Values.AsSpan());
                writer.Write(FileMark);
                writer.Write(made.Steps);
                writer.Write(bytes);
                writer.Write(SHA256.HashData(bytes));
            }
            File.Move(temporary, Path.Combine(Folder, key), true);
            // The files that were not used for the longest time go first.
            foreach (var old in new DirectoryInfo(Folder).GetFiles().OrderByDescending(file => file.LastWriteTimeUtc).Skip(KeptFiles)) old.Delete();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            try { File.Delete(temporary); } catch (Exception second) when (second is IOException or UnauthorizedAccessException) { }
        }
        return made;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate uint CountCells(uint size, uint sixFold);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Repeat(nint start, nint startRows, uint startCount, nint next, nint nextRows, uint nextCount, uint size, uint sixFold, uint keepsStart,
        uint steps, uint threads, [Out] float[] rgba, ulong capacity, nint ran);
}
