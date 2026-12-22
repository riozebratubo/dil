// dil::ocr where it is not built yet (dil_ocr.h): no engine, every open fails.

#include "dil/ocr/dil_ocr.h"

namespace dil {
namespace ocr {

bool available()
{
    return false;
}

std::string data_dir()
{
    return {};
}

void set_data_dir(const std::string&) {}

std::vector<std::string> models()
{
    return {};
}

struct Engine::Impl
{
    Options options;
};

Engine::Engine() : impl_(new Impl) {}
Engine::~Engine() = default;

bool Engine::open(const Options& options, std::string* error)
{
    impl_->options = options;
    if (error)
        *error = "OCR is not available on this platform yet";
    return false;
}

bool Engine::is_open() const
{
    return false;
}

const Options& Engine::options() const
{
    return impl_->options;
}

void Engine::close() {}

void Engine::reset_underscores() {}

std::vector<Line> Engine::read(const Image&, std::string* error)
{
    if (error)
        *error = "OCR is not available on this platform yet";
    return {};
}

} // namespace ocr
} // namespace dil
