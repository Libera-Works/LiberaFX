using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    internal sealed class LiberaFxDirectRenderNodeInstance : ILiberaFxDrawInspection, IDisposable
    {
        private readonly LiberaFxPreparedRenderNode definition;
        private readonly Transform parent;
        private Matrix4x4 effectToWorld = Matrix4x4.identity;
        private readonly LiberaFxDrawPropertyState[] propertyStates;
        private readonly LiberaFxRenderSubmission[] submissions;
        private readonly Vector4[] inputValues;
        private readonly Dictionary<string, int> inputIndexes;
        private readonly int[] tintPropertyIds;
        private readonly int[] materialParameterPropertyIds;
        private readonly int[] texturePropertyIds;
        private Vector3 localPosition;
        private Vector3 localScale = Vector3.one;
        private Quaternion localRotation = Quaternion.identity;
        private bool disposed;

        private LiberaFxDirectRenderNodeInstance(LiberaFxPreparedRenderNode prepared,
            Transform parent, LiberaFxRenderStatisticsCounter statistics)
        {
            definition = prepared;
            this.parent = parent;
            propertyStates = new LiberaFxDrawPropertyState[prepared.materials.Length];
            submissions = new LiberaFxRenderSubmission[prepared.materials.Length];
            tintPropertyIds = new int[prepared.materials.Length];
            materialParameterPropertyIds = new int[prepared.inputs.Length];
            texturePropertyIds = new int[prepared.textures.Length];
            inputValues = new Vector4[prepared.inputs.Length];
            inputIndexes = new Dictionary<string, int>(StringComparer.Ordinal);

            var propertyCapacity = 3 + prepared.inputs.Length + prepared.textures.Length + prepared.generatedTextures.Length;
            for (var slot = 0; slot < propertyStates.Length; slot++)
            {
                propertyStates[slot] = new LiberaFxDrawPropertyState(propertyCapacity + 1);
                tintPropertyIds[slot] = Shader.PropertyToID(prepared.tintPropertyNames[slot]);
            }
            for (var index = 0; index < prepared.inputs.Length; index++)
            {
                inputIndexes.Add(prepared.inputs[index].id, index);
                var name = prepared.materialParameterPropertyNames[index];
                if (!string.IsNullOrEmpty(name))
                {
                    materialParameterPropertyIds[index] = Shader.PropertyToID(name);
                }
            }
            for (var index = 0; index < prepared.textures.Length; index++)
            {
                texturePropertyIds[index] = Shader.PropertyToID(prepared.textures[index].name);
            }
        }

        public Matrix4x4 worldMatrix { get; private set; }
        public Vector3 LocalPosition => localPosition;
        public Vector3 LocalScale => localScale;
        public Quaternion LocalRotation => localRotation;
        public IReadOnlyList<LiberaFxRenderSubmission> Submissions => submissions;
        public string nodeId => definition.nodeId;

        internal static LiberaFxDirectRenderNodeInstance Create(Transform parent,
            LiberaFxPreparedRenderNode prepared, LiberaFxRenderStatisticsCounter statistics,
            Func<string, string, Texture> generatedTexture = null)
        {
            var instance = new LiberaFxDirectRenderNodeInstance(prepared, parent, statistics);
            try
            {
                for (var slot = 0; slot < instance.submissions.Length; slot++)
                {
                    var submission = new LiberaFxRenderSubmission(instance.propertyStates[slot], statistics)
                    {
                        owner = parent,
                        useMeshRendererLighting = true
                    };
                    instance.submissions[slot] = submission;
                    submission.Configure(prepared.mesh, prepared.materials[slot], slot,
                        parent.gameObject.layer, statistics);
                }
                instance.SetStaticTextures();
                foreach (var binding in prepared.generatedTextures)
                {
                    var texture = generatedTexture?.Invoke(binding.producerNodeId, binding.outputId);
                    if (!texture) throw new InvalidOperationException("Generated material texture is unavailable.");
                    instance.propertyStates[binding.slot].SetTexture(Shader.PropertyToID(binding.name), texture);
                }
                return instance;
            }
            catch
            {
                instance.Dispose();
                throw;
            }
        }

        internal void Update(NativeInstance.NativeSpawnableHostBase host, bool rootScope,
            byte[] containerId, ulong instanceId, double localTime)
        {
            if (disposed || !parent)
            {
                return;
            }
            // Effect world is the host world under the coordinate basis, never the owner's transform.
            effectToWorld = host != null ? host.CoordinateBasis.EffectToHostMatrix() : Matrix4x4.identity;
            for (var index = 0; index < definition.inputs.Length; index++)
            {
                inputValues[index] = ReadInput(host, rootScope, containerId, instanceId,
                    definition.inputs[index]);
            }

            var position = Value("position");
            var rotation = Value("rotation");
            var scale = Value("scale");
            localPosition = new Vector3(position.x, position.y, position.z);
            localScale = new Vector3(scale.x, scale.y, scale.z);
            localRotation = definition.worldRotation
                ? Quaternion.AngleAxis(rotation.z, Vector3.forward) *
                  Quaternion.AngleAxis(-rotation.y, Vector3.up) *
                  Quaternion.AngleAxis(-rotation.x, Vector3.right)
                : Quaternion.Euler(rotation.x, rotation.y, rotation.z);

            var tint = Value("tint");
            for (var slot = 0; slot < propertyStates.Length; slot++)
            {
                propertyStates[slot].SetVector(tintPropertyIds[slot], tint);
            }
            for (var index = 0; index < definition.inputs.Length; index++)
            {
                var parameter = definition.inputs[index].materialParameter;
                if (parameter == null)
                {
                    continue;
                }
                var value = inputValues[index];
                var propertyId = materialParameterPropertyIds[index];
                if (parameter.kind == "scalar")
                {
                    propertyStates[parameter.slot].SetFloat(propertyId, value.x);
                }
                else
                {
                    propertyStates[parameter.slot].SetVector(propertyId, value);
                }
            }

            worldMatrix = BuildWorldMatrix();
            for (var index = 0; index < submissions.Length; index++)
            {
                submissions[index].layer = parent.gameObject.layer;
                submissions[index].SetMatrix(worldMatrix);
                submissions[index].enabled = true;
            }
        }

        private Matrix4x4 BuildWorldMatrix()
        {
            if (!definition.billboard)
            {
                return effectToWorld * Matrix4x4.TRS(localPosition, localRotation, localScale);
            }
            if (!definition.billboardCamera)
            {
                throw new InvalidOperationException("Billboard camera was destroyed while the effect was running.");
            }
            var basisRotation = Quaternion.LookRotation(effectToWorld.GetColumn(2), effectToWorld.GetColumn(1));
            var rotation = Quaternion.Inverse(basisRotation) *
                definition.billboardCamera.transform.rotation * localRotation;
            return effectToWorld * Matrix4x4.TRS(localPosition, rotation, localScale);
        }

        private void SetStaticTextures()
        {
            for (var index = 0; index < definition.textures.Length; index++)
            {
                var texture = definition.textures[index];
                propertyStates[texture.slot].SetTexture(texturePropertyIds[index], texture.texture);
            }
        }

        private Vector4 ReadInput(NativeInstance.NativeSpawnableHostBase host, bool rootScope,
            byte[] containerId, ulong instanceId, LiberaFxRenderInputPayload input)
        {
            if (string.IsNullOrEmpty(input.sourceNodeId))
            {
                var defaults = input.defaults;
                return new Vector4((float)defaults[0],
                    input.width > 1 ? (float)defaults[1] : 0,
                    input.width > 2 ? (float)defaults[2] : 0,
                    input.width > 3 ? (float)defaults[3] : 0);
            }
            NativeResult result;
            NativeValue value;
            if (rootScope)
            {
                result = host.ReadRootValue(input.sourceNodeBytes, out value);
            }
            else
            {
                result = host.ReadChildValue(containerId, instanceId, input.sourceNodeBytes, out value);
            }
            if (result != NativeResult.Ok)
            {
                throw new InvalidOperationException(
                    "Could not read render source " + input.sourceNodeId + ": " + result);
            }
            if (value.ComponentCount > 4 || input.sourceComponent + input.width > value.ComponentCount)
            {
                throw new InvalidOperationException(
                    "Render source component selection exceeds its native value width.");
            }
            var first = Component(value, input.sourceComponent);
            var second = input.width > 1 ? Component(value, input.sourceComponent + 1) : 0;
            var third = input.width > 2 ? Component(value, input.sourceComponent + 2) : 0;
            var fourth = input.width > 3 ? Component(value, input.sourceComponent + 3) : 0;
            return new Vector4(ToUnityFloat(first), ToUnityFloat(second),
                ToUnityFloat(third), ToUnityFloat(fourth));
        }

        private Vector4 Value(string id)
        {
            if (!inputIndexes.TryGetValue(id, out var index))
            {
                throw new InvalidOperationException("Render node is missing the " + id + " input.");
            }
            return inputValues[index];
        }

        private static double Component(NativeValue value, int component)
        {
            if (component == 0)
            {
                return value.X;
            }
            if (component == 1)
            {
                return value.Y;
            }
            if (component == 2)
            {
                return value.Z;
            }
            return value.W;
        }

        private static float ToUnityFloat(double value)
        {
            if (!LiberaFxUnityBindingLookup.IsFiniteFloat(value))
            {
                throw new InvalidOperationException(
                    "Native render value cannot be represented as a finite Unity float.");
            }
            return (float)value;
        }

        public void Dispose()
        {
            if (disposed)
            {
                return;
            }
            disposed = true;
            foreach (var submission in submissions)
            {
                if (submission != null)
                {
                    submission.Dispose();
                }
            }
        }
    }
}
