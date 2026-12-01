Shader "Hidden/Libra/Private GPU Ordered Ribbon"
{
    SubShader
    {
        Pass
        {
            Cull Off ZWrite Off ZTest Always
            Blend SrcAlpha OneMinusSrcAlpha
            HLSLPROGRAM
            #pragma target 5.0
            #pragma vertex Vert
            #pragma fragment Frag
            StructuredBuffer<float4> _RibbonVertices;
            StructuredBuffer<uint> _RibbonState, _ParticleReceipt, _ParticleSelector;
            StructuredBuffer<uint> _RibbonGuard;
            uint _ExpectedSelector, _Capacity, _Planes, _Profile, _TrailPoints;
            uint _ExpectedScopeLow, _ExpectedScopeHigh, _ExpectedNonceLow, _ExpectedNonceHigh;
            float4x4 _ViewProjection;
            struct Output { float4 position : SV_POSITION; float4 color : COLOR0; nointerpolation float valid : TEXCOORD0; float2 uv : TEXCOORD1; };
            Output Vert(uint id : SV_VertexID)
            {
                Output o;
                o.position=float4(0,0,0,1); o.color=0; o.valid=0; o.uv=0;
                if ((_Planes!=1u && _Planes!=2u) || _Profile>1u ||
                    (_TrailPoints!=0u && (_TrailPoints<2u || _TrailPoints>8u || _Capacity>64u))) return o;
                bool indirect=_Planes==2u || _Profile!=0u || _TrailPoints!=0u;
                uint gn,gs; _RibbonGuard.GetDimensions(gn,gs);
                if (gn!=(indirect?12u:8u) || gs!=4u) return o;
                if (_RibbonGuard[0]!=1u || _RibbonGuard[1]!=_ExpectedScopeLow ||
                    _RibbonGuard[2]!=_ExpectedScopeHigh || _RibbonGuard[3]!=_ExpectedSelector ||
                    _RibbonGuard[4]!=_ExpectedNonceLow || _RibbonGuard[5]!=_ExpectedNonceHigh ||
                    _RibbonGuard[6]!=_Planes || _RibbonGuard[7]!=_Capacity) return o;
                uint n,s; _RibbonState.GetDimensions(n,s);
                if (n != 20u || s != 4u) return o;
                if (_RibbonState[0] != 1u || _RibbonState[10] != _ExpectedSelector ||
                    _RibbonState[16] != (_TrailPoints!=0u?2u:1u) || _RibbonState[17] != _Capacity ||
                    _Capacity == 0u || _Capacity > 256u ||
                    _RibbonState[14] > (_TrailPoints!=0u?_Capacity*(_TrailPoints-1u):_Capacity-1u) ||
                    _RibbonState[15] < _RibbonState[14]*6u*_Planes ||
                    _RibbonState[15] > _RibbonState[14]*6u*_Planes*(_Profile!=0u?16u:1u) ||
                    _RibbonState[15]%(6u*_Planes)!=0u || _RibbonState[18] != _Planes-1u ||
                    _RibbonState[19] != (_Profile|(_TrailPoints<<8u)))
                    return o;
                _ParticleReceipt.GetDimensions(n,s); if (n != 9u || s != 4u || _ParticleReceipt[0] != 1u) return o;
                _ParticleSelector.GetDimensions(n,s); if (n != 1u || s != 4u || _ParticleSelector[0] != _ExpectedSelector) return o;
                for (uint j=0u;j<9u;++j) if (_RibbonState[1u+j] != _ParticleReceipt[j]) return o;
                if (_ParticleReceipt[1]!=_RibbonGuard[1] || _ParticleReceipt[2]!=_RibbonGuard[2] ||
                    _ParticleReceipt[7]!=_RibbonGuard[4] || _ParticleReceipt[8]!=_RibbonGuard[5]) return o;
                if ((_ExpectedScopeLow|_ExpectedScopeHigh)==0u || _ExpectedScopeHigh>0x7fffffffu ||
                    (_ExpectedNonceLow|_ExpectedNonceHigh)==0u || _ExpectedNonceHigh>0x7fffffffu ||
                    _ParticleReceipt[4]>0x7fffffffu || _ParticleReceipt[5]>_Capacity ||
                    (_ParticleReceipt[6]>>1u)==0u || (_ParticleReceipt[6]>>1u)==0x7fffffffu ||
                    _ExpectedSelector!=((((_ParticleReceipt[6]>>1u)+1u)<<1u)|((_ParticleReceipt[6]&1u)^1u)) ||
                    _RibbonState[11]>_Capacity || _RibbonState[12]!=_ParticleReceipt[3] ||
                    _RibbonState[13]!=_ParticleReceipt[4] ||
                    ((_RibbonState[11]==0u)!=((_RibbonState[12]|_RibbonState[13])==0u))) return o;
                if (indirect && (_RibbonGuard[8]!=_RibbonState[15] || _RibbonGuard[9]!=1u ||
                    _RibbonGuard[10]!=0u || _RibbonGuard[11]!=0u)) return o;
                _RibbonVertices.GetDimensions(n,s);
                if (n != _Capacity*(_TrailPoints!=0u?_TrailPoints-1u:1u)*18u*_Planes*(_Profile!=0u?16u:1u) ||
                    s != 16u || id >= _RibbonState[15]) return o;
                float4 vertex=_RibbonVertices[id*3u],color=_RibbonVertices[id*3u+1u],extra=_RibbonVertices[id*3u+2u];
                if (!all(isfinite(vertex)) || !all(isfinite(color)) || !all(isfinite(extra)) ||
                    vertex.w<0 || vertex.w>1 || (extra.x!=0 && extra.x!=1)) return o;
                float3 p=vertex.xyz;
                float4 projected=mul(_ViewProjection,float4(p,1));
                if (!all(isfinite(projected))) return o;
                o.position=projected;
                o.color=color; o.valid=1; o.uv=float2(vertex.w,extra.x);
                return o;
            }
            float4 Frag(Output input) : SV_Target { clip(input.valid-0.5); return input.color; }
            ENDHLSL
        }
    }
}
