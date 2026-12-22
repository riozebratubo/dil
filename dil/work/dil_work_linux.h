// dil::work on Linux: what the host and dil::alarm / dil::notify reach (D92 stage 4).
// A systemd user timer per request starts the program with
//
//     --dil-task <name> --dil-task-data <base64> --dil-task-tag <tag> [--dil-task-once] [--dil-task-net]
//
// and the host runs it here, with no window, and exits with what it answers.
//
// rdil: rdil-work's linux.rs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace work {
namespace linux_work {

// 0 success, 1 retry (a one-shot retry five minutes out), 2 failure. `net`: with no
// default route it is a retry without running.
int run_task_command(const std::string& name, const std::string& data_base64, const std::string& tag, bool once,
                     bool net);

// The program started with `args` at `at_unix_ms`; the same tag replaces. Kept across a
// reboot.
bool register_exec(const std::string& tag, const std::vector<std::string>& args, int64_t at_unix_ms,
                   const std::string& description);
void delete_exec(const std::string& tag);
bool exec_exists(const std::string& tag);

} // namespace linux_work
} // namespace work
} // namespace dil
