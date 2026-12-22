// dil::work where there is no scheduler: the preview, a desktop other than
// Windows. Tasks still run in-process through dil::work::run(); nothing is
// scheduled and nothing is downloaded.

#include "dil/work/dil_work_backend.h"

namespace dil {
namespace work {
namespace backend {

const char* unavailable_reason() { return "no background scheduler here (the preview, or an unsupported platform)"; }

bool schedule(const Request&, const std::string&) { return false; }
void cancel(const std::string&) {}
bool scheduled(const std::string&) { return false; }

int64_t system_download(const SystemDownload&) { return 0; }
DownloadStatus system_status(int64_t id)
{
    DownloadStatus s;
    s.id = id;
    return s;
}
void system_cancel(int64_t) {}

} // namespace backend
} // namespace work
} // namespace dil
