"""On GL ES the window's framebuffer has no alpha (or
is 565), and glCopyTexSubImage2D from it into an RGBA texture is an
INVALID_OPERATION -- the backdrop a blend mode reads stayed uninitialised and
the shader blend modes drew noise. Desktop GL let it pass. The screen is now
copied with glCopyTexImage2D into a texture of its own, unsized GL_RGB, which
takes the framebuffer's own format; a layer's RGBA copy is as before."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_gl.cpp', [
("""    // The backdrop copy a blend mode reads: grown, never shrunk.
    GLuint backdrop = 0;
    int    backdrop_w = 0, backdrop_h = 0;""",
 """    // The backdrop copy a blend mode reads: grown, never shrunk.
    // The screen's is a texture of its own, made at each copy in whatever
    // format the window has -- GL ES copies only between matching formats.
    GLuint backdrop = 0;
    int    backdrop_w = 0, backdrop_h = 0;
    GLuint backdrop_screen = 0;"""),
("""    if (b.backdrop) glDeleteTextures(1, &b.backdrop);
    const int gen = b.gen;""",
 """    if (b.backdrop) glDeleteTextures(1, &b.backdrop);
    if (b.backdrop_screen) glDeleteTextures(1, &b.backdrop_screen);
    const int gen = b.gen;"""),
("""bool copy_backdrop(const BackdropRegion& r, bool screen, int th, int& cw, int& ch)
{
    Backend& b = be();
    if (!b.backdrop || b.backdrop_w < r.w || b.backdrop_h < r.h)""",
 """bool copy_backdrop(const BackdropRegion& r, bool screen, int th, int& cw, int& ch, GLuint& tex)
{
    Backend& b = be();
    if (screen)
    {
        // Rows from the bottom; the copy is exactly the region.
        if (!b.backdrop_screen)
        {
            glGenTextures(1, &b.backdrop_screen);
            glBindTexture(GL_TEXTURE_2D, b.backdrop_screen);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glBindTexture(GL_TEXTURE_2D, b.backdrop_screen);
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, r.x, th - (r.y + r.h), r.w, r.h, 0);
        cw  = r.w;
        ch  = r.h;
        tex = b.backdrop_screen;
        return true;
    }
    tex = b.backdrop;
    if (!b.backdrop || b.backdrop_w < r.w || b.backdrop_h < r.h)"""),
("""    glBindTexture(GL_TEXTURE_2D, b.backdrop);
    // The screen's rows count from the bottom; a layer's from the top.
    const int y = screen ? th - (r.y + r.h) : r.y;
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, r.x, y, r.w, r.h);
    cw = b.backdrop_w;
    ch = b.backdrop_h;
    return true;""",
 """    glBindTexture(GL_TEXTURE_2D, b.backdrop);
    tex = b.backdrop;
    // A layer's rows count from the top.
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, r.x, r.y, r.w, r.h);
    cw = b.backdrop_w;
    ch = b.backdrop_h;
    return true;"""),
("""                    int cw = 0, ch = 0;
                    if (bp && backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, sy_top, x + w,
                                              sy_top + h, vw, vh, br) &&
                        copy_backdrop(br, pi == 0, vh, cw, ch))""",
 """                    int    cw = 0, ch = 0;
                    GLuint bt = 0;
                    if (bp && backdrop_region(corner(q), corner(q + 1), corner(q + 3), x, sy_top, x + w,
                                              sy_top + h, vw, vh, br) &&
                        copy_backdrop(br, pi == 0, vh, cw, ch, bt))"""),
("""                        GLX(ActiveTexture)(GL_TEXTURE0 + 1);
                        glBindTexture(GL_TEXTURE_2D, b.backdrop);
                        GLX(ActiveTexture)(GL_TEXTURE0);
                        GLX(UseProgram)(bp->prog);""",
 """                        GLX(ActiveTexture)(GL_TEXTURE0 + 1);
                        glBindTexture(GL_TEXTURE_2D, bt);
                        GLX(ActiveTexture)(GL_TEXTURE0);
                        GLX(UseProgram)(bp->prog);"""),
])
print('ok')
