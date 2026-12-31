using System.Runtime.CompilerServices;

[assembly: InternalsVisibleTo("LiberaFx.Unity.Editor")]
[assembly: InternalsVisibleTo("LiberaFx.Unity.Editor.Tests")]
[assembly: InternalsVisibleTo("LiberaFx.Unity.Live")]
// The URP feature records render target slots and reads the Distortion slot (LiberaFxRenderTargetDraw).
[assembly: InternalsVisibleTo("LiberaFx.Unity.Universal")]
// The Timeline clip shows an effect at the director's time outside Play Mode.
[assembly: InternalsVisibleTo("LiberaFx.Unity.Timeline")]
