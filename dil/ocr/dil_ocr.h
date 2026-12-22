// DIL - dil::ocr, reading text out of pixels with Tesseract (opt-in:
// dil_app(... OCR), dil/cmake/dil_ocr.cmake).
//
//     dil::ocr::Engine eng;
//     dil::ocr::Options o;
//     o.model = "eng";                     // eng.traineddata in data_dir()
//     if (!eng.open(o, &err)) ...
//     auto lines = eng.read({ px, w, h, stride, dil::ocr::Format::Bgra }, &err);
//     for (auto& l : lines) use(l.text, l.height);
//
// Tesseract 5 (LSTM only) and Leptonica are fetched and built at configure
// time; the models (*.traineddata) are files in a folder, by default the
// `tessdata` folder beside the program. Windows is built first; on a platform
// the module is not built for yet, available() is false and open() fails.
//
// An Engine is one Tesseract instance: slow to open (the model is loaded),
// fast to reuse. It is not thread-safe -- use one per thread; separate Engines
// may run on separate threads at once.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace ocr {

// Whether this build has an OCR engine at all.
bool available();

// Where models are looked for: set_data_dir() if called, else the `tessdata`
// folder beside the executable, else the folder the build fetched them into
// (a development build run from its build directory).
std::string data_dir();
void set_data_dir(const std::string& dir);

// The models in data_dir(): "eng", "por", ... (the *.traineddata stems), sorted.
std::vector<std::string> models();

struct Box
{
    int x = 0, y = 0, w = 0, h = 0;   // in the image's pixels
};

struct Word
{
    std::string text;                 // UTF-8
    Box         box;
    float       confidence = 0;       // 0..100
};

struct Line
{
    std::string       text;           // UTF-8, the words joined by single spaces
    Box               box;
    // The line's size: Tesseract's row height (x-height plus ascenders), in
    // the image's pixels. The measure to compare font sizes by; a box's
    // height swings with descenders and capitals.
    float             height = 0;
    float             confidence = 0; // 0..100, the line's mean
    std::vector<Word> words;
};

enum class Format
{
    Bgra,   // 4 bytes a pixel, B G R A in memory: a Windows DIB, a DIL texture read back
    Rgba,   // 4 bytes a pixel, R G B A in memory
    Gray,   // 1 byte a pixel
};

struct Image
{
    const uint8_t* pixels = nullptr;
    int            width  = 0;
    int            height = 0;
    int            stride = 0;         // bytes per row
    Format         format = Format::Bgra;
};

// How Tesseract is to split the picture into lines (its page segmentation mode).
enum class Layout
{
    Auto        = 3,    // columns, blocks and lines found for themselves
    SingleBlock = 6,    // one uniform block of text
    SingleLine  = 7,    // one line
    Sparse      = 11,   // as much text as can be found, in no particular order
};

struct Options
{
    // The model(s): a traineddata stem, or several joined by '+' ("eng+por").
    std::string model = "eng";
    // The language's word lists. Off for things that are not words in any
    // language: user names, file names, codes. Fixed when the Engine opens.
    bool        dictionaries = true;
    // Only these characters may be recognised ("" = any), or never these.
    std::string whitelist;
    std::string blacklist;
    Layout      layout = Layout::Auto;
    // The picture is scaled up this much before reading (1..4); 0 = chosen by
    // the picture's size: screen text is small, and Tesseract reads best with
    // capitals around 30 px tall. Boxes and heights come back in the
    // original's pixels either way.
    int         upscale = 0;
    // Light text on a dark background is turned around before reading when
    // the picture is mostly dark.
    bool        auto_invert = true;
    // Runs of underscores ("a___b") counted by their width. Tesseract reads
    // '_' itself, but folds a run into one or miscounts it; each run of '_'
    // it reads is measured (its stroke's ink) and counted against the width
    // of one underscore the Engine has learned: the narrowest run seen since
    // open() or reset_underscores(), taken as a single '_' and kept as a
    // share of its line's row height (so it holds across font sizes). Until
    // one is seen, a run counts as one. For names and codes; off for prose.
    bool        count_underscores = false;
};

class Engine
{
public:
    Engine();
    ~Engine();
    Engine(const Engine&)            = delete;
    Engine& operator=(const Engine&) = delete;

    // Loads the model. False, with why in *error, when it is not there or
    // Tesseract will not start. Opening again with other options replaces it.
    bool open(const Options& options, std::string* error = nullptr);
    bool is_open() const;
    const Options& options() const;
    void close();

    // The lines found in the picture, top to bottom. Empty when there are
    // none, or on an error (said in *error).
    std::vector<Line> read(const Image& image, std::string* error = nullptr);

    // Forgets the single underscore's width learned so far (count_underscores):
    // for a new region or a new kind of text, whose font may differ. open()
    // forgets it too.
    void reset_underscores();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ocr
} // namespace dil
