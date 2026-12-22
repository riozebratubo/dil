import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

H = 'dil/render/dil_draw.h'

edit(H,
'''    //-- what came out -------------------------------------------------------

    const std::vector<DrawVert>& vertices() const { return vtx_; }
    const std::vector<DrawIdx>&  indices()  const { return idx_; }
    const std::vector<DrawCmd>&  commands() const { return cmds_; }

    size_t vertex_count() const { return vtx_.size(); }''',
'''    //-- layers --------------------------------------------------------------
    //
    // Everything drawn between the two goes into a texture of its own instead
    // of onto the screen, and `end_layer` draws that texture back where it
    // belongs with the opacity and the effect in force.
    //
    // `box` is the framebuffer rectangle the subtree covers -- the item's
    // bounds, grown by whatever an effect reaches past them. Anything drawn
    // outside it is lost, so a blur or a shadow has to say how far it spreads
    // before the subtree is drawn.

    int  begin_layer(ClipRect box);
    void end_layer(int pass, const EffectParams& fx, float alpha = 1.0f);

    // A fragment shader for a ShaderEffect, kept for the frame. Returns the
    // index to put in EffectParams::program, or -1 if there is no room.
    int         add_shader(const char* fragment_source);
    const char* shader(int i) const;
    int         shader_count() const { return (int)shaders_.size(); }

    //-- what came out -------------------------------------------------------

    const std::vector<DrawVert>& vertices() const { return vtx_; }
    const std::vector<DrawIdx>&  indices()  const { return idx_; }
    const std::vector<DrawCmd>&  commands() const { return cmds_; }
    const std::vector<DrawPass>& passes()   const { return passes_; }

    size_t vertex_count() const { return vtx_.size(); }''')

edit(H,
'''    std::vector<ClipRect>  clip_stack_;
    std::vector<TextureId> tex_stack_;
    std::vector<Vec2>      path_;''',
'''    std::vector<ClipRect>  clip_stack_;
    std::vector<TextureId> tex_stack_;
    std::vector<Vec2>      path_;

    // The pass being drawn into, and the ones above it. Pass 0 is the screen
    // and is always at the bottom of the stack.
    std::vector<DrawPass>    passes_;
    std::vector<int>         pass_stack_;
    std::vector<std::string> shaders_;''')

edit(H,
'''#include <stdint.h>

#include <vector>''',
'''#include <stdint.h>

#include <string>
#include <vector>''')

print('ok')
