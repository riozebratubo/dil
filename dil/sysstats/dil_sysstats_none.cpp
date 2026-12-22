// dil::sysstats where a program is not given these figures (Android, iOS):
// every figure is -1.

#include "dil/sysstats/dil_sysstats.h"

namespace dil {
namespace sysstats {

struct Sampler::Impl
{
};

Sampler::Sampler() : impl_(new Impl()) {}
Sampler::~Sampler() = default;

Sample Sampler::sample() { return Sample(); }

} // namespace sysstats
} // namespace dil
