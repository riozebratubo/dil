"""shader variants in the GL backend (dil_gl.cpp)."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_gl.cpp', [
("""typedef void   (APIENTRY* P_Uniform1fv)(GLint, GLsizei, const GLfloat*);
""", """typedef void   (APIENTRY* P_Uniform1fv)(GLint, GLsizei, const GLfloat*);
typedef void   (APIENTRY* P_Uniform4fv)(GLint, GLsizei, const GLfloat*);
"""),
("""    P_Uniform1fv                Uniform1fv                = nullptr;
""", """    P_Uniform1fv                Uniform1fv                = nullptr;
    P_Uniform4fv                Uniform4fv                = nullptr;
"""),
("""    DIL_LOAD(Uniform1fv)
""", """    DIL_LOAD(Uniform1fv)
    DIL_LOAD(Uniform4fv)
"""),
("""    GLint  u_u      = -1;   // the custom shader's eight numbers
};""", """    GLint  u_u      = -1;   // the custom shader's eight numbers
    GLint  u_p      = -1;   // a variant's uP[4]
};"""),
("""    Program                                effects[7];
    std::vector<std::pair<std::string, Program>> custom;""", """    Program                                effects[7];
    std::vector<std::pair<std::string, Program>> custom;

    // The shader variants, compiled the first time a command asks
    // for one: `tried` so a variant that will not compile is not retried.
    Program variants[(int)Variant::Count];
    bool    variant_tried[(int)Variant::Count] = {};"""),
("""#if DIL_GLES
const char* kPreamble = "#version 300 es\\nprecision highp float;\\n";""", """// What a variant's body (VariantShader::glsl) is compiled after: the main
// shader's interface and the variant's 64 bytes of parameters.
const char* kVariantPrelude =
    "uniform sampler2D uTex;\\n"
    "uniform highp vec4 uP[4];\\n"
    "in highp vec2 vUV;\\n"
    "in lowp  vec4 vCol;\\n"
    "out lowp vec4 fColor;\\n";

#if DIL_GLES
const char* kPreamble = "#version 300 es\\nprecision highp float;\\n";"""),
("""    out.u_u      = GLX(GetUniformLocation)(p, "uU");
    return true;
}""", """    out.u_u      = GLX(GetUniformLocation)(p, "uU");
    out.u_p      = GLX(GetUniformLocation)(p, "uP");
    return true;
}"""),
("""// A texture to draw a pass into. Handed out by size and kept, so a screen whose""",
 """// A shader variant's program, or null when nothing registered one (the command
// is then drawn with the main shader) or it would not compile.
Program* variant_program(Variant v)
{
    Backend& b = be();
    const int i = (int)v;
    if (i <= 0 || i >= (int)Variant::Count)
        return nullptr;
    if (b.variants[i].prog)
        return &b.variants[i];
    if (b.variant_tried[i])
        return nullptr;
    const VariantShader* s = variant_shader(v);
    if (!s || !s->glsl)
        return nullptr;
    b.variant_tried[i] = true;
    const std::string src = std::string(kVariantPrelude) + s->glsl;
    if (!build_program(b.variants[i], src.c_str(), "shader variant"))
        return nullptr;
    return &b.variants[i];
}

// A texture to draw a pass into. Handed out by size and kept, so a screen whose"""),
# The layer cache key includes a variant's parameters.
("""                mix_i(h, (int64_t)c.tex);
                if (c.tex_pass >= 0 && (size_t)c.tex_pass < key.size())
                    mix(h, &key[(size_t)c.tex_pass], sizeof(uint64_t));
                for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
                    mix(h, &vtx[idx[k]], sizeof(DrawVert));""", """                mix_i(h, (int64_t)c.tex);
                if (c.tex_pass >= 0 && (size_t)c.tex_pass < key.size())
                    mix(h, &key[(size_t)c.tex_pass], sizeof(uint64_t));
                if (c.variant != Variant::None)
                {
                    mix_i(h, (int64_t)c.variant);
                    if (c.vparams >= 0 && (size_t)c.vparams < dl.variant_params().size())
                        mix(h, &dl.variant_params()[(size_t)c.vparams], sizeof(VariantParams));
                }
                for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
                    mix(h, &vtx[idx[k]], sizeof(DrawVert));"""),
("""                glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                               (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));
            }
        }""", """                // A shader variant: its own program for this one command, with
                // its parameters, then back to the main one.
                const Program* vp = cmd.variant != Variant::None ? variant_program(cmd.variant) : nullptr;
                if (vp)
                {
                    GLX(UseProgram)(vp->prog);
                    if (vp->u_proj >= 0)
                        GLX(UniformMatrix4fv)(vp->u_proj, 1, GL_FALSE, proj);
                    if (vp->u_tex >= 0)
                        GLX(Uniform1i)(vp->u_tex, 0);
                    if (vp->u_p >= 0 && cmd.vparams >= 0 &&
                        (size_t)cmd.vparams < dl.variant_params().size())
                        GLX(Uniform4fv)(vp->u_p, 4, dl.variant_params()[(size_t)cmd.vparams].p);
                }

                glDrawElements(GL_TRIANGLES, (GLsizei)cmd.elem_count, GL_UNSIGNED_INT,
                               (const void*)(intptr_t)(cmd.idx_offset * sizeof(DrawIdx)));

                if (vp)
                    GLX(UseProgram)(b.program);
            }
        }"""),
])
print('ok')

patch('dil/render/dil_gl.cpp', [
("""    for (auto& e : b.custom)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    const int gen = b.gen;""", """    for (auto& e : b.custom)
        if (e.second.prog) GLX(DeleteProgram)(e.second.prog);
    for (Program& p : b.variants)
        if (p.prog) GLX(DeleteProgram)(p.prog);
    const int gen = b.gen;"""),
])
