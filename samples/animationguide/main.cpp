// samples/animationguide -- the worked example of docs/ANIMATION.md.
//
// Every animation in it is declared in the .dil files; the C++ only starts
// the screen.

#include "dil/app/dil_app.h"

#include "animation_guide.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::AnimationGuide>();
}
