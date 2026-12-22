// samples/audio: the app's entry. Everything audible is on the screen
// (audio_sample.dil) and the metronome in audio_app.h.

#include "dil/app/dil_app.h"

#include "audio_sample.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::AudioSample>();
}
