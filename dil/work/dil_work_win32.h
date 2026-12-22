// dil::work on Windows -- what the host calls. Not for apps.
//
// A scheduled task is a Task Scheduler task under \DIL\<app id>\ that starts
// the exe with
//
//     --dil-task <name> --dil-task-data <base64> --dil-task-tag <tag> [--dil-task-once]
//
// and a BITS download that ends starts it with
//
//     --dil-download-done <job guid>
//
// Either way the host makes no window: it sets the app's identity, calls one of
// these, and exits with what it answers.
#pragma once

#include <cstdint>
#include <string>

namespace dil {
namespace work {
namespace win32 {

// Runs the task in this process; the exit code: 0 success, 1 retry (a one-shot
// retry was scheduled five minutes out), 2 failure.
int run_task_command(const std::string& name, const std::string& data_base64, const std::string& tag, bool once);

// Settles a finished BITS job (the file moved into place) and runs its on-done
// task, if it named one.
int download_done_command(const std::string& guid);

// For dil::alarm: a Task Scheduler task of the app's folder
// that starts the exe with `args` at `at_unix_ms` (one already due starts at
// once), waking the machine for it when `wake` says so, with no time limit on
// what it starts; the same tag replaces. delete_exec() takes it out,
// exec_exists() says whether it is still there.
bool register_exec(const std::string& tag, const std::string& args, int64_t at_unix_ms, bool wake,
                   const std::string& description);
void delete_exec(const std::string& tag);
bool exec_exists(const std::string& tag);

} // namespace win32
} // namespace work
} // namespace dil
