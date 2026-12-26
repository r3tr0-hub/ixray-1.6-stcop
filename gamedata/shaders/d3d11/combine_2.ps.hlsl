#include "common.hlsli"
#include "mblur.hlsli"
#include "dof.hlsli"

Texture3D s_lut;

float4 autoexposure_params; // x - ps_r2_autoexposure_key, y - ps_r2_autoexposure_min, z - ps_r2_autoexposure_max, w - ps_r2_autoexposure_bias
float4 bloom_params; // x - ps_r2_bloom_amount, y - ps_r2_bloom_desaturation, z - ps_r2_bloom_tint_amount
float4 tonemap_params; // x - ps_r2_tonemap_compression, y - ps_r2_tonemap_desaturation, z - ps_r2_tonemap_crossfeed
float4 bloom_tint; // x - ps_r2_bloom_tint_color.r, y - ps_r2_bloom_tint_color.g, z - ps_r2_bloom_tint_color.b
float4 spp_params; // x - ps_r2_saturation, y - ps_r2_vignette
/*
constants buffer descr:
    autoexposure_key - commonly used value for middle gray, used as anchor point for exposure calculation, UE uses 0.148f, can be tweaked
    autoexposure_min - minimum exposure in f-stops, can be tweaked
    autoexposure_max - maximum exposure in f-stops, can be tweaked
    autoexposure_bias - preexposure bias in f-stops, can be used to tweak overall brightness
    bloom_amount - strength of bloom effect, can be tweaked
    bloom_desaturation - how much bloom should be desaturated, 0 - no desaturation, 1 - full desaturation, can be tweaked
    bloom_tint_amount - how much bloom should be tinted, 0 - no tint, 1 - full tint, can be tweaked
    bloom_tint_color - color to tint bloom with, can be tweaked
    tonemap_compression - how much to compress highlights, higher value means later compression (longer linear part), can be tweaked
    tonemap_desaturation - how much to desaturate highlights, can be tweaked
    tonemap_crossfeed - how much to mix color channels, can be tweaked
    tonemap_vibrance - how much to boost vibrance, can be tweaked
*/

//#define USE_NEW_ADAPT
//#define USE_NEW_BLOOM_TONEMAP
//#define USE_CROSSFEED
//#define USE_VIBRANCE
//#define USE_LUT_TEXTURE

// A sparse field of flecks on three intersecting families of world-space
// planes. The ray is clipped at opaque depth and at the liquid surface.
// Only the two nearest planes of each family can contribute to the view.
float WaterFlecks(float3 origin, float3 ray, float reach)
{
    float incidence = abs(ray.z);
    if (incidence < 0.18f)
        return 0.f;
    float side = sign(ray.z);
    float plane = floor(origin.z * side) + 1.f;
    float visibility = smoothstep(0.18f, 0.65f, incidence);
    float particles = 0.f;
    [unroll]
    for (uint stepIndex = 0; stepIndex < 2; ++stepIndex)
    {
        float distanceAlongRay = (plane - origin.z * side) / incidence;
        float2 cell = (origin.xy + distanceAlongRay * ray.xy) * 2.85f;
        float3 seed = frac(float3(floor(cell), plane * side) * float3(0.1031f, 0.11369f, 0.13787f));
        seed += dot(seed, seed.yzx + 19.19f);
        float3 jitter = frac((seed.xxy + seed.yzz) * seed.zyx);
        float2 delta = frac(cell) - (0.08f + jitter.xy * 0.84f);
        float r = 0.0045f + 0.007f * jitter.z + 0.006f * distanceAlongRay;
        float fade = saturate((reach - distanceAlongRay) * 8.f)
            * smoothstep(0.075f, 0.30f, distanceAlongRay) * saturate(1.f - distanceAlongRay * 0.50f);
        particles += fade * (0.25f + 0.75f * jitter.z) * saturate(1.f - dot(delta, delta) / (r * r));
        plane += 1.f;
    }
    return particles * visibility;
}

float2 WaterLens(float2 uv)
{
    float2 edge = min(uv, 1.f - uv);
    float fade = saturate(min(edge.x, edge.y) * 35.f);
    float2 wave = sin(uv.yx * float2(20.f, 14.f) + timers.x * float2(2.0f, -1.6f));
    wave += 0.40f * sin(uv.xy * float2(41.f, 36.f) - timers.x * 2.6f);
    // A brief, draining film at emergence, without moving the HUD.
    float film = water_camera.y * water_camera.y;
    float stream = sin(30.f * uv.x + 2.3f * sin(13.f * uv.x) + 0.6f * uv.y);
    float2 streak = float2(0.0014f * stream, 0.005f * stream * stream);
    return uv + fade * (0.00135f * water_control.z * wave + film * streak);
}

