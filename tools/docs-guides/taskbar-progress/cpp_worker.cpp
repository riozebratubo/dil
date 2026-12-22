// docs/TASKBAR_PROGRESS.md, "From C++": a job on a thread of its own reports
// back through dil::post(), because dil::taskbar_progress, like every window
// call, belongs to the frame thread. Syntax-checked by check.sh; not built.
#include "dil/runtime/dil_after.h"
#include "dil/taskbar/dil_taskbar_progress.h"

#include <thread>

bool copy_one_file(int index);   // yours: the slow part

void copy_files(int count)
{
    dil::taskbar_progress::start();                      // frame thread: indeterminate
    std::thread([count] {
        for (int i = 0; i < count; ++i)
        {
            if (!copy_one_file(i))
            {
                dil::post([] { dil::taskbar_progress::error(); });
                return;
            }
            const double percent = 100.0 * (i + 1) / count;
            dil::post([percent] { dil::taskbar_progress::set(percent); });
        }
        dil::post([] { dil::taskbar_progress::end(); });
    }).detach();
}
