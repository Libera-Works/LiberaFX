#if UNITY_EDITOR
using System;
using System.IO;
using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The WebSocket with TLS of a live preview. Unity's ClientWebSocket ignores its certificate callback: UnityTLS refuses the
    /// editor's self-signed certificate before any callback runs. SslStream does ask, so TLS is opened here, the library compares
    /// the certificate during the handshake, and only then the upgrade request with the access token is written.
    /// </summary>
    internal sealed class LiberaFxPreviewSocket : ILiberaFxPreviewSocket
    {
        private readonly LiberaFxLivePreview preview;
        private Connection current;

        internal LiberaFxPreviewSocket(LiberaFxLivePreview preview) => this.preview = preview;

        public void Open(ulong socket, string host, int port, string path)
        {
            current?.Stop();
            var connection = current = new Connection(preview, socket);
            Task.Run(() => connection.RunAsync(host, port, path)); // off the main thread: name, handshake and messages
        }

        public bool Send(ulong socket, byte[] text) =>
            current != null && current.Id == socket && text.Length <= LiberaFxLivePreview.MaximumText && current.Send(text);

        public bool HasRoom => current == null || current.Waiting < 2 * LiberaFxLivePreview.MaximumText;

        public void Close(ulong socket)
        {
            if (current == null || current.Id != socket) return;
            current.Stop();
            current = null;
        }

        public void Dispose()
        {
            current?.Stop();
            current = null;
        }

        private sealed class Connection
        {
            internal readonly ulong Id;
            private readonly LiberaFxLivePreview preview;
            private readonly CancellationTokenSource stop = new CancellationTokenSource();
            private readonly SemaphoreSlim sending = new SemaphoreSlim(1, 1);
            private volatile WebSocket socket;
            private int waiting;
            internal int Waiting => Volatile.Read(ref waiting); // bytes that are not sent yet

            internal Connection(LiberaFxLivePreview preview, ulong id)
            {
                this.preview = preview;
                Id = id;
            }

            internal void Stop() => stop.Cancel(); // RunAsync ends and closes everything

            internal async Task RunAsync(string host, int port, string path)
            {
                try
                {
                    using (var opened = await OpenAsync(host, port, path))
                    {
                        socket = opened;
                        if (preview.SocketOpened(Id)) await ReceiveAsync(opened);
                    }
                }
                catch (Exception) { } // whatever it was, the connection is over; the library says why and tries again
                finally
                {
                    stop.Cancel();
                    preview.SocketClosed(Id);
                }
            }

            internal bool Send(byte[] text)
            {
                var open = socket;
                if (open == null || stop.IsCancellationRequested) return false;
                Interlocked.Add(ref waiting, text.Length);
                _ = SendAsync(open, text);
                return true;
            }

            // One after the other: the semaphore lets them through in the order they came.
            private async Task SendAsync(WebSocket open, byte[] text)
            {
                try
                {
                    await sending.WaitAsync(stop.Token).ConfigureAwait(false);
                    try { await open.SendAsync(new ArraySegment<byte>(text), WebSocketMessageType.Text, true, stop.Token).ConfigureAwait(false); }
                    finally { sending.Release(); }
                }
                catch (Exception) { stop.Cancel(); }
                finally { Interlocked.Add(ref waiting, -text.Length); }
            }

            private async Task ReceiveAsync(WebSocket open)
            {
                var buffer = new byte[64 * 1024];
                while (true)
                {
                    var length = 0;
                    var empty = 0;
                    WebSocketReceiveResult part;
                    do
                    {
                        if (length == buffer.Length) Array.Resize(ref buffer, Math.Min(buffer.Length * 2, LiberaFxLivePreview.MaximumMessage + 1));
                        part = await open.ReceiveAsync(new ArraySegment<byte>(buffer, length, buffer.Length - length), stop.Token);
                        if (part.MessageType == WebSocketMessageType.Close || (part.Count == 0 && ++empty > 1024)) return;
                        length += part.Count;
                    } while (!part.EndOfMessage && length <= LiberaFxLivePreview.MaximumMessage);

                    // The library refuses one that is too long and ends the connection.
                    NativeResult taken;
                    while ((taken = preview.SocketReceived(Id, buffer, length, part.MessageType == WebSocketMessageType.Text)) == NativeResult.Busy)
                        await Task.Delay(10, stop.Token);
                    if (taken != NativeResult.Ok) return;
                }
            }

            private async Task<WebSocket> OpenAsync(string host, int port, string path)
            {
                var addresses = await Dns.GetHostAddressesAsync(host);
                if (addresses.Length == 0) throw new InvalidOperationException("The host name did not resolve.");
                var tcp = new Socket(addresses[0].AddressFamily, SocketType.Stream, ProtocolType.Tcp);
                Stream opening = null;
                // Neither the connect nor the handshake takes a token: closing the socket ends them.
                using (stop.Token.Register(tcp.Dispose))
                {
                    try
                    {
                        await tcp.ConnectAsync(addresses[0], port);
                        string token = null;
                        var tls = new SslStream(new NetworkStream(tcp, true), false, (sender, certificate, chain, errors) =>
                            certificate != null && (token = preview.CheckCertificate(Id, certificate.GetRawCertData())) != null);
                        opening = tls;
                        await tls.AuthenticateAsClientAsync(host, null, SslProtocols.Tls12, false);
                        if (token == null) throw new AuthenticationException("The certificate was not checked.");
                        await UpgradeAsync(tls, host + ":" + port, path, token);
                        return WebSocket.CreateFromStream(tls, false, null, TimeSpan.FromSeconds(30));
                    }
                    catch
                    {
                        if (opening != null) opening.Dispose();
                        else tcp.Dispose();
                        throw;
                    }
                }
            }

            private async Task UpgradeAsync(Stream stream, string authority, string path, string token)
            {
                var key = Convert.ToBase64String(Guid.NewGuid().ToByteArray());
                var request = Encoding.ASCII.GetBytes("GET " + path + " HTTP/1.1\r\nHost: " + authority +
                    "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key +
                    "\r\nX-LiberaFx-Preview-Token: " + token + "\r\n\r\n");
                await stream.WriteAsync(request, 0, request.Length, stop.Token);
                await stream.FlushAsync(stop.Token);
                var lines = (await ReadHeadersAsync(stream)).Split(new[] { "\r\n" }, StringSplitOptions.None);
                string expected;
                using (var sha = SHA1.Create())
                    expected = Convert.ToBase64String(sha.ComputeHash(Encoding.ASCII.GetBytes(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")));
                var accepted = false;
                foreach (var line in lines)
                {
                    var colon = line.IndexOf(':');
                    if (colon > 0 && string.Equals(line.Substring(0, colon).Trim(), "Sec-WebSocket-Accept", StringComparison.OrdinalIgnoreCase))
                        accepted = line.Substring(colon + 1).Trim() == expected;
                }
                if (!lines[0].StartsWith("HTTP/1.1 101", StringComparison.Ordinal) || !accepted)
                    throw new InvalidOperationException("LIBERA FX refused the WebSocket.");
            }

            // Up to the blank line and no further, so the stream continues with the first message.
            private async Task<string> ReadHeadersAsync(Stream stream)
            {
                var bytes = new byte[16 * 1024];
                for (var count = 0; count < bytes.Length;)
                {
                    if (await stream.ReadAsync(bytes, count, 1, stop.Token) != 1) break;
                    ++count;
                    if (count >= 4 && bytes[count - 4] == '\r' && bytes[count - 3] == '\n' && bytes[count - 2] == '\r' && bytes[count - 1] == '\n')
                        return Encoding.ASCII.GetString(bytes, 0, count - 4);
                }
                throw new InvalidOperationException("LIBERA FX gave no answer to the WebSocket request.");
            }
        }
    }
}
#endif
