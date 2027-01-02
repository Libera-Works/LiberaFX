using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffectAsset
    {
        // What a play reads about the effect's draws, for the next play: of this asset's own package and bindings, and of the last play's
        // axes, units and Render View (docs/design/limits-and-costs.md, "What stays while an effect is loaded").
        [NonSerialized] private LiberaFxPreparedDraws draws;
        [NonSerialized] private CoordinateBasis drawsBasis;
        [NonSerialized] private LiberaFxName drawsView; // #580
        [NonSerialized] private readonly LiberaFxDrawInputs drawInputs = new LiberaFxDrawInputs();

        internal LiberaFxPreparedDraws DrawsForTest => draws;

        /// <summary>The draws of the package that host plays; the caller disposes them. played: this asset's package, as HoldPlan has it. renderView: what the game chose for the play, and
        /// playView what comes of it. owner: for the log.</summary>
        internal LiberaFxPreparedDraws PreparedDraws(NativeSpawnableHost host, byte[] played, CoordinateBasis basis, string renderView,
            LiberaFxName playView, UnityEngine.Object owner)
        {
            if (draws != null && drawsBasis.Equals(basis) && drawsView == playView && drawInputs.Same(this)) return draws.Lease();
            LetGoOfDraws();
            draws = LiberaFxPreparedDraws.Read(host, played, new LiberaFxUnityBindingLookup(null, this) { effectName = owner.name, playView = renderView });
            drawsBasis = basis;
            drawsView = playView;
            drawInputs.Note(this); // after it, as it may have been the first to ask for the project's lists
            return draws.Lease();
        }

        private void LetGoOfDraws()
        {
            draws?.Dispose();
            draws = null;
        }

        /// <summary>Play has ended, or the project has imported something: the next play reads the draws again. Those that play keep theirs.</summary>
        internal static void LetGoOfAllDraws()
        {
            foreach (var asset in Resources.FindObjectsOfTypeAll<LiberaFxEffectAsset>()) asset.LetGoOfDraws();
        }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void PlayBegins()
        {
            LiberaFxSpriteQuad.PlayEnded = false;
            LetGoOfAllDraws(); // of the editor's previews
            Application.quitting -= PlayEnds;
            Application.quitting += PlayEnds;
        }

        // In the editor the assets stay when Play ends, and the next Play begins like a new game.
        private static void PlayEnds()
        {
            LiberaFxSpriteQuad.PlayEnded = true;
            LetGoOfAllDraws();
        }
    }
}
