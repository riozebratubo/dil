// strings-test.ps1 links the runtime's input and focus without dil_screen.cpp,
// whose dil::app this is: which device is in use, no matter to strings.
namespace dil::app {
void set_keyboard_navigation(bool on);
void set_keyboard_navigation(bool) {}
} // namespace dil::app
