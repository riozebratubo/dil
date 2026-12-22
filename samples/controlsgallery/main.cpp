// samples/controlsgallery: the app's entry. The pages are gallery.dil's
// components; the app runs the first, and the preview shoots any by name.

#include "dil/app/dil_app.h"

#include "gallery.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::GalleryButtons>();
}
