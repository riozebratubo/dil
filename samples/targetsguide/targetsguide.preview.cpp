// What targetsguide.dil's native functions call, for the preview. The preview
// builds the screen but not the app's SOURCES (main.cpp, exporter.cpp), so a
// harness beside the .dil -- found by its name -- supplies the symbols. Here
// the real thing works on the desktop too (dil::platform and dil::secret are
// DIL's own), so it is compiled in as it is.

#include "exporter.cpp"