float3 WaterScatter(float2 uv, float3 color)
{
    float depth = s_position.SampleLevel(smp_nofilter, uv, 0).x;
    // Keep near HUD geometry clear of the world-space particle field.
    if (depth < 0.02f)
        return color;
    float4 view = mul(m_invP, float4(uv * float2(2.f, -2.f) + float2(-1.f, 1.f) - m_taa_jitter.xy, depth, 1.f));
    float3 ray = mul((float3x3)m_invV, normalize(view.xyz));
    float reach = min(2.f, length(view.xyz) / max(view.w, 0.00001f));
    if (ray.y > 0.0001f)
        reach = min(reach, water_camera.x / ray.y);
    float3 drift = float3(water_camera.z, 0.f, water_camera.w) * 0.32f + float3(0.016f, 0.024f, -0.013f);
    float3 anchor = eye_position - drift * timers.x;
    float motes = WaterFlecks(anchor, ray, reach) + WaterFlecks(anchor.yzx, ray.yzx, reach)
        + WaterFlecks(anchor.zxy, ray.zxy, reach);
    float atten = saturate(0.14f * water_camera.x + 0.24f * reach);
    float3 cast = lerp(float3(0.56f, 0.91f, 0.98f), float3(0.77f, 0.86f, 0.52f), water_control.w);
    float3 result = color * lerp(1.f, cast, atten);
    float3 ambient = saturate(0.18f + L_hemi_color.rgb * 0.6f);
    result += cast * motes * ambient * (0.32f + 0.16f * water_control.w);
    return lerp(color, result, water_control.z);
}

float3 main(PSInputFullscreen I) : SV_Target
{
    [branch]
    if (water_control.z > 0.f || water_camera.y > 0.f)
        I.texcoord = WaterLens(I.texcoord);
    float3 Color = max(0.0f, dof(I.texcoord));
    [branch]
    if (water_camera.x > 0.f)
        Color = WaterScatter(I.texcoord, Color);
    float4 Bloom = s_bloom.Sample(smp_rtlinear, I.texcoord);
	
    float Exposure = s_tonemap.Load(uint3(0, 0, 0)).x;
      
#ifndef USE_NEW_BLOOM // new bloom and tonemap will require using new adapt  
    #ifdef USE_CGIM_BLOOM_TWEAK 
	    Bloom = BrokeBloom(Bloom);
    #endif
	
#ifdef USE_LEGACY_LIGHT
	Color.xyz *= Color.xyz;
#endif
	
    Color.xyz = Color.xyz + Bloom.xyz * 0.1666f * bloom_params.x;	
	Color.xyz *= rcp(bloom_params.x + 1.0f);
	
#ifdef USE_LEGACY_LIGHT
	Color.xyz = sqrt(Color.xyz);
#endif

#else
    Bloom = s_bloom.Sample(smp_rtlinear, I.texcoord);

    float Bloom_Luma = Luminance(Bloom.rgb);
    float3 Bloom_Desat = lerp(Bloom.rgb, Bloom_Luma.xxx, bloom_params.y);
	
    float Tint_Luma = max(Luminance(bloom_tint.rgb), 1e-4);
    float3 Tinted_Bloom = Bloom_Desat * bloom_tint.rgb / Tint_Luma;
	
    Bloom.rgb = lerp(Bloom_Desat, Tinted_Bloom, bloom_params.z);
	
    Color.rgb += bloom_params.x * Bloom.rgb;
#endif
    
    Color.rgb *= exp2(bloom_params.w);

#ifdef USE_NEW_ADAPT 
	// new adapt should work fine with vanilla tonemapping operator
    float adaptation_mult = 1.0f; // just in case we want to tweak the avg ratio
    // LogLumAvg = in log space, can be lower than 0, dont saturate or clamp it
    Exposure = log2(autoexposure_params.x) - Exposure * adaptation_mult;
    Exposure += autoexposure_params.w;
    Exposure = clamp(Exposure, autoexposure_params.y, autoexposure_params.z); // clip exposre to some reasonable range, can be tweaked or removed
    Exposure = exp2(Exposure);

    Color *= Exposure;
	
    Color.rgb = CommerceToneMapping(Color.rgb, tonemap_params.x, tonemap_params.y);
    Color.rgb = LinearToGamma(Color.rgb);
#else //USE_NEW_ADAPT
    Color = tonemap(Color, Exposure);
#endif

#ifdef USE_CROSSFEED
    Color.rgb = Crossfeed(Color.rgb, tonemap_params.z);
#endif
    
#ifdef USE_VIBRANCE
    Color.rgb = Vibrance(Color.rgb, tonemap_params.w);
#endif
    
#ifdef USE_CGIM_COLOR_TWEAK
	Color = Uncharted2Tonemap(Color);
#endif
	
#ifdef USE_LUT_TEXTURE
 	Color = s_lut.Sample(smp_rtlinear, saturate(Color)).xyz;
#endif

    [branch]
    if (spp_params.x > 0.5f)
    {
        float Luma = dot(Color.xyz, 0.33f) + 0.001f;
        Color.xyz = 1.2f * lerp(Luma.xxx, Color.xyz, 1.2f);
    }

    [branch]
    if (spp_params.y > 0.5f)
    {
        Color.xyz *= 1.0f - saturate(distance(I.texcoord, float2(0.5f, 0.5f)));
    }
    
	return Color;
}

