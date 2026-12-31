namespace LiberaFx.Unity
{
    /// <summary>What a development build adds to a play (docs/design/foundation-2.md 2.6): the assembly LiberaFx.Unity.Live, which no
    /// finished game has, fills it.</summary>
    internal static class LiberaFxDevelopment
    {
        internal delegate byte[] PlayedCall(byte[] assetBytes, out bool overridden);
        internal delegate void BindingsCall(LiberaFxUnityBindingLookup lookup, byte[] package, LiberaFxUnityBindingAsset bindings);

        /// <summary>#141: the package that is played in the place of the asset's own.</summary>
        internal static PlayedCall Played;
        /// <summary>Adds the engine assets of such a package that the asset's own bindings do not know.</summary>
        internal static BindingsCall AddMissingBindings;

        internal static byte[] PlayedPackage(byte[] assetBytes) => PlayedPackage(assetBytes, out _);

        internal static byte[] PlayedPackage(byte[] assetBytes, out bool overridden)
        {
            overridden = false;
            return Played == null ? assetBytes : Played(assetBytes, out overridden);
        }
    }
}
