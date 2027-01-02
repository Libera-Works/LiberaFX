using System.Buffers.Binary;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace LiberaFx.Services.EnginePlugins;

/// <summary>A link from one folder to another. On Windows a junction: a symbolic link needs a right there that most people do not have.</summary>
internal static class FolderLink
{
    public static void Create(string link, string target)
    {
        if (!OperatingSystem.IsWindows()) { Directory.CreateSymbolicLink(link, target); return; }
        var (name, print) = (Encoding.Unicode.GetBytes(@"\??\" + Path.GetFullPath(target)), Encoding.Unicode.GetBytes(Path.GetFullPath(target)));
        // REPARSE_DATA_BUFFER of a mount point: tag, length, four places, and the two names with a zero behind each.
        var data = new byte[16 + name.Length + 2 + print.Length + 2];
        BinaryPrimitives.WriteUInt32LittleEndian(data, 0xA0000003);
        void Number(int at, int value) => BinaryPrimitives.WriteUInt16LittleEndian(data.AsSpan(at), checked((ushort)value));
        Number(4, data.Length - 8);
        Number(10, name.Length);
        Number(12, name.Length + 2);
        Number(14, print.Length);
        name.CopyTo(data, 16);
        print.CopyTo(data, 16 + name.Length + 2);
        Directory.CreateDirectory(link);
        try
        {
            using var folder = CreateFile(link, 0x40000000, 0, 0, 3, 0x02200000, 0); // to write; existing; a folder, and the link itself
            if (folder.IsInvalid || !DeviceIoControl(folder, 0x000900A4, data, data.Length, 0, 0, out _, 0)) throw new IOException(new Win32Exception().Message);
        }
        catch { Directory.Delete(link); throw; }
    }

    [DllImport("kernel32.dll", EntryPoint = "CreateFileW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateFile(string name, uint access, uint share, nint security, uint creation, uint flags, nint template);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DeviceIoControl(SafeFileHandle file, uint code, byte[] data, int size, nint answer, int answerSize, out int written, nint overlapped);
}
