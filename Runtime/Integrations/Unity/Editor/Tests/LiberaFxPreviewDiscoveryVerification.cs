using System;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #237 one-button connect: a test pipe stands in for the LIBERA FX editor's discovery pipe (an override name, so
    // the LiberaFx.exe image check is skipped as on Unreal). Discovery finds it through the override variable, reads
    // the invitation, and the window takes it; a pipe that answers nothing or garbage is no candidate; a bad
    // override name is refused.
    public static class LiberaFxPreviewDiscoveryVerification
    {
        public static void Run()
        {
            if (Environment.OSVersion.Platform != PlatformID.Win32NT)
            {
                Debug.Log("LIBERA-SKIP {platform:windows} local discovery is Windows-only"); // #280: the runner counts it as SKIP
                return;
            }
            var token = new string('a', 64);
            var fingerprint = new string('b', 64);
            var invitation = "{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\",\"port\":19431," +
                "\"accessToken\":\"" + token + "\",\"certificateFingerprint\":\"" + fingerprint + "\"}";
            var name = LiberaFxPreviewDiscovery.Prefix + System.Diagnostics.Process.GetCurrentProcess().Id + ".unity-test." +
                Guid.NewGuid().ToString("N");
            var previous = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE");
            using (var stop = new CancellationTokenSource())
            {
                var server = Task.Run(() => Serve(name, invitation + "\n", stop.Token));
                try
                {
                    Environment.SetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE", name);
                    Require(LiberaFxPreviewDiscovery.OverridePipe() == name, "The override pipe variable is not read.");
                    var found = LiberaFxPreviewDiscovery.Discover(LiberaFxPreviewDiscovery.OverridePipe(), out var error);
                    Require(found.Count == 1 && found[0].pipe == name && found[0].invitation == invitation,
                        "Discovery did not find the test pipe's invitation: " + error);
                    var window = ScriptableObject.CreateInstance<LiberaFxUnityResourceIdentityConnection>();
                    try
                    {
                        Require(window.ApplyInvitation(found[0].invitation) &&
                            window.Endpoint == "wss://127.0.0.1:19431/preview?protocol=3" && window.Fingerprint == fingerprint,
                            "The window did not take the discovered invitation.");
                        Require(!window.ApplyInvitation("{\"type\":\"other\"}"), "A wrong invitation was taken.");
                    }
                    finally
                    {
                        UnityEngine.Object.DestroyImmediate(window);
                    }
                    var none = LiberaFxPreviewDiscovery.Discover(LiberaFxPreviewDiscovery.Prefix + "missing." + Guid.NewGuid().ToString("N"), out error);
                    Require(none.Count == 0 && !string.IsNullOrEmpty(error), "A missing pipe gave a candidate.");
                    var refused = LiberaFxPreviewDiscovery.Discover("Other.Pipe", out error);
                    Require(refused.Count == 0 && error.Contains("override"), "A bad override name was not refused.");
                    Require(LiberaFxPreviewDiscovery.TryProcessId(LiberaFxPreviewDiscovery.Prefix + "1234", out var id) && id == 1234 &&
                        !LiberaFxPreviewDiscovery.TryProcessId(LiberaFxPreviewDiscovery.Prefix + "0123", out _) &&
                        !LiberaFxPreviewDiscovery.TryProcessId("LiberaFX.Debug.1234", out _),
                        "Discovery pipe names are not parsed like Unreal's.");
                }
                finally
                {
                    Environment.SetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE", previous);
                    stop.Cancel();
                    try { server.Wait(5000); }
                    catch (AggregateException) { } // cancelled while waiting for a client
                }
            }
            Debug.Log("LiberaFxPreviewDiscoveryVerification PASS");
        }

        // Answers the invitation request line, as the LIBERA FX editor's PreviewDiscoveryPipe does.
        private static async Task Serve(string name, string reply, CancellationToken cancellation)
        {
            using (var pipe = new NamedPipeServerStream(name, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous))
            {
                while (!cancellation.IsCancellationRequested)
                {
                    await pipe.WaitForConnectionAsync(cancellation);
                    try
                    {
                        var line = new StringBuilder();
                        var one = new byte[1];
                        while (line.Length < 64 && await pipe.ReadAsync(one, 0, 1, cancellation) == 1)
                        {
                            line.Append((char)one[0]);
                            if (one[0] == '\n') break;
                        }
                        if (line.ToString() == LiberaFxPreviewDiscovery.Request)
                        {
                            var bytes = Encoding.UTF8.GetBytes(reply);
                            await pipe.WriteAsync(bytes, 0, bytes.Length, cancellation);
                            pipe.WaitForPipeDrain();
                        }
                    }
                    catch (IOException) { } // the client left
                    finally
                    {
                        if (pipe.IsConnected) pipe.Disconnect();
                    }
                }
            }
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
