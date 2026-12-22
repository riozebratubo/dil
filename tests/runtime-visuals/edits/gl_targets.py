import io
import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_gl.cpp'

# ---- take_target hands back an index --------------------------------------
edit(C,
'''// A texture to draw a pass into. Handed out by size and kept, so a screen whose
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

    Target t;''',
'''// A texture to draw a pass into. Handed out by size and kept, so a screen whose
// layers are the same size every frame allocates on its first frame only.
//
// An index rather than a pointer, because taking another one can grow the
// vector and move everything in it.
int take_target(int w, int h)
{
    Backend& b = be();
    if (w <= 0 || h <= 0)
        return -1;
    // A layer larger than this is a mistake somewhere; the memory is real.
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;

    for (size_t i = 0; i < b.targets.size(); ++i)
        if (!b.targets[i].busy && b.targets[i].w == w && b.targets[i].h == h)
        {
            b.targets[i].busy = true;
            return (int)i;
        }

    Target t;''')

edit(C,
'''    if (st != GL_FRAMEBUFFER_COMPLETE)
    {
        complain("layer framebuffer", "incomplete");
        glDeleteTextures(1, &t.tex);
        GLX(DeleteFramebuffers)(1, &t.fbo);
        return nullptr;
    }

    t.busy = true;
    b.targets.push_back(t);
    return &b.targets.back();
}''',
'''    if (st != GL_FRAMEBUFFER_COMPLETE)
    {
        complain("layer framebuffer", "incomplete");
        glDeleteTextures(1, &t.tex);
        GLX(DeleteFramebuffers)(1, &t.fbo);
        return -1;
    }

    t.busy = true;
    b.targets.push_back(t);
    return (int)b.targets.size() - 1;
}''')

print('ok')
