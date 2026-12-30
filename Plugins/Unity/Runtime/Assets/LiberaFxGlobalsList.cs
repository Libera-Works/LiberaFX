using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#290: an imported project.lfxsettings, the editor's list of the project's globals and render target slots. In a Resources
    /// folder it is what <see cref="LiberaFxGlobals"/> knows the names, types and initial values from, and
    /// <see cref="LiberaFxRenderTargetSlots"/> the slots, also in a build.</summary>
    public sealed class LiberaFxGlobalsList : ScriptableObject
    {
        [SerializeField, HideInInspector] private byte[] globals; // #589: the block of LiberaFxGlobals
        [SerializeField, HideInInspector] private byte[] renderTargetSlots; // #589: the block of LiberaFxRenderTargetSlots

        internal byte[] Globals => globals;
        internal byte[] RenderTargetSlots => renderTargetSlots;

        internal static LiberaFxGlobalsList Create(byte[] globals, byte[] renderTargetSlots)
        {
            var list = CreateInstance<LiberaFxGlobalsList>();
            list.globals = globals;
            list.renderTargetSlots = renderTargetSlots;
            return list;
        }
    }
}
