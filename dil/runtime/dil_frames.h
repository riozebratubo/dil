// DIL - an animation read a frame at a time.
//
// What GIF, animated WebP and animated AVIF come to: a canvas the size of the
// picture, and a way to move it on to the next frame. Only the frame being made
// is held -- not every frame of the animation -- so a long GIF costs a canvas,
// not a canvas per frame. Going back means starting again from the first frame,
// which is what rewind() is for.
//
// A reader keeps a pointer to the bytes it was opened over and never copies
// them: whoever opened it keeps them alive for as long as the reader lives.
//
// Header only: every decoder that animates implements it, and nothing here
// needs a translation unit of its own.
#pragma once

#include <stdint.h>
#include <stddef.h>

#include <string>
#include <vector>

namespace dil {

class FrameReader
{
public:
    virtual ~FrameReader() {}

    int width() const  { return width_; }
    int height() const { return height_; }

    // How many frames there are, and how long each is shown, are known as soon
    // as the reader is open: counting them reads no pixels.
    int frame_count() const { return (int)delays_.size(); }
    int delay_ms(int i) const
    {
        return i >= 0 && i < (int)delays_.size() ? delays_[(size_t)i] : 100;
    }

    // The frame next() made last: width * height * 4 bytes of RGBA, the whole
    // canvas, already composed. Empty before the first next().
    const uint8_t* canvas() const { return canvas_.empty() ? nullptr : canvas_.data(); }

    // Which frame canvas() holds, -1 before the first.
    int index() const { return index_; }

    // Makes the next frame, or the first one again after the last. False
    // leaves `error` saying what was wrong; the canvas is then not to be used.
    virtual bool next(std::string& error) = 0;

    // Back to before the first frame: the next next() makes frame 0.
    virtual void rewind() = 0;

    // Moves on to frame `i`, rewinding first if it is behind. Frames in between
    // are made and composed: that is the only way to know what frame `i` is.
    bool seek(int i, std::string& error)
    {
        if (i < 0 || i >= frame_count())
            i = 0;
        if (index_ > i)
            rewind();
        while (index_ != i)
            if (!next(error))
                return false;
        return true;
    }

protected:
    int                  width_ = 0, height_ = 0;
    std::vector<int>     delays_;
    std::vector<uint8_t> canvas_;
    int                  index_ = -1;
};

// What every browser does with a frame delay too short to show: 100 ms. The
// one rule for every format that animates, so a GIF and a WebP made from it
// play at the same speed.
inline int shown_delay_ms(int ms) { return ms <= 10 ? 100 : ms; }

} // namespace dil
