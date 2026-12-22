"""dilc compiler review 2026-10-19, area `shader`: which identifiers that are
legal in GLSL does fxc refuse as a local variable name? dil_hlsl.cpp's
hlsl_reserved() renames the ones it knows (name_g); this sweep compiles one
tiny ps_4_0 program per candidate -- the HLSL keyword and reserved-word lists
from the HLSL reference, minus words GLSL itself refuses -- and prints the
ones fxc rejects, split into "renamed by dilc" and "NOT renamed".

    python -I hlsl_keyword_sweep.py
"""
import os
import re
import subprocess
import sys
import tempfile

FXC = os.environ.get("FXC") or r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe"
HLSL_CPP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..",
                        "dil", "compiler", "dil_hlsl.cpp")

# HLSL keywords (docs: "Keywords (DirectX HLSL)") and reserved words, lower
# and documented casings. Words GLSL refuses anyway (its own keywords and
# reserved words, gl_ names) are left out: they never reach fxc.
CANDIDATES = """
AppendStructuredBuffer asm_fragment BlendState Buffer ByteAddressBuffer
cbuffer centroid column_major compile compile_fragment CompileShader
ComputeShader ConsumeStructuredBuffer DepthStencilState DepthStencilView
DomainShader dword export fxgroup GeometryShader groupshared half Hullshader
HullShader inline InputPatch interface line lineadj linear LineStream matrix
min16float min10float min16int min12int min16uint nointerpolation
noperspective NULL OutputPatch packoffset pass pixelfragment PixelShader
pixelshader point PointStream precise RasterizerState RenderTargetView
register row_major RWBuffer RWByteAddressBuffer RWStructuredBuffer
RWTexture1D RWTexture1DArray RWTexture2D RWTexture2DArray RWTexture3D sample
sampler SamplerState SamplerComparisonState snorm stateblock stateblock_state
string StructuredBuffer tbuffer technique technique10 technique11 texture
Texture1D Texture1DArray Texture2D Texture2DArray Texture2DMS Texture2DMSArray
Texture3D TextureCube TextureCubeArray triangle triangleadj TriangleStream
unorm vector vertexfragment VertexShader vertexshader
auto catch char const_cast delete dynamic_cast explicit friend mutable new
operator private protected reinterpret_cast signed sizeof static_cast throw
try typename virtual
bool1 bool2 float1 float2 float3 float4 int1 int2 uint1 uint2 half2 double2
float2x2 float3x3 float4x4 int2x2
dst clip lit noise rcp tex2D tex1D texCUBE saturate lerp frac rsqrt ddx ddy
fmod atan2 mul transpose determinant mad abort errorf printf asfloat asint
asuint countbits firstbithigh reversebits isfinite log10 sincos msad4 fwidth
"""

TEMPLATE = """
static float2 dil_TexCoord0;
float4 ps_custom(float4 pos : SV_Position) : SV_Target
{
    float %s = 0.5;
    return float4(%s, 0.0, 0.0, 1.0);
}
"""


def dilc_renames():
    src = open(HLSL_CPP, encoding="utf-8").read()
    m = re.search(r"hlsl_reserved\(\)\s*\{.*?static const std::set<std::string> s = \{(.*?)\};", src, re.S)
    words = set(re.findall(r'"([^"]+)"', m.group(1)))
    m2 = re.search(r"renames\(\)\s*\{.*?static const std::map<std::string, std::string> m = \{(.*?)\};", src, re.S)
    words |= set(re.findall(r'\{\s*"([^"]+)",\s*"[^"]+"\s*\}', m2.group(1)))
    return words


def main():
    renamed = dilc_renames()
    tmp = tempfile.mkdtemp(prefix="dilc-kw-")
    refused_known, refused_unknown, accepted = [], [], []
    for word in CANDIDATES.split():
        path = os.path.join(tmp, "k.hlsl")
        with open(path, "w") as f:
            f.write(TEMPLATE % (word, word))
        r = subprocess.run([FXC, "/nologo", "/T", "ps_4_0", "/E", "ps_custom", "/Fo", os.path.join(tmp, "k.cso"), path],
                           capture_output=True, text=True)
        if r.returncode == 0:
            accepted.append(word)
        elif word in renamed:
            refused_known.append(word)
        else:
            first = (r.stderr or r.stdout).strip().splitlines()
            first = first[0].split(": ", 1)[-1] if first else ""
            refused_unknown.append((word, first))
    print("fxc refuses, dilc renames (fine):", " ".join(refused_known))
    print()
    print("fxc refuses, dilc does NOT rename (reach fxc as written):")
    for w, why in refused_unknown:
        print("   %-24s %s" % (w, why))
    print()
    print("fxc accepts as a local name:", " ".join(accepted))


if __name__ == "__main__":
    main()
