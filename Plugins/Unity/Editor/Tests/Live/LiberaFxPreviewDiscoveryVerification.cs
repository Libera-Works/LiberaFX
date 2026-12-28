using System;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #237 one-button connect: a test pipe stands in for the LIBERA FX editor's discovery pipe (a name of a test, so the program
    // is not checked). The live preview finds it through the override variable, reads the invitation and opens the socket with it;
    // another certificate gets no token and ends the attempt; a pipe that is not there and a bad name are reported. How the
    // editor's process is checked is tested in Core (PreviewTrustTests.cs, PreviewDiscoveryTests.cs).
    public static class LiberaFxPreviewDiscoveryVerification
    {
        private const string Prefix = "LiberaFX.Preview.";

        public static void Run()
        {
            if (Environment.OSVersion.Platform != PlatformID.Win32NT)
            {
                Debug.Log("LIBERA-SKIP {platform:windows} local discovery is Windows-only"); // #280: the runner counts it as SKIP
                return;
            }
            var invitation = LiberaFxTestPreviewLink.Invitation(port: 19431);
            var name = Prefix + System.Diagnostics.Process.GetCurrentProcess().Id + ".unity-test." + Guid.NewGuid().ToString("N");
            var previous = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE");
            using (var stop = new CancellationTokenSource())
            {
                // The pipe is there before anyone looks for it, as with an editor that runs. A search does not wait for one that comes later.
                var pipe = new NamedPipeServerStream(name, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous);
                var server = Task.Run(() => Serve(pipe, invitation + "\n", stop.Token));
                try
                {
                    Environment.SetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE", name);
                    Require(LiberaFxUnityResourceIdentityConnection.TestPipe() == name, "The override pipe variable is not read.");
                    using (var link = new LiberaFxTestPreviewLink(new LiberaFxTestPreviewLink.StandIn()))
                    {
                        link.Address = null;
                        Find(link, LiberaFxUnityResourceIdentityConnection.TestPipe());
                        Require(link.Live.CurrentState == LiberaFxLivePreview.State.Connecting &&
                            link.Address == "127.0.0.1:19431/preview?protocol=3&unityPackagePreview=1",
                            "The invitation of the test pipe was not used: " + link.Address + ", " + link.Live.StatusText);
                        Require(link.Live.CheckCertificate(link.SocketId, new byte[] { (byte)'a', (byte)'b', (byte)'d' }) == null &&
                            !link.Live.SocketOpened(link.SocketId), "Another certificate got the token.");
                        link.Live.Tick(0);
                        Require(link.Live.CurrentState == LiberaFxLivePreview.State.Disconnected &&
                            link.Live.LastProblem == LiberaFxLivePreview.Problem.WrongCertificate, "Another certificate: " + link.Live.StatusText);

                        Find(link, Prefix + "missing." + Guid.NewGuid().ToString("N"));
                        Require(link.Live.LastProblem == LiberaFxLivePreview.Problem.NoEditor, "A missing pipe: " + link.Live.StatusText);
                        Find(link, "Other.Pipe");
                        Require(link.Live.LastProblem == LiberaFxLivePreview.Problem.BadTestPipe, "A bad override name: " + link.Live.StatusText);
                    }
                    var window = ScriptableObject.CreateInstance<LiberaFxUnityResourceIdentityConnection>();
                    try
                    {
                        Require(window.ApplyInvitation(invitation) && window.Endpoint == "wss://127.0.0.1:19431/preview?protocol=3" &&
                            window.Fingerprint == LiberaFxTestPreviewLink.Fingerprint, "The window did not take the invitation.");
                        Require(!window.ApplyInvitation("{\"type\":\"other\"}") && !window.ApplyInvitation("other"), "A wrong invitation was taken.");
                        Require(!window.Connect("{\"type\":\"liberafx_preview_connection\",\"port\":1}", true) && !window.IsConnecting,
                            "An incomplete invitation was used.");
                    }
                    finally
                    {
                        UnityEngine.Object.DestroyImmediate(window);
                    }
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

        private static void Find(LiberaFxTestPreviewLink link, string pipe)
        {
            link.Live.Discover(pipe);
            for (var wait = 0; wait < 500 && link.Live.CurrentState == LiberaFxLivePreview.State.Searching; ++wait)
            {
                link.Live.Tick(0.01);
                Thread.Sleep(10);
            }
        }

        // Answers the invitation request line, as the LIBERA FX editor's PreviewDiscoveryPipe does.
        private static async Task Serve(NamedPipeServerStream pipe, string reply, CancellationToken cancellation)
        {
            using (pipe)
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
                        if (line.ToString() == "liberafx_preview_connection\n")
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
