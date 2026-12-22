// dil::work -- what a platform supplies. Not for apps.
//
//   Android   dil_work_android.cpp   JobScheduler, DownloadManager (DilWork.java)
//   Windows   dil_work_win32.cpp     Task Scheduler, BITS
//   other     dil_work_none.cpp      nothing: false, 0, Unknown
#pragma once

#include "dil/work/dil_work.h"

namespace dil {
namespace work {
namespace backend {

// `tag` is the request's identity, already defaulted to the task name.
bool schedule(const Request& r, const std::string& tag);
void cancel(const std::string& tag);
bool scheduled(const std::string& tag);

// The system's downloader. Ids from here are below kAppDownloadBase.
int64_t        system_download(const SystemDownload& d);
DownloadStatus system_status(int64_t id);
void           system_cancel(int64_t id);

// Why nothing is scheduled, for the log: "" when this backend is real.
const char* unavailable_reason();

} // namespace backend

// Ids of downloads dil::work runs itself (download()) start here, clear of
// any id a system downloader hands out -- and end below 2^31, so that every
// id fits a .dil's `int`: Work.download() answers one and Work.cancelDownload()
// takes it back, and a DIL `real` is a float, which cannot hold a number this
// size exactly. (Until 2026-10-01 the base was 2^40, and an id kept in a .dil
// came back as another one. An id written to disk before that is still above
// this base, and still read as one of dil::work's own.)
constexpr int64_t kAppDownloadBase = int64_t(1) << 30;
constexpr int64_t kAppDownloadEnd  = int64_t(1) << 31;   // one past the last

namespace detail {
// dil_work.cpp's, for the backends: the directory dil::work keeps its own
// files in (<files>/dil_work), created on first ask; "" without files_dir().
std::string state_dir();
// The outstanding-downloads list: an id the app started, until the hook has
// heard it end.
void remember_download(int64_t id);
} // namespace detail

} // namespace work
} // namespace dil
