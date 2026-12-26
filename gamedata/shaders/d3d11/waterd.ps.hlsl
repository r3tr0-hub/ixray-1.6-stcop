#include "common.hlsli"
#include "shared\waterconfig.hlsli"
#include "water_surface.hlsli"

struct vf
{
    float2 tbase : TEXCOORD0;
    float2 tnorm0 : TEXCOORD1;
    float2 tnorm1 : TEXCOORD2;
    float3 M1 : TEXCOORD3;
    float3 M2 : TEXCOORD4;
    float3 M3 : TEXCOORD5;
    float3 v2point : TEXCOORD6;
    float3 tctexgen : TEXCOORD7;
    float3 pos : TEXCOORD8;
    float4 c0 : COLOR0;
    float4 hpos : SV_POSITION;
};

Texture2D s_distort;

// Pixel
float4 main(vf I, float4 pos2d : SV_POSITION, bool frontFace : SV_IsFrontFace) : SV_Target
{
    if (!frontFace && !WaterMatchesEye(I.v2point))
        discard;
    float alpha = 1.0f - s_base.Sample(smp_base, I.tbase).w;
	
    float2 t_d0 = s_distort.Sample(smp_base, I.tnorm0).xy;
    float2 t_d1 = s_distort.Sample(smp_base, I.tnorm1).xy;
    float3 wake = WaterDisturbance(I.pos);
    float2 distort = (t_d0 + t_d1) * 0.5f;
    [branch]
    if (!frontFace)
    {
        // The distortion resolve reads current HDR scene colour, before TAA.
        // Refract the view ray at the actual interface, project the estimated
        // background hit back into screen space, reject foreground geometry.
        float2 uv = pos2d.xy * pos_decompression_params2.zw;
        float3 incident = normalize(I.v2point);
        float2 slope = (distort - 0.5f) * 0.32f + wake.xy * 0.48f;
        float3 normal = normalize(float3(slope.x, 1.f, slope.y));
        float3 ray = refract(incident, -normal, 1.333f);
        float3 rayView = mul((float3x3)m_V, ray);
        if (rayView.z < 0.025f)
            discard;
        float3 behind = GbufferGetPoint(pos2d.xy).xyz;
        float gap = clamp(behind.z - I.tctexgen.z, 0.f, 24.f);
        float4 projected = mul(m_P, float4(I.tctexgen + rayView * (gap / rayView.z), 1.f));
        float2 hit = (projected.xy / max(projected.w, 0.001f) + m_taa_jitter.xy) * float2(0.5f, -0.5f) + 0.5f;
        float2 offset = hit - uv;
        offset *= min(1.f, (0.47f * def_distort) / max(length(offset), 0.00001f));
        float2 sampleUV = saturate(uv + offset);
        float depth = s_position.SampleLevel(smp_nofilter, sampleUV, 0).x;
        float2 edge = min(sampleUV, 1.f - sampleUV);
        float fade = saturate(min(edge.x, edge.y) * 30.f) * saturate(gap * 6.f);
        if (depth < pos2d.z - 0.00005f)
            fade = 0.f;
        return float4((127.f / 255.f) + (offset / def_distort), 0.08f, fade);
    }
    distort += wake.xy * 0.28f;


#ifdef USE_SOFT_WATER
    float4 Point = GbufferGetPoint(pos2d.xy);

    float3 waterPos = Point.xyz * rcp(Point.z) * I.tctexgen.z;
    float waterDepth = length(waterPos - Point.xyz) * 0.75f;

    alpha *= saturate(5.0f * waterDepth);
#endif

	float fog = 1.0f - calc_fogging(I.pos);
    return float4(distort, 0.08f, alpha * fog * 0.25f);
}

