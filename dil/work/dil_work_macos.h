// dil::work on the Mac: what the host and dil::alarm reach (D92 stage 4). A
// LaunchAgent per request (dil_launch_agents) starts the program with
//
//     --dil-task <name> --dil-task-data <b64> --dil-task-tag <tag> [--dil-task-once] [--dil-task-net] [--dil-task-ac]
//
// and the host runs it here, with no window, and exits with what it answers.
//
// rdil: rdil-work's macos.rs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace work {
namespace macos {

// 0 success, 1 retry (a one-shot retry five minutes out), 2 failure. `net` with no
// network, or `ac` on battery: a retry without running.
int run_task_command(const std::string& name, const std::string& data_base64, const std::string& tag, bool once,
                     bool net, bool ac);

// The program started with `args` at `at_unix_ms`; the same tag replaces. Kept across
// a logout; `interactive` for an alarm's ring.
bool register_exec(const std::string& tag, const std::vector<std::string>& args, int64_t at_unix_ms, bool interactive);
void delete_exec(const std::string& tag);
bool exec_exists(const std::string& tag);

} // namespace macos
} // namespace work
} // namespace dil
