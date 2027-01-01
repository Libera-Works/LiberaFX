using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

/// <summary>
/// Gives the fixture writers the same ids in every run, so that two runs write the same bytes and a difference between two fixture folders
/// is a real change. Graphs, keys of curves and the undo history take a new id in hundreds of places, all with Guid.NewGuid; on Windows
/// that is one function of the system, CoCreateGuid, which this process replaces by a prepared list. Only this test program does so, and
/// only when regen-fixtures.py names the writer in LIBERAFX_FIXTURE_IDS. The ids of two writers differ, because the name makes the list.
/// Elsewhere than on Windows x64 the ids are new in every run, as they always were.
/// </summary>
internal static unsafe class SteadyIds
{
    private const int Prepared = 1 << 20;   // 16 MB; Guid.NewGuid throws after the last one

    private static long* _place;

    /// <summary>For a writer that waited for a connection: how many ids were taken meanwhile differs, so the main thread goes on at a place
    /// of its own, which must be after all that were taken.</summary>
    public static void GoOnAt(int place)
    {
        if (_place is null) return;
        if (place % 2 != 0 || Interlocked.Exchange(ref *_place, place) > place) throw new ArgumentException("The place must be even, and after the ids that were taken.", nameof(place));
    }

    public static void StartWhenAsked()
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_FIXTURE_IDS") is not { Length: > 0 } writer ||
            !OperatingSystem.IsWindows() || RuntimeInformation.ProcessArchitecture != Architecture.X64) return;
        var ids = Prepare(writer);
        // The main thread takes the even places and all others the odd ones, so an id of a graph does not depend on when a connection takes one.
        var place = (long*)NativeMemory.AllocZeroed(2, sizeof(long));
        place[1] = 1;
        _place = place;
        // The .NET runtime asks for ids too, where no C# may run (a dynamic assembly): so this is machine code and calls nothing.
        byte[] next =
        [
            0x49, 0xBA, .. Bytes((nint)place),       // mov r10, place
            0x65, 0x8B, 0x04, 0x25, 0x48, 0, 0, 0,   // mov eax, gs:[48h]         the id of this thread
            0x3D, .. Bytes(GetCurrentThreadId())[..4],   // cmp eax, the main thread
            0x74, 4,                                 // je main
            0x49, 0x83, 0xC2, 8,                     // add r10, 8
            0xB8, 2, 0, 0, 0,                        // main: mov eax, 2
            0xF0, 0x49, 0x0F, 0xC1, 0x02,            // lock xadd [r10], rax      rax = the place before
            0x48, 0x3D, .. Bytes(Prepared)[..4],     // cmp rax, Prepared
            0x73, 25,                                // jae none
            0x48, 0xC1, 0xE0, 4,                     // shl rax, 4
            0x49, 0xBA, .. Bytes((nint)ids),         // mov r10, ids
            0x41, 0x0F, 0x10, 0x04, 0x02,            // movups xmm0, [r10 + rax]
            0x0F, 0x11, 0x01,                        // movups [rcx], xmm0        rcx = where the caller wants it
            0x33, 0xC0, 0xC3,                        // return S_OK
            0xB8, 0x05, 0x40, 0x00, 0x80, 0xC3       // none: return E_FAIL
        ];
        const uint commitAndReserve = 0x3000, readWriteExecute = 0x40;
        var code = VirtualAlloc(0, (nuint)next.Length, commitAndReserve, readWriteExecute);
        if (code == 0) throw new InvalidOperationException("No memory for SteadyIds.");
        next.CopyTo(new Span<byte>((void*)code, next.Length));
        var create = NativeLibrary.GetExport(NativeLibrary.Load("ole32.dll"), "CoCreateGuid");
        byte[] jump = [0x48, 0xB8, .. Bytes(code), 0xFF, 0xE0];   // mov rax, code; jmp rax
        if (!VirtualProtect(create, (nuint)jump.Length, readWriteExecute, out var before)) throw new InvalidOperationException("CoCreateGuid cannot be replaced.");
        jump.CopyTo(new Span<byte>((void*)create, jump.Length));
        VirtualProtect(create, (nuint)jump.Length, before, out _);
        FlushInstructionCache(-1, create, (nuint)jump.Length);
        if (!new Span<Guid>(ids, Prepared)[..16].Contains(Guid.NewGuid()))
            throw new InvalidOperationException("Guid.NewGuid does not take its ids from CoCreateGuid any more: see SteadyIds.");
    }

    // They look as random as real ones: a writer must not depend on ids that count up.
    private static Guid* Prepare(string writer)
    {
        var ids = (Guid*)NativeMemory.Alloc(Prepared, (nuint)sizeof(Guid));
        var bytes = new Span<byte>(ids, Prepared * sizeof(Guid));
        using var cipher = Aes.Create();
        cipher.Key = SHA256.HashData(Encoding.UTF8.GetBytes(writer));
        var numbers = new byte[bytes.Length];
        for (var index = 0; index < Prepared; index++) BinaryPrimitives.WriteInt32LittleEndian(numbers.AsSpan(index * sizeof(Guid)), index);
        cipher.EncryptEcb(numbers, bytes, PaddingMode.None);
        for (var at = 0; at < bytes.Length; at += sizeof(Guid))
        {
            bytes[at + 7] = (byte)(bytes[at + 7] & 0x0F | 0x40);   // version 4, as Guid.NewGuid makes them
            bytes[at + 8] = (byte)(bytes[at + 8] & 0x3F | 0x80);
        }
        return ids;
    }

    private static byte[] Bytes(long value) => BitConverter.GetBytes(value);

    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();
    [DllImport("kernel32.dll")] private static extern nint VirtualAlloc(nint address, nuint size, uint kind, uint protection);
    [DllImport("kernel32.dll")] private static extern bool VirtualProtect(nint address, nuint size, uint protection, out uint before);
    [DllImport("kernel32.dll")] private static extern bool FlushInstructionCache(nint process, nint address, nuint size);
}
