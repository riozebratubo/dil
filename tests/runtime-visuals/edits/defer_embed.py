import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/runtime/dil.h',
'''    mutable ImageData* data_    = nullptr;
    mutable bool        pending_ = false;   // `source_` has not been looked at yet
    std::string         source_;
    float               painted_w_ = 0.0f, painted_h_ = 0.0f;''',
'''    mutable ImageData* data_    = nullptr;
    mutable bool        pending_ = false;   // what is named has not been looked at yet
    std::string         source_;
    float               painted_w_ = 0.0f, painted_h_ = 0.0f;

    // What a literal source left here: dilc read the file at build time and put
    // its bytes, or its pixels, in the binary. Kept rather than decoded on the
    // spot for the same reason a path is -- `sourceSize` is written after
    // `source`, and it has to be in before anything is decoded.
    const uint8_t* embed_       = nullptr;
    size_t         embed_len_   = 0;
    std::string    embed_key_;
    int            embed_w_     = 0, embed_h_ = 0;   // set when the bytes are RGBA''')

edit('dil/runtime/dil_image.cpp',
'''void Image::embed_rgba(const char* key, const uint8_t* rgba, int width, int height)
{
    if (ImageData* t = find(key))
    {
        data_ = t;
        return;
    }
    ImageData* t = add(key);
    t->borrowed = rgba;
    t->width    = width;
    t->height   = height;
    t->status   = ImageStatus::Ready;
    data_       = t;
}

void Image::embed_png(const char* key, const uint8_t* png, size_t size)
{
    if (ImageData* t = find(key))
    {
        data_ = t;
        return;
    }
    ImageData* t = add(key);
    Decoded d;
    if (decode_any(png, size, d, 0, 0, true))
        take(t, d);
    else
        fail(t, "%s: %s", key, d.error.c_str());
    data_ = t;
}

void Image::set_png(const char* key, const uint8_t* png, size_t size)
{
    embed_png(key, png, size);
    source_.clear();
}''',
'''void Image::embed_rgba(const char* key, const uint8_t* rgba, int width, int height)
{
    embed_key_ = key;
    embed_     = rgba;
    embed_len_ = (size_t)width * height * 4;
    embed_w_   = width;
    embed_h_   = height;
    data_      = nullptr;
    pending_   = true;
}

void Image::embed_png(const char* key, const uint8_t* png, size_t size)
{
    embed_key_ = key;
    embed_     = png;
    embed_len_ = size;
    embed_w_   = 0;
    embed_h_   = 0;
    data_      = nullptr;
    pending_   = true;
}

void Image::set_png(const char* key, const uint8_t* png, size_t size)
{
    embed_png(key, png, size);
    source_.clear();
}''')

edit('dil/runtime/dil_image.cpp',
'''void Image::ensure_loaded() const
{
    if (!pending_)
        return;
    pending_ = false;

    const std::string& path = source_;
    if (path.empty())
    {
        data_ = nullptr;
        return;
    }
''',
'''void Image::ensure_loaded() const
{
    if (!pending_)
        return;
    pending_ = false;

    const int mw0 = source_w > 0.0f ? (int)source_w : 0;
    const int mh0 = source_h > 0.0f ? (int)source_h : 0;

    // A literal source: dilc already read the file, so there is nothing to find
    // and nothing that can fail but the decoding.
    if (embed_)
    {
        char ekey[600];
        snprintf(ekey, sizeof(ekey), "%s|%d|%d|%d", embed_key_.c_str(), mw0, mh0,
                 wants_frames() ? 1 : 0);
        if (ImageData* t = find(ekey))
        {
            data_ = t;
            return;
        }

        ImageData* t = add(ekey);
        data_ = t;

        if (embed_w_ > 0)
        {
            // Pixels, already decoded at build time. Borrowed when they are
            // wanted whole, and box-filtered into their own copy when not.
            Decoded d;
            d.w = embed_w_;
            d.h = embed_h_;
            if (mw0 > 0 && mh0 > 0)
            {
                d.rgba.assign(embed_, embed_ + embed_len_);
                shrink_to(d, mw0, mh0);
            }
            if (d.rgba.empty() || (d.w == embed_w_ && d.h == embed_h_))
            {
                t->borrowed = embed_;
                t->width    = embed_w_;
                t->height   = embed_h_;
                t->status   = ImageStatus::Ready;
            }
            else
            {
                take(t, d);
            }
            return;
        }

        Decoded d;
        if (decode_any(embed_, embed_len_, d, mw0, mh0, wants_frames()))
            take(t, d);
        else
            fail(t, "%s: %s", embed_key_.c_str(), d.error.c_str());
        return;
    }

    const std::string& path = source_;
    if (path.empty())
    {
        data_ = nullptr;
        return;
    }
''')

edit('dil/runtime/dil_image.cpp',
'''    const int  mw     = source_w > 0.0f ? (int)source_w : 0;
    const int  mh     = source_h > 0.0f ? (int)source_h : 0;
    const bool frames = wants_frames();''',
'''    const int  mw     = mw0;
    const int  mh     = mh0;
    const bool frames = wants_frames();''')

edit('dil/runtime/dil_image.cpp',
'''void Image::set_source(const std::string& path)
{
    if (path == source_ && (data_ || pending_ || path.empty()))
        return;
    source_  = path;
    data_    = nullptr;
    pending_ = !path.empty();
}''',
'''void Image::set_source(const std::string& path)
{
    if (path == source_ && (data_ || pending_ || path.empty()))
        return;
    source_    = path;
    embed_     = nullptr;   // a path replaces whatever was embedded
    embed_len_ = 0;
    data_      = nullptr;
    pending_   = !path.empty();
}''')

print('embed deferred')
