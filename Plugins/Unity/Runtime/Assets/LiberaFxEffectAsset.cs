using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    [CreateAssetMenu(menuName = "LiberaFx/Spawnable Package", fileName = "SpawnableEffect")]
    public sealed partial class LiberaFxEffectAsset : ScriptableObject
    {
        [SerializeField] private byte[] packageBytes;
        // #652: the importer has checked these bytes (ValidateBytes), so a play leaves out the check of every byte of its libraries.
        [SerializeField, HideInInspector] private bool importChecked;
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] autoResolvedAssets = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] resourceOverrides = Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] autoResolvedMaterials = Array.Empty<LiberaFxUnityMaterialBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] materialOverrides = Array.Empty<LiberaFxUnityMaterialBinding>();
        // #215/#244: the library bound to each soft Point Set library slot (entry i = slot i). The .lfxp importer's settings
        // (or a .lfxbundle import) set it; nothing is searched.
        [SerializeField] private LazyLoadReference<LiberaFxLibraryAsset>[] softLibraries = Array.Empty<LazyLoadReference<LiberaFxLibraryAsset>>();

        public LazyLoadReference<LiberaFxLibraryAsset>[] SoftLibraries => softLibraries;

        /// <summary>#244: the package bytes with every soft library slot bound to its SoftLibraries entry (loading lazy entries
        /// that are not loaded). Null, with error naming the slot's library, id and output, when a slot is unbound or its
        /// library does not fit. A package without slots is returned as it is. #581: a set library that cannot be loaded is an
        /// empty Point Set, and the log says so once.</summary>
        public byte[] BindSoftLibraries(byte[] bytes, out string error) => BindSoftLibraries(bytes, out error, out _);

        /// <summary>The same; unbound says that a slot has no library yet, not that a library does not fit.</summary>
        internal byte[] BindSoftLibraries(byte[] bytes, out string error, out bool unbound)
        {
            error = "";
            unbound = false;
            HoldPlan(bytes);
            if (HeldPlan(false, out var read) == IntPtr.Zero)
            {
                error = $"{name}: {PlanProblem ?? read.ToString()}";
                return null;
            }
            var libraries = new LiberaFxLibraryAsset[LiberaFxPackage.ReadInfo(bytes).SoftLibraryCount];
            if (libraries.Length == 0) return bytes;
            // Only for a message: it makes the texts of every slot.
            string Slot(int index) => LiberaFxPackage.ReadLibrarySlots(bytes)[index].ToString();
            var held = plans[1] != IntPtr.Zero && boundKeys.Length == libraries.Length;
            for (var index = 0; index < libraries.Length; ++index)
            {
                var set = index < softLibraries.Length && softLibraries[index].isSet;
                var library = set ? softLibraries[index].asset : null;
                if (set && library == null)
                {
                    TellMissing($"LiberaFx: {name} plays without the points of the soft Point Set library {Slot(index)}: the asset that Soft Libraries {index} refers to cannot be loaded. It is missing, or the AssetBundle that holds it is not loaded yet.");
                }
                else if (library == null)
                {
                    unbound = true;
                    error = $"{name} reads the soft Point Set library {Slot(index)}, which is not bound: set Soft Libraries {index} in the .lfxp import settings (or import the effect's .lfxbundle).";
                    return null;
                }
                else if (!library.IsRegistered)
                {
                    error = $"{name}: the library {library.name} of Soft Libraries {index} did not register.";
                    return null;
                }
                libraries[index] = library;
                held = held && ReferenceEquals(boundKeys[index], library ? library.ContentKey : null);
            }
            if (held) return planBytes[1];
            var keys = Array.ConvertAll(libraries, library => library ? library.ContentKey : null);
            var result = LiberaFxPackage.BindPlan(plans[0], libraries, out var plan, out var slot);
            if (result != NativeResult.Ok)
            {
                if (libraries[slot]) LiberaFxPackage.BindLibrary(bytes, slot, libraries[slot].LibraryBytes, out error);
                if (error.Length == 0) error = $"{name}: cannot bind Soft Libraries {slot} ({result}).";
                return null;
            }
            ReleasePlan(1);
            plans[1] = plan;
            planResults[1] = NativeResult.Ok;
            boundKeys = keys;
            return planBytes[1] = LiberaFxPackage.PlanBytes(plan);
        }

        [NonSerialized] private byte[][] boundKeys; // of plans[1]: what its slots read

        [NonSerialized] private HashSet<string> toldMissing;

        private void TellMissing(string message)
        {
            if ((toldMissing ??= new HashSet<string>(StringComparer.Ordinal)).Add(message)) Debug.LogWarning(message, this);
        }

        /// <summary>Whether the first count slots are set.</summary>
        internal bool HasSoftLibraries(uint count)
        {
            if (softLibraries.Length < count) return false;
            for (var index = 0; index < count; ++index)
                if (!softLibraries[index].isSet) return false;
            return true;
        }

        public void SetSoftLibraries(LazyLoadReference<LiberaFxLibraryAsset>[] libraries) =>
            softLibraries = libraries ?? Array.Empty<LazyLoadReference<LiberaFxLibraryAsset>>();

        public byte[] PackageBytes => packageBytes;
        public LiberaFxUnityRenderAssetBinding[] AutoResolvedAssets => autoResolvedAssets;
        public LiberaFxUnityRenderAssetBinding[] ResourceOverrides => resourceOverrides;
        public LiberaFxUnityMaterialBinding[] AutoResolvedMaterials => autoResolvedMaterials;
        public LiberaFxUnityMaterialBinding[] MaterialOverrides => materialOverrides;

        // #203 stage C: a development player logs the dependency table when Unity loads the asset (the editor logs it,
        // and warns about unresolved engine assets, at import).
        private void OnEnable()
        {
            if (!Application.isEditor) ReadAtLoad();
            if (Application.isEditor || !Debug.isDebugBuild || packageBytes == null || packageBytes.Length == 0) return;
            try
            {
                var summary = LiberaFxPackage.DescribeDependencies(LiberaFxPackage.ReadDependencies(packageBytes));
                if (summary.Length > 0) Debug.Log($"LIBERA FX: {name} {summary}");
                // #217: the hard dependencies the build carries (the bindings import resolved) or misses.
                foreach (var problem in CheckDependencies()) Debug.LogWarning("LIBERA FX: " + problem);
            }
            catch (InvalidOperationException) { }
        }

        // #192: true the first time for this text, until the package is another one: the log has a fault of the effect once, not
        // once for each component that plays it.
        [NonSerialized] private readonly System.Collections.Generic.HashSet<string> told = new System.Collections.Generic.HashSet<string>();
        internal bool TellOnce(string text) => told.Add(text);

        // #394: what Core read from the package for its last play, held so that the next one does not read it again: the package itself, and
        // the one with its soft Point Set libraries. Core finds it by all the bytes, so another package never gets an old one.
        [NonSerialized] private readonly IntPtr[] plans = new IntPtr[2];
        [NonSerialized] private readonly byte[][] planBytes = new byte[2][];
        [NonSerialized] private readonly bool[] planRead = new bool[2]; // ReadPlanAhead
        [NonSerialized] private readonly NativeResult[] planResults = new NativeResult[2];

        /// <summary>What the last HoldPlan, or BindSoftLibraries, holds: Core's plan, and with it the pools that Prewarm prepared. Zero: the package was refused, and the result says why.</summary>
        internal IntPtr HeldPlan(bool bound, out NativeResult result)
        {
            result = planResults[bound ? 1 : 0];
            return plans[bound ? 1 : 0];
        }

        /// <summary>Why the last HoldPlan refused the package, where there is more to say than its result; or null.</summary>
        internal string PlanProblem => planProblem;
        [NonSerialized] private string planProblem;

        internal unsafe void HoldPlan(byte[] bytes)
        {
            planProblem = null;
            if (ReferenceEquals(planBytes[0], bytes)) return;
            LetGoOfUnloaded(holders.Count);
            if (!holders.Contains(this)) holders.Add(this);
            LetGo(); // of another package
            LetGoOfDraws();
            ReleasePlan(1);
            var plan = IntPtr.Zero;
            NativeResult result;
            fixed (byte* data = bytes)
            {
                var count = (ulong)(bytes?.LongLength ?? 0);
                // Bytes of a live preview were never with the importer.
                if (!importChecked || !ReferenceEquals(bytes, packageBytes))
                {
                    if ((result = LiberaNative.libera_effect_plan_hold(data, count, out plan)) != NativeResult.Ok) plan = IntPtr.Zero;
                }
                else
                {
                    var text = stackalloc byte[1024];
                    fixed (byte* own = System.Text.Encoding.UTF8.GetBytes(name + "\0"))
                        if ((result = LiberaNative.libera_effect_plan_hold_imported(data, count, own, out plan, text, 1024, out var length)) != NativeResult.Ok)
                        {
                            plan = IntPtr.Zero;
                            if (length != 0) planProblem = System.Text.Encoding.UTF8.GetString(text, (int)Math.Min(length, 1023u));
                        }
                }
            }
            ReleasePlan(0); // after the new one: the same bytes keep their plan
            plans[0] = plan;
            planResults[0] = result;
            planBytes[0] = planProblem == null ? bytes : null; // refused for another effect, which may be gone the next time
        }

        /// <summary>The package that the next Play plays, without its soft libraries; what Core reads of it stays with this asset.</summary>
        internal byte[] HoldPlayedPlan()
        {
            var played = LiberaFxDevelopment.PlayedPackage(packageBytes);
            if (played != null && played.Length != 0) HoldPlan(played);
            return played;
        }

        [NonSerialized] private IntPtr atLoad;

        /// <summary>#589: a worker reads now what the first Play will ask for, and this asset holds it. A game does it when Unity has loaded the asset.</summary>
        internal unsafe void ReadAtLoad()
        {
            LetAtLoadGo();
            if (packageBytes == null || packageBytes.Length == 0) return;
            var threads = NativeThreads.Of(LiberaFxWorkerThreads.ForLoading);
            fixed (byte* data = packageBytes, own = System.Text.Encoding.UTF8.GetBytes(name + "\0"))
                // What cannot be read is left to the start, which says why.
                if (LiberaNative.libera_effect_read_at_load(data, (ulong)packageBytes.LongLength, own, importChecked ? 1u : 0u,
                        LiberaFxGraphics.DrawsNothing ? 0u : 1u, 1, null, &threads, out atLoad) != NativeResult.Ok) atLoad = IntPtr.Zero;
            if (atLoad != IntPtr.Zero && !holders.Contains(this)) holders.Add(this);
        }

        private void LetAtLoadGo()
        {
            if (atLoad != IntPtr.Zero) LiberaNative.libera_effect_at_load_release(atLoad);
            atLoad = IntPtr.Zero;
        }

        /// <summary>#394: what a start asks Core for, read while the game loads. Once for a held plan.</summary>
        internal void ReadPlanAhead(bool bound)
        {
            var place = bound ? 1 : 0;
            if (planRead[place] || plans[place] == IntPtr.Zero) return;
            planRead[place] = true;
            // As LiberaFxUnityBindingLookup.Prepare asks.
            LiberaNative.libera_effect_plan_read_ahead(plans[place], 0, 1);
        }

        private void ReleasePlan(int place)
        {
            planRead[place] = false;
            if (plans[place] != IntPtr.Zero) LiberaNative.libera_effect_plan_release(plans[place]);
            plans[place] = IntPtr.Zero;
            planBytes[place] = null;
        }

        // What the plays of the effect share and had to build (models and pictures): it is there for the next play also when none is left,
        // and goes with this asset or with its package. That of the last play's axes and units. No texture asset may come here: that may
        // be of somebody else (docs/design/limits-and-costs.md, "What stays while an effect is loaded").
        [NonSerialized] private readonly System.Collections.Generic.HashSet<LiberaFxProceduralResource> kept = new System.Collections.Generic.HashSet<LiberaFxProceduralResource>();
        [NonSerialized] private CoordinateBasis keptBasis;

        internal void Keep(LiberaFxProceduralResource made, CoordinateBasis basis)
        {
            if (made.sharedKey == null || made.ReadsFile) return;
            if (!keptBasis.Equals(basis)) LetGo();
            keptBasis = basis;
            if (kept.Add(made)) made.Lease();
        }

        private void LetGo()
        {
            foreach (var made in kept) made.Dispose();
            kept.Clear();
        }

        // Unity calls no OnDisable for an asset that is imported again or deleted, nor for AssetBundle.Unload(true): these are the assets
        // that hold something, asked one by one whether they are still there.
        private static readonly System.Collections.Generic.List<LiberaFxEffectAsset> holders = new System.Collections.Generic.List<LiberaFxEffectAsset>();
        private static int asked;
        static LiberaFxEffectAsset() => LiberaGpuRetirement.Ending += () => { while (holders.Count != 0) holders[0].OnDisable(); };

        /// <summary>Looks at so many of them: one in a frame of the game, all when an effect reads its package.</summary>
        internal static void LetGoOfUnloaded(int count = 1)
        {
            for (; count > 0 && holders.Count != 0; --count)
            {
                asked = (asked + 1) % holders.Count;
                if (!holders[asked]) holders[asked].OnDisable();
            }
        }

        private void OnDisable()
        {
            holders.Remove(this);
            LetGo();
            LetGoOfDraws();
            LetAtLoadGo();
            ReleasePlan(0);
            ReleasePlan(1);
        }

        public void SetPackageBytes(byte[] bytes)
        {
            ReleasePlan(0);
            ReleasePlan(1);
            LetAtLoadGo();
            LetGo();
            LetGoOfDraws();
            packageBytes = bytes;
            importChecked = false;
            told.Clear();
        }

        /// <summary>For the importer, after its check of these bytes.</summary>
        internal void SetImportedPackageBytes(byte[] bytes)
        {
            SetPackageBytes(bytes);
            importChecked = true;
        }

        public void SetResolvedBindings(
            LiberaFxUnityRenderAssetBinding[] resolvedAssets,
            LiberaFxUnityRenderAssetBinding[] overrides,
            LiberaFxUnityMaterialBinding[] resolvedMaterials,
            LiberaFxUnityMaterialBinding[] overrideMaterials)
        {
            autoResolvedAssets = resolvedAssets ?? Array.Empty<LiberaFxUnityRenderAssetBinding>();
            resourceOverrides = overrides ?? Array.Empty<LiberaFxUnityRenderAssetBinding>();
            autoResolvedMaterials = resolvedMaterials ?? Array.Empty<LiberaFxUnityMaterialBinding>();
            materialOverrides = overrideMaterials ?? Array.Empty<LiberaFxUnityMaterialBinding>();
        }
    }
}
