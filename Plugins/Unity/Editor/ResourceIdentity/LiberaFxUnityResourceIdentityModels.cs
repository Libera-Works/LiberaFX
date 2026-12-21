#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    public enum LiberaFxUnityProjectIdentityState
    {
        Ready,
        Unregistered,
        CloneDecisionRequired,
        QueryFailure
    }

    [Serializable]
    public sealed class LiberaFxUnityResourceProbeResult
    {
        public string status;
        public string actualKind;
        public string detail;

        internal LiberaFxUnityResourceProbeResult(string resultStatus, string kind = "", string message = "")
        {
            status = resultStatus;
            actualKind = kind;
            detail = message;
        }
    }

    [Serializable]
    public sealed class LiberaFxUnityShaderParameter
    {
        // This is engine metadata only. The Libera parameter GUID is allocated separately
        // and must be explicitly bound to this property by the author.
        public string name;
        public string kind;
        public int association = 2;
        public int index = -1;
        public string defaultValueJson;
        public string minimumJson;
        public string maximumJson;
    }

    [Serializable]
    internal sealed class UnityShaderPropertyBinding
    {
        public string name;
        public int association;
        public int index;
    }

    [Serializable]
    internal sealed class UnityResourceIdentityRequestBinding
    {
        public string format;
        public string value;
    }

    [Serializable]
    internal sealed class UnityResourceIdentityRequest
    {
        public string type;
        public string requestId;
        public string operation;
        public string projectId;
        public UnityResourceIdentityRequestBinding binding;
        public UnityResourceIdentityRequestBinding resourceBinding;
        public UnityResourceIdentityRequestBinding parameterBinding;
        public UnityRuntimeBindingDeliveryResource[] resources;
    }

    [Serializable]
    internal sealed class UnityRuntimeBindingDeliveryResource
    {
        public string resourceId;
        public string kind;
        public UnityResourceIdentityRequestBinding binding;
        public UnityRuntimeBindingDeliveryParameter[] parameters;
    }

    [Serializable]
    internal sealed class UnityRuntimeBindingDeliveryParameter
    {
        public string parameterId;
        public string name;
        public string kind;
        public UnityResourceIdentityRequestBinding binding;
    }

    [Serializable]
    internal sealed class UnityResourceIdentityProject
    {
        public string engine = "Unity";
        public string projectId;
    }

    [Serializable]
    internal sealed class UnityResourceIdentityReply
    {
        public string type = "resource_identity_result";
        public string requestId;
        public string operation;
        public string status;
        public string projectState;
        public UnityResourceIdentityProject project;
        public string actualKind;
        public string detail;
        public LiberaFxUnityShaderParameter[] parameters;
        public string assetPath;
    }

}
#endif
