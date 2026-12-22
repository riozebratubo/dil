import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

# --- the declaration --------------------------------------------------------
edit('dil/runtime/dil.h',
'''    // Whether every frame of an animation is wanted, or only the first. An
    // Image shows a still; an AnimatedImage plays it.
    virtual bool wants_frames() const;''',
'''    // Whether every frame of an animation is wanted, or only the first. An
    // Image shows a still; an AnimatedImage plays it.
    virtual bool wants_frames() const;

    // Reads and decodes what `source` names, if that has not happened yet.
    //
    // Deferred rather than done inside set_source() because a screen writes its
    // properties in the order they are written in the file: `sourceSize` after
    // `source` would otherwise arrive after the picture had already been
    // decoded at its full size. By the time anything asks how big the picture
    // is -- measuring, painting -- every property for the frame is in.
    void ensure_loaded() const;''')

edit('dil/runtime/dil.h',
'''    ImageData*  data_ = nullptr;
    std::string source_;
    float       painted_w_ = 0.0f, painted_h_ = 0.0f;''',
'''    mutable ImageData* data_    = nullptr;
    mutable bool        pending_ = false;   // `source_` has not been looked at yet
    std::string         source_;
    float               painted_w_ = 0.0f, painted_h_ = 0.0f;''')

# --- the implementation -----------------------------------------------------
edit('dil/runtime/dil_image.cpp',
'''void Image::set_source(const std::string& path)
{
    if (path == source_ && (data_ || path.empty()))
        return;
    source_ = path;

    if (path.empty())
    {
        data_ = nullptr;
        return;
    }
''',
'''void Image::set_source(const std::string& path)
{
    if (path == source_ && (data_ || pending_ || path.empty()))
        return;
    source_  = path;
    data_    = nullptr;
    pending_ = !path.empty();
}

void Image::ensure_loaded() const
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
''')

edit('dil/runtime/dil_image.cpp',
'''    // A detached thread writing into an object that lives for the process.
    // Nothing else touches `pending` until `done` is set.
    std::thread([t, path, mw, mh, frames]() {''',
'''    // A detached thread writing into an object that lives for the process.
    // Nothing else touches `pending` until `done` is set.
    std::thread([t, path = path, mw, mh, frames]() {''')

edit('dil/runtime/dil_image.cpp',
'''void Image::tick(const Ctx&)
{
    ImageData* t = data_;''',
'''void Image::tick(const Ctx&)
{
    ensure_loaded();
    ImageData* t = data_;''')

edit('dil/runtime/dil_image.cpp',
'''Size Image::pixel_size() const
{
    if (!data_ || data_->status != ImageStatus::Ready)''',
'''Size Image::pixel_size() const
{
    ensure_loaded();
    if (!data_ || data_->status != ImageStatus::Ready)''')

edit('dil/runtime/dil_image.cpp',
'''int Image::status() const
{
    return (int)(data_ ? data_->status : ImageStatus::Null);
}''',
'''int Image::status() const
{
    ensure_loaded();
    return (int)(data_ ? data_->status : ImageStatus::Null);
}''')

edit('dil/runtime/dil_image.cpp',
'''TextureId Image::ready_texture(const Ctx&)
{
    ImageData* t = data_;''',
'''TextureId Image::ready_texture(const Ctx&)
{
    ensure_loaded();
    ImageData* t = data_;''')

edit('dil/runtime/dil_image.cpp',
'''int AnimatedImage::frame_count() const
{
    if (!data_ || data_->status != ImageStatus::Ready)''',
'''int AnimatedImage::frame_count() const
{
    ensure_loaded();
    if (!data_ || data_->status != ImageStatus::Ready)''')

edit('dil/runtime/dil_image.cpp',
'''void AnimatedImage::paint(const Ctx& c)
{
    if (!visible)
        return;

    ImageData* t = data_;''',
'''void AnimatedImage::paint(const Ctx& c)
{
    if (!visible)
        return;

    ensure_loaded();
    ImageData* t = data_;''')

print('deferred load done')
