import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_gl.cpp'

edit(C,
'''typedef void   (APIENTRY* P_Uniform1fv)(GLint, GLsizei, const GLfloat*);''',
'''typedef void   (APIENTRY* P_Uniform1fv)(GLint, GLsizei, const GLfloat*);
typedef void   (APIENTRY* P_VertexAttrib4f)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);''')

edit(C,
'''    P_Uniform1fv                Uniform1fv                = nullptr;
    bool loaded = false;''',
'''    P_Uniform1fv                Uniform1fv                = nullptr;
    P_VertexAttrib4f            VertexAttrib4f            = nullptr;
    bool loaded = false;''')

edit(C,
'''    DIL_LOAD(Uniform1fv)
#undef DIL_LOAD''',
'''    DIL_LOAD(Uniform1fv)
    DIL_LOAD(VertexAttrib4f)
#undef DIL_LOAD''')

edit(C,
'''    GLX(GenBuffers)(1, &b.vbo);
    GLX(GenBuffers)(1, &b.ibo);
    GLX(GenVertexArrays)(1, &b.vao);''',
'''    GLX(GenBuffers)(1, &b.vbo);
    GLX(GenBuffers)(1, &b.ibo);
    GLX(GenVertexArrays)(1, &b.vao);

    // The quad an effect pass is drawn with: its own buffer, so binding it does
    // not disturb the frame's own vertices, which are uploaded once.
    GLX(GenBuffers)(1, &b.fx_vbo);
    GLX(GenVertexArrays)(1, &b.fx_vao);''')

print('ok')
