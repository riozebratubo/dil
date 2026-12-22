"""The gradient variant among dilc's built-in shaders (SPIR-V, MSL),
and uP0..uP3 in the shared fragment interface."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/compiler/dil_builtin_shaders.cpp', [
("""#include "dil_msl.h"
#include "dil_spirv.h"
""", """#include "dil_msl.h"
#include "dil_spirv.h"

// The shader variants' bodies, shared with dil_gl.cpp's run-time
// compile so there is one copy.
#include "../render/dil_variant_glsl.h"
"""),
("""    "uniform lowp float  uPremulSrc;\\n"
    "in highp vec2 vUV;\\n\"""", """    "uniform lowp float  uPremulSrc;\\n"
    // A shader variant's 64 bytes: four vec4s, as the subset has no
    // arrays. The block grows by them for every built-in; only a variant
    // reads them.
    "uniform highp vec4  uP0;\\n"
    "uniform highp vec4  uP1;\\n"
    "uniform highp vec4  uP2;\\n"
    "uniform highp vec4  uP3;\\n"
    "in highp vec2 vUV;\\n\""""),
("""        { "EffectPassthroughFrag", SpirvStage::Fragment, kEffectPassthrough, true },
    };""", """        { "EffectPassthroughFrag", SpirvStage::Fragment, kEffectPassthrough, true },
        // The shader variants, in the same interface: a backend
        // registers one only where the feature that draws with it is linked.
        { "GradientFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kGradient, false },
    };"""),
])
print('ok')
