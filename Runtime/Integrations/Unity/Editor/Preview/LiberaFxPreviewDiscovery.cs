#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #237: find a running LIBERA FX editor on this PC, as Unreal's "Connect to Libera" does. The editor serves
    /// \\.\pipe\LiberaFX.Preview.&lt;pid&gt;; the request line "liberafx_preview_connection" returns the connection
    /// invitation. The server must be the process the name says, run as this Windows user, and be LiberaFx.exe
    /// (an override pipe name for tests skips only the image name). Windows only; elsewhere use Paste Connection.
    /// </summary>
    internal static class LiberaFxPreviewDiscovery
    {
        internal const string Prefix = "LiberaFX.Preview.";
        internal const string Request = "liberafx_preview_connection\n";
        private const int MaximumPeers = 32;
        private const int MaximumReply = 4096;

        internal sealed class Candidate
        {
            public string pipe;
            public string invitation;
        }

        /// <summary>The override pipe: the LIBERAFX_PREVIEW_DISCOVERY_PIPE variable or -LiberaPreviewDiscoveryPipe=.</summary>
        internal static string OverridePipe()
        {
            var name = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE") ?? "";
            foreach (var argument in Environment.GetCommandLineArgs())
                if (argument.StartsWith("-LiberaPreviewDiscoveryPipe=", StringComparison.Ordinal))
                    name = argument.Substring("-LiberaPreviewDiscoveryPipe=".Length);
            return name;
        }

        /// <summary>Blocking (at most 2 s per pipe): run it off the main thread.</summary>
        internal static List<Candidate> Discover(string overridePipe, out string error)
        {
            var candidates = new List<Candidate>();
            error = null;
            if (Environment.OSVersion.Platform != PlatformID.Win32NT)
            {
                error = "Local discovery is available on Windows. Use Advanced > Paste Connection.";
                return candidates;
            }
            var names = new List<KeyValuePair<string, uint>>();
            var automation = !string.IsNullOrEmpty(overridePipe);
            if (automation)
            {
                if (!ValidOverride(overridePipe))
                {
                    error = "Invalid local discovery pipe override.";
                    return candidates;
                }
                names.Add(new KeyValuePair<string, uint>(overridePipe, 0));
            }
            else
            {
                var scanned = 0;
                foreach (var name in PipeNames())
                {
                    if (TryProcessId(name, out var id)) names.Add(new KeyValuePair<string, uint>(name, id));
                    if (names.Count > MaximumPeers || ++scanned > 4096)
                    {
                        error = "Too many local pipes. Use Advanced > Paste Connection.";
                        return candidates;
                    }
                }
            }
            foreach (var entry in names)
            {
                var invitation = Query(entry.Key, entry.Value, automation);
                if (invitation == null || NativePreview.ParseInvitation(invitation, out _) == null) continue;
                candidates.Add(new Candidate { pipe = entry.Key, invitation = invitation });
            }
            if (candidates.Count > 16)
            {
                candidates.Clear();
                error = "Too many LIBERA FX editors. Use Advanced > Paste Connection.";
            }
            else if (candidates.Count == 0)
                error = "No LIBERA FX found. Start LIBERA FX on this PC, then Connect, or use Advanced > Paste Connection.";
            return candidates;
        }

        internal static bool TryProcessId(string name, out uint processId)
        {
            processId = 0;
            if (!name.StartsWith(Prefix, StringComparison.Ordinal)) return false;
            var suffix = name.Substring(Prefix.Length);
            if (suffix.Length == 0 || suffix.Length > 10 || suffix[0] == '0') return false;
            ulong value = 0;
            foreach (var c in suffix)
            {
                if (c < '0' || c > '9') return false;
                value = value * 10 + (ulong)(c - '0');
            }
            if (value == 0 || value > uint.MaxValue) return false;
            processId = (uint)value;
            return true;
        }

        private static bool ValidOverride(string name)
        {
            if (!name.StartsWith(Prefix, StringComparison.Ordinal) || name.Length > 96 || name.Length == Prefix.Length) return false;
            foreach (var c in name.Substring(Prefix.Length))
                if (!(char.IsLetterOrDigit(c) && c < 128) && c != '.' && c != '-' && c != '_') return false;
            return true;
        }

        private static IEnumerable<string> PipeNames()
        {
            var handle = FindFirstFileW(@"\\.\pipe\*", out var data);
            if (handle == new IntPtr(-1)) yield break;
            try
            {
                do yield return data.cFileName;
                while (FindNextFileW(handle, out data));
            }
            finally
            {
                FindClose(handle);
            }
        }

        private static string Query(string name, uint processId, bool automation)
        {
            try
            {
                using (var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(2)))
                using (var pipe = new NamedPipeClientStream(".", name, PipeDirection.InOut, PipeOptions.Asynchronous))
                {
                    pipe.Connect(2000);
                    if (!TrustedServer(pipe, processId, automation)) return null;
                    var request = Encoding.ASCII.GetBytes(Request);
                    pipe.WriteAsync(request, 0, request.Length, timeout.Token).Wait(timeout.Token);
                    var reply = new MemoryStream();
                    var chunk = new byte[1024];
                    while (true)
                    {
                        var read = pipe.ReadAsync(chunk, 0, chunk.Length, timeout.Token);
                        read.Wait(timeout.Token);
                        if (read.Result == 0 || reply.Length + read.Result > MaximumReply) return null;
                        reply.Write(chunk, 0, read.Result);
                        var bytes = reply.ToArray();
                        var end = Array.IndexOf(bytes, (byte)'\n');
                        if (end >= 0) return end == bytes.Length - 1 ? Encoding.UTF8.GetString(bytes, 0, end) : null;
                    }
                }
            }
            catch (Exception exception) when (exception is IOException || exception is TimeoutException ||
                exception is OperationCanceledException || exception is AggregateException ||
                exception is UnauthorizedAccessException || exception is Win32Exception)
            {
                return null; // a pipe that is busy, gone or slow is not a candidate
            }
        }

        // The server is the expected process, this Windows user, and LiberaFx.exe (an override skips the image name).
        private static bool TrustedServer(NamedPipeClientStream pipe, uint expectedId, bool automation)
        {
            if (!GetNamedPipeServerProcessId(pipe.SafePipeHandle.DangerousGetHandle(), out var actualId) ||
                (expectedId != 0 && actualId != expectedId)) return false;
            var process = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, false, actualId);
            if (process == IntPtr.Zero) return false;
            try
            {
                if (!SameUser(process)) return false;
                if (automation) return true;
                var image = new StringBuilder(32768);
                var length = (uint)image.Capacity;
                if (!QueryFullProcessImageNameW(process, 0, image, ref length)) return false;
                return string.Equals(Path.GetFileName(image.ToString(0, (int)length)), "LiberaFx.exe",
                    StringComparison.OrdinalIgnoreCase);
            }
            finally
            {
                CloseHandle(process);
            }
        }

        private static bool SameUser(IntPtr process)
        {
            if (!OpenProcessToken(GetCurrentProcess(), 0x0008 /* TOKEN_QUERY */, out var current)) return false;
            try
            {
                if (!OpenProcessToken(process, 0x0008, out var remote)) return false;
                try
                {
                    var mine = TokenUserSid(current);
                    var theirs = TokenUserSid(remote);
                    return mine != null && theirs != null && mine == theirs;
                }
                finally
                {
                    CloseHandle(remote);
                }
            }
            finally
            {
                CloseHandle(current);
            }
        }

        private static string TokenUserSid(IntPtr token)
        {
            GetTokenInformation(token, 1 /* TokenUser */, IntPtr.Zero, 0, out var size);
            if (size == 0 || size > 64 * 1024) return null;
            var buffer = Marshal.AllocHGlobal((int)size);
            try
            {
                if (!GetTokenInformation(token, 1, buffer, size, out size)) return null;
                var sid = Marshal.ReadIntPtr(buffer); // TOKEN_USER.User.Sid
                return ConvertSidToStringSidW(sid, out var text) ? ReadAndFree(text) : null;
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
            }
        }

        private static string ReadAndFree(IntPtr text)
        {
            try { return Marshal.PtrToStringUni(text); }
            finally { LocalFree(text); }
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct FindData
        {
            public uint dwFileAttributes;
            public System.Runtime.InteropServices.ComTypes.FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
            public uint nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string cFileName;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 14)] public string cAlternateFileName;
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr FindFirstFileW(string name, out FindData data);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool FindNextFileW(IntPtr handle, out FindData data);
        [DllImport("kernel32.dll")] private static extern bool FindClose(IntPtr handle);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetNamedPipeServerProcessId(IntPtr pipe, out uint processId);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr OpenProcess(uint access, bool inherit, uint processId);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool QueryFullProcessImageNameW(IntPtr process, uint flags, StringBuilder name, ref uint size);
        [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll")] private static extern IntPtr GetCurrentProcess();
        [DllImport("kernel32.dll")] private static extern IntPtr LocalFree(IntPtr memory);
        [DllImport("advapi32.dll", SetLastError = true)]
        private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
        [DllImport("advapi32.dll", SetLastError = true)]
        private static extern bool GetTokenInformation(IntPtr token, int kind, IntPtr buffer, uint size, out uint needed);
        [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool ConvertSidToStringSidW(IntPtr sid, out IntPtr text);
    }
}
#endif
