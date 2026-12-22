import io
import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_gl.cpp'

edit(C,
'''    std::vector<Target*> made((size_t)passes.size(), nullptr);''',
'''    // Which target each pass ended up in, as an index into b.targets: taking
    // another target can move the vector, so nothing holds a pointer across
    // one. -1 is "the screen", or "there was no room".
    std::vector<int> made((size_t)passes.size(), -1);''')

edit(C,
'''                vw = (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = (int)(p.box.y1 - p.box.y0 + 0.5f);
                Target* t = take_target(vw, vh);
                made[pi] = t;
                if (!t)
                    continue;   // out of memory; the layer simply is not drawn
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, t->fbo);
                // Into the texture with y the other way up, so that sampling it
                // with v running 0 at the bottom gives back the rows in the
                // order they were drawn.
                ortho(p.box.x0, p.box.y0, p.box.x1, p.box.y1, true, proj);
                glViewport(0, 0, (GLsizei)t->w, (GLsizei)t->h);''',
'''                vw = (int)(p.box.x1 - p.box.x0 + 0.5f);
                vh = (int)(p.box.y1 - p.box.y0 + 0.5f);
                const int ti = take_target(vw, vh);
                made[pi] = ti;
                if (ti < 0)
                    continue;   // out of memory; the layer simply is not drawn
                GLX(BindFramebuffer)(GL_FRAMEBUFFER, b.targets[(size_t)ti].fbo);
                // Into the texture with y the other way up, so that sampling it
                // with v running 0 at the bottom gives back the rows in the
                // order they were drawn.
                ortho(p.box.x0, p.box.y0, p.box.x1, p.box.y1, true, proj);
                glViewport(0, 0, (GLsizei)b.targets[(size_t)ti].w,
                           (GLsizei)b.targets[(size_t)ti].h);''')

edit(C,
'''                    // A layer being drawn back. Whatever effect it carries has
                    // already turned its texture into what is wanted, in the
                    // loop below; here it is an ordinary textured quad.
                    Target* src = (size_t)cmd.tex_pass < made.size()
                                      ? made[(size_t)cmd.tex_pass] : nullptr;
                    if (!src)
                        continue;
                    glBindTexture(GL_TEXTURE_2D, src->tex);''',
'''                    // A layer being drawn back. Whatever effect it carries has
                    // already turned its texture into what is wanted, in the
                    // loop below; here it is an ordinary textured quad.
                    const int ti = (size_t)cmd.tex_pass < made.size()
                                       ? made[(size_t)cmd.tex_pass] : -1;
                    if (ti < 0)
                        continue;
                    glBindTexture(GL_TEXTURE_2D, b.targets[(size_t)ti].tex);''')

print('ok')
