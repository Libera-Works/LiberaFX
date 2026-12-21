using LiberaFx.Services.Preview;
using System.Text.Json;

// Pure managed contract of the editor's endpoint descriptor: no UI, engine, native library, filesystem or network.
internal static class LiveGameDebugDisconnectTests
{
    public static void Run()
    {
        // The debug lease itself (attach, takeover, late disconnect) is Core's: Core/tests/Live/LiveGameTests.cpp.
        var oldEndpoint = JsonSerializer.Deserialize<LiveGameEndpoint>(
            """{"protocol":1,"session":"0123456789abcdef0123456789abcdef","engine":"Unity","transport":"isolated-local-spool","supportedUpdate":"restart-root-render-v1-v2","process":1}""",
            new JsonSerializerOptions(JsonSerializerDefaults.Web))!;
        Require(oldEndpoint.DebugDisconnect is null, "Legacy descriptor acquired a false cleanup capability.");
        Require(oldEndpoint != (oldEndpoint with { DebugDisconnect = "debug-lease-v1" }),
            "Capability change must require an explicit reconnect.");
    }
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
