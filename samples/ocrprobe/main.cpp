// samples/ocrprobe: the bundled picture (pictures/line.png) decoded and read by dil::ocr.

#include "ocrprobe.h"

#include "dil/app/dil_app.h"
#include "dil/ocr/dil_ocr.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_png.h"

#include <cstdio>
#include <vector>

namespace probe {

namespace {

std::string read_now();

} // namespace

// Read once: the binding asks again at each rebuild of the screen.
std::string read_picture()
{
    static const std::string text = read_now();
    return text;
}

namespace {

std::string read_now()
{
    if (!dil::ocr::available())
        return "no OCR in this build";
    std::vector<uint8_t> png, rgba;
    int                  w = 0, h = 0;
    std::string          err;
    if (!dil::read_asset("pictures/line.png", png) || !dil::decode_png(png.data(), png.size(), rgba, w, h, err))
        return "the picture is missing: " + err;
    dil::ocr::Engine e;
    if (!e.open(dil::ocr::Options(), &err))
        return "Tesseract did not open (" + dil::ocr::data_dir() + "): " + err;
    dil::ocr::Image img;
    img.pixels = rgba.data();
    img.width  = w;
    img.height = h;
    img.stride = w * 4;
    img.format = dil::ocr::Format::Rgba;
    const std::vector<dil::ocr::Line> lines = e.read(img, &err);
    if (lines.empty())
        return "nothing read" + (err.empty() ? std::string() : ": " + err);
    char conf[32];
    snprintf(conf, sizeof conf, " (%.0f%%)", (double)lines[0].confidence);
    ::dil::log_info("ocrprobe", "read: %s%s", lines[0].text.c_str(), conf);
    return lines[0].text + conf;
}

} // namespace

} // namespace probe

#include "ocrprobe.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::OcrProbe>();
}
