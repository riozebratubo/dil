cbuffer Frame : register(b0)
{
    float4 uProj;
    float4 uFlags;
    float4 uEffect;
    float4 uColor;
    float4 uOffset;
    float4 uU[4];
};
Texture2D    uTex : register(t0);
SamplerState uSamp : register(s0);
#define dil_Opacity (1.0)
Texture2D    uTex1 : register(t1);
Texture2D    uTex2 : register(t2);
Texture2D    uTex3 : register(t3);
float4 dil_tex1(float2 uv) { return uTex1.SampleLevel(uSamp, uv, 0); }
float4 dil_tex2(float2 uv) { return uTex2.SampleLevel(uSamp, uv, 0); }
float4 dil_tex3(float2 uv) { return uTex3.SampleLevel(uSamp, uv, 0); }
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR0; };
static float2 dil_TexCoord0;
static float4 fColor;
#define u0 (uU[0].x)
#define u1 (uU[0].y)
#define u2 (uU[0].z)
#define u3 (uU[0].w)
#define u4 (uU[1].x)
#define u5 (uU[1].y)
#define u6 (uU[1].z)
#define u7 (uU[1].w)
float4 dil_tex(float2 uv) { return uTex.SampleLevel(uSamp, uv, 0); }
float  dil_mod(float x, float y)   { return x - y * floor(x / y); }
float2 dil_mod(float2 x, float y)  { return x - y * floor(x / y); }
float3 dil_mod(float3 x, float y)  { return x - y * floor(x / y); }
float4 dil_mod(float4 x, float y)  { return x - y * floor(x / y); }
float2 dil_mod(float2 x, float2 y) { return x - y * floor(x / y); }
float3 dil_mod(float3 x, float3 y) { return x - y * floor(x / y); }
float4 dil_mod(float4 x, float4 y) { return x - y * floor(x / y); }
float  dil_sign(float x)  { return (float)sign(x); }
float2 dil_sign(float2 x) { return (float2)sign(x); }
float3 dil_sign(float3 x) { return (float3)sign(x); }
float4 dil_sign(float4 x) { return (float4)sign(x); }
float  dil_normalize(float x) { return x / abs(x); }
float  dil_asinh(float x)  { return log(x + sqrt(x * x + 1.0)); }
float2 dil_asinh(float2 x) { return log(x + sqrt(x * x + 1.0)); }
float3 dil_asinh(float3 x) { return log(x + sqrt(x * x + 1.0)); }
float4 dil_asinh(float4 x) { return log(x + sqrt(x * x + 1.0)); }
float  dil_acosh(float x)  { return log(x + sqrt(x * x - 1.0)); }
float2 dil_acosh(float2 x) { return log(x + sqrt(x * x - 1.0)); }
float3 dil_acosh(float3 x) { return log(x + sqrt(x * x - 1.0)); }
float4 dil_acosh(float4 x) { return log(x + sqrt(x * x - 1.0)); }
float  dil_atanh(float x)  { return 0.5 * log((1.0 + x) / (1.0 - x)); }
float2 dil_atanh(float2 x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }
float3 dil_atanh(float3 x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }
float4 dil_atanh(float4 x) { return 0.5 * log((1.0 + x) / (1.0 - x)); }
// ---- the shader ----

                void dil_shader_main()
                {
                     float4 t = dil_tex( dil_TexCoord0);
                     float2 a = float2(0.5, u0);
                     float2 b = float2(0.5, 0.75);
                    bool q = any(a != b);
                    int2 iv = int2(2, 3);
                    bool eq = all(iv == int2(2, 3));
                    if (all(a == b) || (any(t.rgb != ((float3)(0.0)))) == eq)
                        fColor = float4(1.0, 0.0, 0.0, 1.0);
                    else
                        fColor = q ? t : float4(0.0, 0.0, 0.0, 1.0);
                }
            
// ---- entry ----
float4 ps_custom(VSOut i) : SV_Target
{
    dil_TexCoord0 = i.uv;
    fColor = float4(0.0, 0.0, 0.0, 0.0);
    dil_shader_main();
    return fColor;
}
