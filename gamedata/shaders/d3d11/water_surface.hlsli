#ifndef IXRAY_WATER_SURFACE
#define IXRAY_WATER_SURFACE

// Only separately modelled horizontal faces move. Test the original vertex
// before the artistic wind displacement. Don't accumulate adjacent lifts.
float WaterPlaneOffset(float3 p)
{
    [loop]
    for (uint i = 0; i < uint(water_control.x); ++i)
    {
        float4 rect = water_rect[i];
        float2 h = water_level[i].xy;
        if (abs(p.y - h.x) < 0.035f && all(p.xz >= rect.xy - 0.012f) && all(p.xz <= rect.zw + 0.012f))
            return h.y;
    }
    return 0.f;
}

bool WaterMatchesEye(float3 toSurface)
{
    // Include the +-1/60m wind displacement and the conversion tolerance.
    return water_camera.x > 0.f && abs(toSurface.y - water_camera.x) <= 0.065f;
}

// Surface slope in world XZ and foam coverage. Waves move with the fluid,
// widen as they disperse, then disappear. Negative size is a trailing wake.
float3 WaterDisturbance(float3 p)
{
    float3 result = 0.f;
    [branch]
    if (water_control.y <= 0.f || dot(p - eye_position, p - eye_position) > 2025.f)
        return result;
    [loop]
    for (uint i = 0; i < uint(water_control.y); ++i)
    {
        float4 origin = water_origin[i];
        float2 d = p.xz - origin.xz;
        float r2 = dot(d, d);
        if (r2 > 20.f || abs(p.y - origin.y) > 0.08f)
            continue;
        float4 shape = water_shape[i];
        float age = origin.w;
        float size = abs(shape.w);
        float r = sqrt(max(r2, 0.00001f));
        float2 radial = d / r;
        float forward = dot(radial, shape.xy);
        float wake = (shape.w < 0.f) ? 1.f : 0.f;
        float width = 0.057f + 0.033f * size + 0.066f * age;
        float radius = 0.055f * size + age * (0.82f + 0.37f * size);
        float x = (r - radius * (1.f - wake * forward * 0.38f)) / width;
        if (abs(x) > 3.5f)
            continue;
        float falloff = saturate(1.f - age * (1.f / 1.65f));
        float strength = shape.z * falloff * falloff * (1.f - wake * saturate(forward * 1.8f));
        float train = exp2(-0.57f * x * x) * strength;
        result.xy += radial * (0.29f * train * sin(4.4f * x));
        result.z += train * (0.23f + 0.18f * cos(4.4f * x));
    }
    return clamp(result, float3(-0.48f, -0.48f, 0.f), float3(0.48f, 0.48f, 0.75f));
}
#endif
