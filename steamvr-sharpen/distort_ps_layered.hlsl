// SteamVR's distort_ps_layered rebuilt from its disassembly, plus the Edge saver gap fill.
// Original: ../steamvr-shader-backup/distort_ps_layered.fxo
cbuffer cb0 : register(b0) { float4 C0[19]; };
cbuffer cb2 : register(b2) { float4 C2[175]; };
SamplerState samp : register(s0);
Texture2D<float4> scene0 : register(t0), scene1 : register(t1), scene2 : register(t2), layer : register(t4);

struct In {
    float4 pos : SV_Position;
    noperspective float4 r : TEXCOORD0;   // xy = scene uv, zw = layer uv, one per colour
    noperspective float4 g : TEXCOORD1;
    noperspective float4 b : TEXCOORD2;
    nointerpolation uint idx : BLENDINDICES;
};

// Edge saver: the game skipped every other cell of a TAN_* wide GRID checkerboard beyond START, left black.
// Filling only black cells from drawn neighbours leaves drawn ones alone, so it needs no
// knowledge of the pattern's parity or of a flipped texture. GRID, START and TAN_* come from build.py.
// a skipped cell is black in all three colours; judging one colour at a time tinted saturated things
bool Drawn(float3 v) { return max(v.r, max(v.g, v.b)) > 0.0001; }   // skipped cells are exactly 0; very dark objects are not

float Tap(Texture2D<float4> t, float2 uv, int ch, float2 lo, float2 size)
{
    float c = t.Sample(samp, uv)[ch];
    float2 e = (uv - lo) / size;   // 0..1 across this eye's picture
    bool right = asuint(C0[18].x) != 0;
    float x = -(right ? TAN_IN : TAN_OUT) + e.x * (TAN_IN + TAN_OUT);
    // larger of the upright and flipped heights, so the ring is covered either way round
    float y = max(abs(TAN_UP - e.y * (TAN_UP + TAN_DOWN)), abs(TAN_UP - (1 - e.y) * (TAN_UP + TAN_DOWN)));
    if (x * x + y * y < START * START * 0.9) return c;
    float2 cell = floor(e * GRID), step_ = size / GRID, mid = lo + (cell + 0.5) * step_;
    // skipped cells are exactly black: if neither this cell nor the next is, nothing was skipped here
    if (Drawn(t.SampleLevel(samp, mid, 0).rgb) && Drawn(t.SampleLevel(samp, mid + float2(step_.x, 0), 0).rgb)) return c;
    float3 o = t.SampleLevel(samp, lo + (cell + clamp(frac(e * GRID), 0.2, 0.8)) * step_, 0).rgb;
    if (Drawn(o)) return o[ch];
    // average of the drawn cells around it (skipped ones are black): covers 1-in-2 and 1-in-4 patterns
    float sum = 0, weight = 0;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++)
        {
            float3 v = t.SampleLevel(samp, mid + float2(x, y) * step_, 0).rgb;
            float w = Drawn(v) ? (x == 0 || y == 0 ? 1.0 : 0.25) : 0;
            sum += v[ch] * w; weight += w;
        }
    return weight > 0 ? sum / weight : o[ch];
}

float3 Scene(Texture2D<float4> t, In i, float2 lo, float2 size)
{
    return float3(Tap(t, i.r.xy, 0, lo, size), Tap(t, i.g.xy, 1, lo, size), Tap(t, i.b.xy, 2, lo, size));
}

float4 main(In i) : SV_Target
{
    uint o = i.idx * 58 + (asuint(C0[18].x) != 0 ? 55 : 27);   // this eye's texture bounds
    float2 mid = 0.5 * (float2(C2[o].y, C2[o + 1].y) + float2(C2[o + 2].y, C2[o + 3].y));
    float2 half_ = float2(C2[o + 2].z, C2[o + 3].z);
    float3 c;
    switch (i.idx) {
        case 0: c = Scene(scene0, i, mid - half_, half_ * 2); break;
        case 1: c = Scene(scene1, i, mid - half_, half_ * 2); break;
        default: c = Scene(scene2, i, mid - half_, half_ * 2); break;
    }
    c *= float3(all(abs(i.r.xy - mid) <= half_), all(abs(i.g.xy - mid) <= half_), all(abs(i.b.xy - mid) <= half_));

    float2 lr = layer.Sample(samp, i.r.zw).ra, lg = layer.Sample(samp, i.g.zw).ga, lb = layer.Sample(samp, i.b.zw).ba;
    if (C0[14].y != 0) c = c <= 0.04045 ? c * 0.077399 : pow(abs(c * 0.947867 + 0.052133), 2.4);
    c = float3(c.r * (1 - lr.y) + lr.x, c.g * (1 - lg.y) + lg.x, c.b * (1 - lb.y) + lb.x) * C0[12].xyz;
    c = c <= 0.003131 ? c * 12.92 : pow(abs(c), 0.416667) * 1.055 - 0.055;
    return float4(max(c * C0[13].xyz, C0[14].x), 1);
}
