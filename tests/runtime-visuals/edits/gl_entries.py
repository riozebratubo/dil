import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

C = 'dil/render/dil_gl.cpp'

edit(C,
'''typedef void   (APIENTRY* P_VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);''',
'''typedef void   (APIENTRY* P_VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
// v7 stage 6: framebuffers for layers, and the uniforms an effect sets.
typedef void   (APIENTRY* P_GenFramebuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* P_BindFramebuffer)(GLenum, GLuint);
typedef void   (APIENTRY* P_DeleteFramebuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* P_FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY* P_CheckFramebufferStatus)(GLenum);
typedef void   (APIENTRY* P_Uniform1f)(GLint, GLfloat);
typedef void   (APIENTRY* P_Uniform2f)(GLint, GLfloat, GLfloat);
typedef void   (APIENTRY* P_Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY* P_Uniform1fv)(GLint, GLsizei, const GLfloat*);''')

edit(C,
'''    P_VertexAttribPointer       VertexAttribPointer       = nullptr;
    bool loaded = false;''',
'''    P_VertexAttribPointer       VertexAttribPointer       = nullptr;
    P_GenFramebuffers           GenFramebuffers           = nullptr;
    P_BindFramebuffer           BindFramebuffer           = nullptr;
    P_DeleteFramebuffers        DeleteFramebuffers        = nullptr;
    P_FramebufferTexture2D      FramebufferTexture2D      = nullptr;
    P_CheckFramebufferStatus    CheckFramebufferStatus    = nullptr;
    P_Uniform1f                 Uniform1f                 = nullptr;
    P_Uniform2f                 Uniform2f                 = nullptr;
    P_Uniform4f                 Uniform4f                 = nullptr;
    P_Uniform1fv                Uniform1fv                = nullptr;
    bool loaded = false;''')

edit(C,
'''    DIL_LOAD(VertexAttribPointer)
#undef DIL_LOAD''',
'''    DIL_LOAD(VertexAttribPointer)
    DIL_LOAD(GenFramebuffers)
    DIL_LOAD(BindFramebuffer)
    DIL_LOAD(DeleteFramebuffers)
    DIL_LOAD(FramebufferTexture2D)
    DIL_LOAD(CheckFramebufferStatus)
    DIL_LOAD(Uniform1f)
    DIL_LOAD(Uniform2f)
    DIL_LOAD(Uniform4f)
    DIL_LOAD(Uniform1fv)
#undef DIL_LOAD''')

print('ok')
