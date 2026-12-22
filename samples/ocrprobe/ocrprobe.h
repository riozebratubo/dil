// samples/ocrprobe: what the screen calls (main.cpp).
#pragma once

#include <string>

namespace probe {

// The bundled picture read by Tesseract: its line of text and the confidence, or what went
// wrong ("no OCR here", "the models are missing", ...).
std::string read_picture();

} // namespace probe
