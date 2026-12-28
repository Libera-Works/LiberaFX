using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #233 budget and significance (docs/design/quality-lod.md §8.3): the shared world ranks the effects it advances
    // against the active profile's budget. Before each advance it gets the cameras' positions (Unity world space, the
    // hosts' coordinates) and, when the profile changed, its budget; the owners of hidden effects draw nothing
    // (LiberaFxLodViews asks HiddenByBudget). #261: the hidden state is read from Core once per frame for every effect
    // the shared world ranked, also in frames it did not advance (paused, or not queued): Core's report holds until
    // the next decision (its epoch), so a hidden effect stays hidden however often the host advances it.
    internal sealed unsafe partial class LiberaFxSharedSimulation
    {
        private ulong budgetProfile = ulong.MaxValue;
        private static readonly HashSet<Transform> budgetHidden = new HashSet<Transform>();
        // #261: the effects the shared world advanced while a profile was set (Core ranks them); empty without a profile.
        private static readonly HashSet<LiberaFxEffect> budgetMembers = new HashSet<LiberaFxEffect>();
        private static readonly List<LiberaFxEffect> budgetGone = new List<LiberaFxEffect>();
        private static int budgetHiddenFrame = -1;
        private static Camera[] budgetCameras = new Camera[8];
        private static readonly double[] budgetViews = new double[BudgetMaximumViews * 3];
        private const int BudgetMaximumViews = 64;

        [StructLayout(LayoutKind.Sequential)]
        private struct BudgetReport
        {
            public uint state, reason;
            public int priority;
            public uint reserved;
            public double distance, since;
            public ulong serial, cost0, cost1, cost2;
        }

        private static class BudgetNative
        {
#if UNITY_IOS && !UNITY_EDITOR
            private const string Library = "__Internal";
#else
            private const string Library = "liberafx_native";
#endif
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            internal static extern NativeResult libera_effect_world_set_views(ulong world, double* positions, uint count);
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            internal static extern NativeResult libera_effect_world_set_profile_budget(ulong world, ulong profile);
            [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
            internal static extern NativeResult libera_spawnable_host_budget(ulong host, out BudgetReport report);
        }

        /// <summary>Whether the budget hides the effect owning this transform (it or a parent is a hidden owner).</summary>
        internal static bool HiddenByBudget(Transform owner)
        {
            if (budgetMembers.Count == 0) return false;
            if (budgetHiddenFrame != Time.frameCount) ReadBudgetHidden();
            if (budgetHidden.Count == 0) return false;
            for (var node = owner; node; node = node.parent)
                if (budgetHidden.Contains(node)) return true;
            return false;
        }

        // #261: every ranked effect's hidden state as Core reports it now.
        private static void ReadBudgetHidden()
        {
            budgetHiddenFrame = Time.frameCount;
            budgetHidden.Clear();
            foreach (var member in budgetMembers)
            {
                var host = member ? member.PlayingHost : null;
                if (host == null) { budgetGone.Add(member); continue; }
                BudgetReport report;
                try
                {
                    if (BudgetNative.libera_spawnable_host_budget(host.RuntimeHandle, out report) != NativeResult.Ok) continue;
                }
                catch (System.ObjectDisposedException) { budgetGone.Add(member); continue; }
                if (report.state == 1) budgetHidden.Add(member.transform);
            }
            foreach (var gone in budgetGone) budgetMembers.Remove(gone);
            budgetGone.Clear();
        }

        private void BeforeBudgetAdvance()
        {
            var profile = LiberaFxRuntimeProfile.Handle;
            if (profile != budgetProfile && BudgetNative.libera_effect_world_set_profile_budget(world, profile) == NativeResult.Ok)
            {
                budgetProfile = profile;
                if (profile == 0) budgetMembers.Clear(); // no budget: nothing is hidden, nothing to read
            }
            if (Camera.allCamerasCount > budgetCameras.Length) budgetCameras = new Camera[Camera.allCamerasCount * 2];
            var cameras = Camera.GetAllCameras(budgetCameras);
            var count = 0;
            for (var i = 0; i < cameras && count < BudgetMaximumViews; ++i)
            {
                var camera = budgetCameras[i];
                if (!camera || camera.cameraType != CameraType.Game) continue;
                var position = camera.transform.position;
                budgetViews[count * 3] = position.x;
                budgetViews[count * 3 + 1] = position.y;
                budgetViews[count * 3 + 2] = position.z;
                ++count;
            }
            fixed (double* views = budgetViews)
                BudgetNative.libera_effect_world_set_views(world, views, (uint)count);
        }

        // stage: null when nothing advanced.
        private void AfterBudgetAdvance(LiberaFxStage stage)
        {
            if (budgetProfile != 0 && stage != null)
                for (var i = 0; i < stage.ItemCount; ++i)
                    if (stage.ItemEffect(i) is { } effect && effect.PlayingHost != null) budgetMembers.Add(effect);
            budgetHiddenFrame = -1; // the decision changed: read again
        }
    }
}
