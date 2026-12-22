using System.Buffers.Binary;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using Avalonia;
using Avalonia.Media.Imaging;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Main;

/// <summary>
/// #354 libera_preview_pictures with an engine that this test plays: what is asked of it, the sheet, before and after,
/// and the refusals. The Godot side: preview_pictures_smoke and godot_editor_preview.
/// </summary>
internal static class PreviewPicturesTests
{
    public static void Run() => GodotPackagePreviewTests.RunWithDispatcher(VerifyAsync(), TimeSpan.FromMinutes(2));

    private static async Task VerifyAsync()
    {
        foreach (var type in new[] { "asset_mesh", "preview_pictures" }) // requests that PreviewAssetStore sends
            CompiledPreviewProtocol.CreateScene(JsonSerializer.SerializeToUtf8Bytes(new { type, requestId = Guid.NewGuid() }));
        var model = new MainViewModel();
        var peer = Guid.NewGuid();
        var requests = new List<JsonElement>();
        var sequence = 5L;
        string? error = null;
        var reservation = new TcpListener(IPAddress.Loopback, 0);
        reservation.Start();
        var port = ((IPEndPoint)reservation.LocalEndpoint).Port;
        reservation.Stop();
        var host = new McpHost(port);
        await host.StartAsync(model.ActiveGraphProvider, model.PreviewTelemetry, model.PreviewAssets, null, model.Playback, model);
        try
        {
            using var client = new LocalPreviewMcpClient(host);
            await Refused(client, new { }, "No connected engine");

            model.PreviewTelemetry.Connect(peer, 3, bytes =>
            {
                Require(BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(6)) == (ushort)CompiledPreviewKind.Scene, "A request is a scene frame.");
                using var document = JsonDocument.Parse(bytes.AsMemory(CompiledPreviewProtocol.HeaderSize));
                var request = document.RootElement.Clone();
                requests.Add(request);
                var count = request.GetProperty("times").GetArrayLength();
                var size = request.GetProperty("size").GetInt32();
                var reply = JsonSerializer.SerializeToUtf8Bytes(new
                {
                    type = "preview_pictures_result", requestId = request.GetProperty("requestId").GetString(), operation = "pictures",
                    programSequence = sequence, mime = "image/jpeg", size,
                    images = error is null ? Enumerable.Repeat(Convert.ToBase64String(Jpeg), count).ToArray() : [],
                    ended = error is null ? Enumerable.Range(0, count).Select(index => index == count - 1).ToArray() : [], error
                });
                Require(model.PreviewAssets.Receive(peer, reply), "The reply is taken.");
                return Task.CompletedTask;
            }, "127.0.0.1");
            Require(model.PreviewTelemetry.Receive(peer, Encoding.UTF8.GetBytes(
                """{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["previewPictures"]}""")), "Hello is taken.");
            model.PreviewTelemetry.ExpectProgramAcknowledgement(peer, 5);
            model.PreviewTelemetry.AcknowledgeProgram(peer, 5);

            var (note, sheet) = await Call(client, new { times = new[] { 0, 0.05, 0.1 }, size = 64, seed = 3, camera = new[] { 0, 1, -6.5 } });
            var asked = requests.Single();
            Require(asked.GetProperty("times").EnumerateArray().Select(time => (int)Math.Round(time.GetDouble() * 60)).SequenceEqual([0, 3, 6]) &&
                asked.GetProperty("seed").GetInt32() == 3 && asked.GetProperty("camera")[2].GetDouble() == -6.5 &&
                asked.GetProperty("target").GetArrayLength() == 3, "The engine is asked for whole steps, the seed and the camera: " + asked);
            Require(sheet == new PixelSize(3 * 64 + 2 * 4, 64 + 20), $"Three pictures in a row: {sheet}");
            Require(note.GetProperty("ended")[2].GetBoolean() && !note.GetProperty("compared").GetBoolean(), "The note tells the end: " + note);

            (note, sheet) = await Call(client, new { times = new[] { 0, 0.05, 0.1 }, size = 64, seed = 3, camera = new[] { 0, 1, -6.5 }, compare = true });
            Require(note.GetProperty("compared").GetBoolean() && sheet.Height == 2 * (64 + 20) + 4, $"Before stands above after: {sheet}, {note}");
            (note, sheet) = await Call(client, new { size = 64, compare = true });
            Require(!note.GetProperty("compared").GetBoolean() && sheet == new PixelSize(6 * 64 + 5 * 4, 84), $"Other times cannot be compared: {sheet}, {note}");
            (_, sheet) = await Call(client, new { times = Enumerable.Range(0, 10).ToArray(), size = 64 });
            Require(sheet == new PixelSize(8 * 64 + 7 * 4, 2 * 84 + 4), $"Ten pictures take two lines: {sheet}");

            var before = requests.Count;
            await Refused(client, new { times = new[] { 0.1, 0.1 } }, "different times");
            await Refused(client, new { times = new[] { 31.0 } }, "0 to 30");
            await Refused(client, new { size = 1024 }, "64..512");
            await Refused(client, new { camera = new[] { 0, 0, 0 } }, "different places");
            Require(requests.Count == before, "A wrong request never reaches the engine.");
            error = "The effect does not compile: Node X.";
            await Refused(client, new { }, "Node X");
            error = null;
            sequence = 4;
            await Refused(client, new { }, "changed while");
        }
        finally
        {
            await host.StopAsync();
            model.PreviewTelemetry.Disconnect(peer);
            model.PreviewAssets.Disconnect(peer);
            model.DisposeStorageFiles();
        }
        Console.WriteLine("Preview pictures PASS: request, sheet, before and after, refusals.");
    }

    private static async Task<(JsonElement Note, PixelSize Sheet)> Call(LocalPreviewMcpClient client, object arguments)
    {
        using var response = await client.SendAsync("tools/call", new { name = "libera_preview_pictures", arguments });
        var result = response.RootElement.GetProperty("result");
        var content = result.GetProperty("content");
        Require(!result.TryGetProperty("isError", out var failed) || !failed.GetBoolean(), "The tool failed: " + content);
        Require(content[1].GetProperty("mimeType").GetString() == "image/png", "The sheet is a PNG.");
        using var stream = new MemoryStream(Convert.FromBase64String(content[1].GetProperty("data").GetString()!));
        using var bitmap = new Bitmap(stream);
        return (JsonDocument.Parse(content[0].GetProperty("text").GetString()!).RootElement, bitmap.PixelSize);
    }

    private static async Task Refused(LocalPreviewMcpClient client, object arguments, string reason)
    {
        try { await client.CallAsync("libera_preview_pictures", arguments); }
        catch (InvalidOperationException ex) when (ex.Message.Contains(reason, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected a refusal that says '{reason}'.");
    }

    // An 8 x 8 grey JPEG.
    private static readonly byte[] Jpeg = Convert.FromBase64String("/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABALDA4MChAODQ4SERATGCgaGBYWGDEjJR0oOjM9PDkzODdASFxOQERXRTc4UG1RV19iZ2hnPk1xeXBkeFxlZ2P/2wBDARESEhgVGC8aGi9jQjhCY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2NjY2P/wAARCAAIAAgDASIAAhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAX/xAAUEAEAAAAAAAAAAAAAAAAAAAAA/8QAFAEBAAAAAAAAAAAAAAAAAAAAAP/EABQRAQAAAAAAAAAAAAAAAAAAAAD/2gAMAwEAAhEDEQA/AJgAP//Z");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
