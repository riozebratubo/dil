// dil::work on iOS: what the host calls (D92 stage 4). See dil_work_ios.mm.
#pragma once

namespace dil {
namespace work {
namespace ios {

// The two BGTaskScheduler handlers, registered before the app's launch ends (iOS
// refuses them after): the host calls it before UIApplicationMain.
void register_handlers();

} // namespace ios
} // namespace work
} // namespace dil
