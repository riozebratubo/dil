import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_gl.cpp'

edit(C,
'''} // namespace

int  generation() { return be().gen; }
bool ready()      { return be().ready; }''',
'''// Links the shared vertex shader with a fragment body and finds the uniforms.
// A failure is reported once and leaves the program at 0, which the renderer
// reads as "draw it without the effect" rather than "draw nothing".
bool build_program(Program& out, const char* fragment_body, const char* what)
{
    const GLuint vs = compile(GL_VERTEX_SHADER, kVertexBody);
    const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, fragment_body) : 0;
    if (!vs || !fs)
    {
        if (vs) GLX(DeleteShader)(vs);
        if (fs) GLX(DeleteShader)(fs);
        return false;
    }

    const GLuint p = GLX(CreateProgram)();
    GLX(AttachShader)(p, vs);
    GLX(AttachShader)(p, fs);
    GLX(LinkProgram)(p);
    GLX(DeleteShader)(vs);
    GLX(DeleteShader)(fs);

    GLint ok = 0;
    GLX(GetProgramiv)(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = { 0 };
        GLX(GetProgramInfoLog)(p, (GLsizei)sizeof(log) - 1, nullptr, log);
        complain(what, log);
        GLX(DeleteProgram)(p);
        return false;
    }

    out.prog     = p;
    out.u_proj   = GLX(GetUniformLocation)(p, "uProj");
    out.u_tex    = GLX(GetUniformLocation)(p, "uTex");
    out.u_step   = GLX(GetUniformLocation)(p, "uStep");
    out.u_radius = GLX(GetUniformLocation)(p, "uRadius");
    out.u_amount = GLX(GetUniformLocation)(p, "uAmount");
    out.u_color  = GLX(GetUniformLocation)(p, "uColor");
    out.u_offset = GLX(GetUniformLocation)(p, "uOffset");
    out.u_u      = GLX(GetUniformLocation)(p, "uU");
    return true;
}

std::string with_uniforms(const char* body)
{
    return std::string(kEffectUniforms) + body;
}

// The built-in effects, compiled the first time one is asked for rather than at
// startup: a screen with no effect on it pays for none of them.
Program* effect_program(EffectKind k)
{
    Backend& b = be();
    const int i = (int)k;
    if (i <= 0 || i >= 7)
        return nullptr;
    Program& p = b.effects[i];
    if (p.prog)
        return &p;

    const char* body = nullptr;
    const char* what = "effect";
    switch (k)
    {
    case EffectKind::Blur:       body = kBlurBody;       what = "blur";       break;
    case EffectKind::Shadow:     body = kShadowBody;     what = "shadow";     break;
    case EffectKind::Colorize:   body = kColorizeBody;   what = "colorize";   break;
    case EffectKind::Brightness: body = kBrightnessBody; what = "brightness"; break;
    case EffectKind::Contrast:   body = kContrastBody;   what = "contrast";   break;
    default: return nullptr;   // Custom goes through custom_program()
    }

    const std::string src = with_uniforms(body);
    if (!build_program(p, src.c_str(), what))
    {
        p.prog = 0;
        // Marked as tried: a shader that will not compile must not be
        // recompiled every frame.
        p.u_proj = -2;
        return nullptr;
    }
    return &p;
}

Program* custom_program(const char* source)
{
    if (!source || !*source)
        return nullptr;
    Backend& b = be();
    for (auto& e : b.custom)
        if (e.first == source)
            return e.second.prog ? &e.second : nullptr;

    const std::string src = std::string(kCustomPrelude) + source;
    Program p;
    const bool ok = build_program(p, src.c_str(), "ShaderEffect");
    b.custom.push_back({ std::string(source), p });
    return ok ? &b.custom.back().second : nullptr;
}

// A texture to draw a pass into. Handed out by size and kept, so a screen whose
// layers are the same size every frame allocates on its first frame only.
Target* take_target(int w, int h)
{
    Backend& b = be();
    if (w <= 0 || h <= 0)
        return nullptr;
    // A layer larger than this is a mistake somewhere; the memory is real.
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;

    for (Target& t : b.targets)
        if (!t.busy && t.w == w && t.h == h)
        {
            t.busy = true;
            return &t;
        }

    Target t;
    t.w = w;
    t.h = h;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    GLX(GenFramebuffers)(1, &t.fbo);
    GLint prev_fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, t.fbo);
    GLX(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    const GLenum st = GLX(CheckFramebufferStatus)(GL_FRAMEBUFFER);
    GLX(BindFramebuffer)(GL_FRAMEBUFFER, (GLuint)prev_fbo);

    if (st != GL_FRAMEBUFFER_COMPLETE)
    {
        complain("layer framebuffer", "incomplete");
        glDeleteTextures(1, &t.tex);
        GLX(DeleteFramebuffers)(1, &t.fbo);
        return nullptr;
    }

    t.busy = true;
    b.targets.push_back(t);
    return &b.targets.back();
}

void free_targets()
{
    for (Target& t : be().targets)
        t.busy = false;
}

} // namespace

int  generation() { return be().gen; }
bool ready()      { return be().ready; }''')

print('ok')
