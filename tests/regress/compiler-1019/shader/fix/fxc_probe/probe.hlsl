// fix round 2026-10-20, area shader: what fxc (ps_4_0) accepts, to pick the
// HLSL shapes. Compile one variant at a time with /D V<n>.
cbuffer Frame : register(b0) { float4 uU[4]; };
static float2 dil_TexCoord0;
static float4 fColor;

#ifdef V1   // an unnamed parameter in a prototype after the definition
float f(float x) { return x * 2.0; }
float f(float);
void m() { fColor = float4(f(uU[0].x), 0, 0, 1); }
#endif

#ifdef V2   // a non-void function that ends in discard on one path
float g(float x) { if (x > 0.5) return 1.0; else discard; }
void m() { fColor = float4(g(uU[0].x), 0, 0, 1); }
#endif

#ifdef V3   // a scalar cast of a vector
void m() { fColor = float4(((float)(dil_TexCoord0)), 0, 0, 1); }
#endif

#ifdef V4   // float3 from two float2
void m() { float2 a = dil_TexCoord0; fColor = float4(float3(a, a), 1); }
#endif

#ifdef V5   // normalize of a float
void m() { fColor = float4(normalize(uU[0].x), 0, 0, 1); }
#endif

#ifdef V6   // a user function named noise
float noise(float2 p) { return p.x; }
void m() { fColor = float4(noise(dil_TexCoord0), 0, 0, 1); }
#endif

#ifdef V7   // for (;;) that only returns
float h(float x) { for (;;) { if (x > 0.5) return 1.0; x += 0.1; } }
void m() { fColor = float4(h(uU[0].x), 0, 0, 1); }
#endif

#ifdef V8   // while (true) that only returns
float h(float x) { while (true) { return x; } }
void m() { fColor = float4(h(uU[0].x), 0, 0, 1); }
#endif

#ifdef V9   // modf into a swizzle
void m() { float4 v = 0; float r = modf(uU[0].x, v.y); fColor = float4(r, v.y, 0, 1); }
#endif

#ifdef V10  // user overload of an intrinsic name, different signature
float clip(float2 a) { return a.x; }
void m() { fColor = float4(clip(dil_TexCoord0), 0, 0, 1); }
#endif

#ifdef V11  // do-while(true) that only returns
float h(float x) { do { return x; } while (true); }
void m() { fColor = float4(h(uU[0].x), 0, 0, 1); }
#endif

float4 ps_custom() : SV_Target { dil_TexCoord0 = uU[2].xy; fColor = 0; m(); return fColor; }
