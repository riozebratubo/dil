import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_gl.cpp'

edit(C,
'''struct Backend
{
    GLuint program = 0;
    GLint  u_proj  = -1;
    GLint  u_tex   = -1;
    GLuint vbo     = 0;
    GLuint ibo     = 0;
    GLuint vao     = 0;
    GLuint white   = 0;    // what a command with no texture samples

    int  gen   = 1;
    bool ready = false;
};''',
'''// One compiled effect: the program and where its uniforms are.
struct Program
{
    GLuint prog     = 0;
    GLint  u_proj   = -1;
    GLint  u_tex    = -1;
    GLint  u_step   = -1;
    GLint  u_radius = -1;
    GLint  u_amount = -1;
    GLint  u_color  = -1;
    GLint  u_offset = -1;
    GLint  u_u      = -1;   // the custom shader's eight numbers
};

// A texture a layer was drawn into. Kept between frames and handed out by size:
// a screen's layers are the same size every frame, so after the first one this
// allocates nothing.
struct Target
{
    GLuint tex = 0;
    GLuint fbo = 0;
    int    w = 0, h = 0;
    bool   busy = false;   // taken by a pass this frame
};

struct Backend
{
    GLuint program = 0;
    GLint  u_proj  = -1;
    GLint  u_tex   = -1;
    GLuint vbo     = 0;
    GLuint ibo     = 0;
    GLuint vao     = 0;
    GLuint white   = 0;    // what a command with no texture samples

    // v7 stage 6. The built-in effects, indexed by EffectKind, and whatever
    // ShaderEffects the frame asked for, keyed by their source.
    Program                                effects[7];
    std::vector<std::pair<std::string, Program>> custom;

    std::vector<Target> targets;
    GLuint              fx_vbo = 0;   // the quad an effect pass is drawn with
    GLuint              fx_vao = 0;

    int  gen   = 1;
    bool ready = false;
};''')

edit(C,
'''#include "dil/render/dil_gpu.h"''',
'''#include "dil/render/dil_gpu.h"

#include <string>
#include <utility>
#include <vector>''')

print('ok')
