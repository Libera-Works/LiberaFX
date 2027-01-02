using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// What is read about the draws of an effect before it plays: its scope and those of its Spawnable Groups, with the project's assets in
    /// them, and the quad of its sprites. Nothing changes it afterwards, so all plays of an effect use one
    /// (LiberaFxEffectAsset.PreparedDraws). It goes with the last that uses it, as the quad does.
    /// </summary>
    internal sealed class LiberaFxPreparedDraws : IDisposable
    {
        internal LiberaFxPreparedScope root;
        internal readonly Dictionary<LiberaFxTemplateKey, LiberaFxPreparedScope> templates = new Dictionary<LiberaFxTemplateKey, LiberaFxPreparedScope>();
        internal string[] unmerged; // of all scopes, each once (#300)
        internal readonly List<LiberaFxProjectDraw> projectDraws = new List<LiberaFxProjectDraw>(); // #302: of all scopes, one of each name
        internal LiberaFxNodePackUse[] nodePacks; // #327
        private List<(string mesh, uint slot)> plainSlots; // #647: LiberaFxUnityBindingLookup.plainSlots
        private readonly LiberaFxSpriteQuad quad = new LiberaFxSpriteQuad();
        private int uses = 1;

        internal static LiberaFxPreparedDraws Read(NativeSpawnableHost host, byte[] packageBytes, LiberaFxUnityBindingLookup bindings)
        {
            var draws = new LiberaFxPreparedDraws();
            try
            {
                draws.ReadScopes(host, packageBytes, bindings);
                return draws;
            }
            catch
            {
                draws.Dispose();
                throw;
            }
        }

        private void ReadScopes(NativeSpawnableHost host, byte[] packageBytes, LiberaFxUnityBindingLookup bindings)
        {
            // Core reads the package header (#139): Unity keeps no parser of its own.
            var package = LiberaFxPackage.ReadInfo(packageBytes);
            var result = host.GetRootPayload(SpawnableTemplatePayloadKind.RenderConfiguration, out var render);
            if (result != NativeResult.Ok) throw new InvalidOperationException("Native render/GPU metadata access failed: " + result + ".");
            result = host.GetTemplateCount(out var count);
            if (result != NativeResult.Ok) throw new InvalidOperationException("Could not read the Spawnable Groups: " + result + ".");
            root = bindings.Prepare("root", render ?? Array.Empty<byte>(), host, 0);
            root.procedural?.Open(host);
            if (package.AutoDestroyWhenIdle && !package.RootEmissionKeepAlive && !package.RootGpuLifetimeKnown && root.gpuContainerCount != 0) // #290
                throw new NotSupportedException(LiberaFxPackage.NoLongestLifetime);
            for (ulong index = 0; index < count; ++index)
            {
                if (host.GetTemplateId(index, out var id) != NativeResult.Ok || id == null || id.Length != 16)
                    throw new InvalidOperationException("Could not read a valid native template identity.");
                var key = new LiberaFxTemplateKey(id);
                if (host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.RenderConfiguration, out render) != NativeResult.Ok)
                    throw new InvalidOperationException("Could not read template payload for " + key + ".");
                if (templates.ContainsKey(key)) throw new InvalidOperationException("Duplicate native template identity " + key + ".");
                var prepared = bindings.Prepare(key.ToString(), render, host, 1 + (uint)index);
                prepared.containerId = id;
                templates.Add(key, prepared);
                prepared.procedural?.Open(host);
            }
            var reasons = new List<string>();
            var packs = new List<LiberaFxNodePackUse>();
            foreach (var scope in Scopes())
            {
                foreach (var reason in scope.unmerged) if (!reasons.Contains(reason)) reasons.Add(reason);
                foreach (var draw in scope.projectDraws) if (!projectDraws.Exists(item => item.name == draw.name)) projectDraws.Add(draw);
                foreach (var particle in scope.cpuParticles) particle.quad = quad;
                foreach (var gpu in scope.gpuPrograms)
                {
                    gpu.quad = quad;
                    foreach (var pack in gpu.program.nodePacks)
                        if (!packs.Exists(item => item.Id == pack.Id)) packs.Add(pack);
                }
            }
            unmerged = reasons.ToArray();
            nodePacks = packs.ToArray();
            plainSlots = bindings.plainSlots;
        }

        /// <summary>Core has the sentence about them for the log, for each play.</summary>
        internal void TellPlainSlots(NativeSpawnableHost host)
        {
            foreach (var (mesh, slot) in plainSlots) host.Core.ModelWithoutMaterial(mesh, slot);
        }

        private IEnumerable<LiberaFxPreparedScope> Scopes()
        {
            if (root != null) yield return root;
            foreach (var scope in templates.Values) yield return scope;
        }

        /// <summary>#391: what is off at the Feature Level of the renderer in use is not drawn.</summary>
        internal void SetLevel(int featureLevel, double unitsPerMetre)
        {
            void Set(LiberaFxLodLevels levels)
            {
                if (levels == null) return;
                levels.featureLevel = featureLevel;
                levels.unitsPerMetre = unitsPerMetre;
            }
            Set(root.levels);
            foreach (var scope in templates.Values) Set(scope.levels);
        }

        internal LiberaFxPreparedDraws Lease()
        {
            if (uses == 0) throw new ObjectDisposedException(nameof(LiberaFxPreparedDraws));
            ++uses;
            return this;
        }

        // #439: what Core described and copied is native memory.
        public void Dispose()
        {
            if (uses == 0 || --uses != 0) return;
            foreach (var scope in Scopes()) scope.procedural?.Dispose();
            quad.Dispose(); // what still draws with it has a use of its own
        }

        internal Mesh QuadForTest => quad.Mesh;
    }

    /// <summary>
    /// What a preparation read of the project, to see whether it would read the same again: a game can change a material of its bindings in
    /// place. Compared as the same objects, without an allocation; a destroyed one is none.
    /// </summary>
    internal sealed class LiberaFxDrawInputs
    {
        private readonly List<object> objects = new List<object>();
        private readonly List<int> numbers = new List<int>();
        private int objectAt, numberAt;
        private bool noting, same;

        internal void Note(LiberaFxEffectAsset asset)
        {
            objects.Clear();
            numbers.Clear();
            noting = true;
            See(asset);
        }

        internal bool Same(LiberaFxEffectAsset asset)
        {
            noting = false;
            same = true;
            objectAt = numberAt = 0;
            See(asset);
            return same && objectAt == objects.Count && numberAt == numbers.Count;
        }

        private void See(LiberaFxEffectAsset asset)
        {
            One(LiberaFxGraphics.DrawsNothing ? 1 : 0);
            One(LiberaFxProjectShaders.Current);
            One(LiberaFxRenderTargetSlots.Definitions);
            See(asset.AutoResolvedAssets);
            See(asset.ResourceOverrides);
            See(asset.AutoResolvedMaterials);
            See(asset.MaterialOverrides);
            One(asset.Textures.Length);
            foreach (var binding in asset.Textures)
            {
                One(binding.nodeId);
                One(binding.content);
                One(binding.userPicture ? 1 : 0);
                See(binding.texture);
            }
        }

        private void See(LiberaFxUnityRenderAssetBinding[] bindings)
        {
            One(bindings.Length);
            foreach (var binding in bindings)
            {
                One(binding);
                if (binding == null) continue;
                One(binding.assetIdentity);
                var mesh = binding.mesh;
                One(mesh ? mesh : null);
                if (mesh) One(mesh.subMeshCount);
                See(binding.texture);
                One(binding.defaultMaterials?.Length ?? -1);
                if (binding.defaultMaterials != null) foreach (var material in binding.defaultMaterials) See(material);
                One(binding.defaultTintPropertyNames?.Length ?? -1);
                if (binding.defaultTintPropertyNames != null) foreach (var name in binding.defaultTintPropertyNames) One(name);
            }
        }

        private void See(LiberaFxUnityMaterialBinding[] bindings)
        {
            One(bindings.Length);
            foreach (var binding in bindings)
            {
                One(binding);
                if (binding == null) continue;
                One(binding.assetIdentity);
                One(binding.tintPropertyName);
                See(binding.material);
                One(binding.parameterMappings?.Length ?? -1);
                if (binding.parameterMappings == null) continue;
                foreach (var mapping in binding.parameterMappings)
                {
                    One(mapping?.authoredName);
                    One(mapping?.unityPropertyName);
                }
            }
        }

        private void See(Texture texture)
        {
            One(texture ? texture : null);
            if (!texture) return;
            One(texture.width);
            One(texture.height);
        }

        private void See(Material material)
        {
            One(material ? material : null);
            if (material) One(material.shader);
        }

        private void One(object value)
        {
            if (noting) objects.Add(value);
            else if (same) same = objectAt < objects.Count && ReferenceEquals(objects[objectAt++], value);
        }

        private void One(int value)
        {
            if (noting) numbers.Add(value);
            else if (same) same = numberAt < numbers.Count && numbers[numberAt++] == value;
        }
    }
}
