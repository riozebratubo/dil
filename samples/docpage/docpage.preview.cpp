// docpage.dil's preview harness: the preview does not build the app's own
// SOURCES (only <stem>.preview.cpp beside a .dil is picked up automatically),
// so app::kChapterHtml -- which chapter_data.cpp defines for the device
// build -- needs the same definition here too.
#include "chapter_data.cpp"
