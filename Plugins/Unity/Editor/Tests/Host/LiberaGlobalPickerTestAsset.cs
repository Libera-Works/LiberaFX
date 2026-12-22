using LiberaFx.Unity;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // What LiberaGlobalPickerVerification edits and saves. Unity loads an asset only when its class has a file of its own.
    public sealed class LiberaGlobalPickerTestAsset : ScriptableObject
    {
        public LiberaFxGlobalId any;
        [LiberaFxGlobal(LiberaFxGlobalKind.InputSignal)] public LiberaFxGlobalId heard;
        public LiberaFxGlobalId preset = new LiberaFxGlobalId("11b2c3d4-e5f6-4789-8abc-def012345678"); // a default from code
    }
}
