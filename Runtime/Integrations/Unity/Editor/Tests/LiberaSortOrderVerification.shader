// Draw order spike (#130, docs/design/sort-order.md §5): a flat translucent colour on a quad. Procedural draws
// (Graphics.DrawMeshInstancedProcedural / RenderMeshPrimitives, like Libera's CPU sprite path) place the quad
// from _Center, _Right and _Up (world half vectors); MeshRenderer quads set _UseObject = 1 and use their transform.
Shader "Hidden/LiberaFx/Verification/SortOrder"
{
    Properties
    {
        _Color ("Color", Vector) = (1, 0, 0, 0.6)
        _Center ("Center", Vector) = (0, 0, 0, 0)
        _Right ("Right", Vector) = (0.5, 0, 0, 0)
        _Up ("Up", Vector) = (0, 0.5, 0, 0)
        _UseObject ("Use Object", Float) = 0
    }
    SubShader
    {
        Tags { "Queue"="Transparent" "RenderType"="Transparent" "IgnoreProjector"="True" }
        Cull Off
        ZWrite Off
        ZTest LEqual
        Pass
        {
            Blend SrcAlpha OneMinusSrcAlpha
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #include "UnityCG.cginc"

            float4 _Color;
            float4 _Center;
            float4 _Right;
            float4 _Up;
            float _UseObject;

            float4 vert(float4 vertex : POSITION) : SV_POSITION
            {
                float3 world = _UseObject > 0.5
                    ? mul(unity_ObjectToWorld, float4(vertex.xyz, 1)).xyz
                    : _Center.xyz + vertex.x * 2 * _Right.xyz + vertex.y * 2 * _Up.xyz;
                return mul(UNITY_MATRIX_VP, float4(world, 1));
            }

            float4 frag() : SV_Target
            {
                return _Color;
            }
            ENDCG
        }
    }
}
