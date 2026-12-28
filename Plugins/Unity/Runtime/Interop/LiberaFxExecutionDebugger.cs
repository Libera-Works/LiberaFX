using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            public NativeResult DebugGeneration(out ulong generation) =>
                LiberaNative.libera_spawnable_debug_generation(handle, out generation);

            public NativeResult AttachDebugger(ulong generation, byte[] container, ulong instance, string invitation)
            {
                if (container != null && container.Length != 16) return NativeResult.InvalidArgument;
                var text = invitation == null ? null : System.Text.Encoding.UTF8.GetBytes(invitation + "\0");
                fixed (byte* scope = container, invited = text)
                    return LiberaNative.libera_spawnable_debug_attach(handle, generation, scope, instance, invited);
            }

            public NativeResult SubmitDebugger(byte operation, double time = 0, double delta = 0,
                byte[] container = null, ulong instance = 0, string node = null, string name = null)
            {
                if (container != null && container.Length != 16) return NativeResult.InvalidArgument;
                if (node != null && !Guid.TryParse(node, out _)) return NativeResult.InvalidArgument;
                var id = node == null ? null : new NativeSignal(node).Id;
                var utf8 = name == null ? null : System.Text.Encoding.UTF8.GetBytes(name + "\0");
                if (name != null && name.IndexOf('\0') >= 0) return NativeResult.InvalidArgument;
                fixed (byte* scope = container, nodeId = id, text = utf8)
                    return LiberaNative.libera_spawnable_debug_submit(handle, operation, time, delta, scope, instance, nodeId, text);
            }

            public NativeResult PollDebugger(out NativeResult result) =>
                LiberaNative.libera_spawnable_debug_poll(handle, out result);
            public NativeResult DetachDebugger() => LiberaNative.libera_spawnable_debug_detach(handle);
        }
    }
}
