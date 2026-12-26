namespace LiberaFx.Unity
{
    // The settings that need Unity. LiberaFxHostQuality.cs also compiles without it (Plugins/Unity/Tests).
    public static partial class LiberaFxQuality
    {
        /// <summary>
        /// #150: width and height of the sum of the fake lights against the picture, for example 0.5; 0 (the start value) is automatic,
        /// about 540 lines. A negative number or one that is not finite changes nothing.
        /// </summary>
        public static double FakeLightResolution
        {
            get => LiberaFxFakeLights.Resolution;
            set => LiberaFxFakeLights.Resolution = value;
        }

        /// <summary>The size that this camera used for its last picture, 1 to 0.25; 0 while it sees no fake light.</summary>
        public static double UsedFakeLightResolution(UnityEngine.Camera camera) => LiberaFxFakeLights.UsedResolution(camera);
    }
}
