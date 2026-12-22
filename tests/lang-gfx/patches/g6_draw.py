"""end_layer draws a layer back through a variant the caller
names (LayerBack::variant / tex1 / map_frame), and a detached layer -- one a
mask or a ShaderEffect samples -- keeps its box exactly, so its uv spans the
item."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.cpp', [
("""    if (fx.kind != EffectKind::Custom && passes_[(size_t)pass].tex_w <= 0)""",
 """    if (fx.kind != EffectKind::Custom && passes_[(size_t)pass].tex_w <= 0 &&
        passes_[(size_t)pass].depth < 1000)"""),
("""        cmd.variant = Variant::RoundClip;
        cmd.vparams = (int16_t)(vparams_.size() - 1);
    }
""",
 """        cmd.variant = Variant::RoundClip;
        cmd.vparams = (int16_t)(vparams_.size() - 1);
    }
    // An effect done as it is drawn back.
    else if (back && back->variant != Variant::None && vparams_.size() < 32767)
    {
        VariantParams vp = back->vp;
        if (back->map_frame)
        {
            const float fw = back->clip.x1 - back->clip.x0, fh = back->clip.y1 - back->clip.y0;
            if (fw > 0.0f && fh > 0.0f)
            {
                vp.p[8]  = (b.x0 - back->clip.x0) / fw;
                vp.p[9]  = (b.y0 - back->clip.y0) / fh;
                vp.p[10] = (b.x1 - b.x0) / fw;
                vp.p[11] = (b.y1 - b.y0) / fh;
            }
        }
        vparams_.push_back(vp);
        cmd.variant = back->variant;
        cmd.vparams = (int16_t)(vparams_.size() - 1);
        cmd.tex1    = back->tex1;
    }
"""),
])
print('ok')
