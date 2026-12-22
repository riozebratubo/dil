// DIL platform support: the input method and accessibility bridges, absent.
//
// Compiled in place of the generated dex when the build was given no javac, d8
// or android.jar (see dil/CMakeLists.txt). Neither bridge then ever loads: a
// TextInput hears what NativeActivity delivers without one (raw key events),
// and TalkBack sees an app with nothing to say about itself.
namespace dil {
namespace android {

extern const unsigned char kInputDex[] = { 0 };
extern const unsigned int  kInputDexSize = 0;

} // namespace android
} // namespace dil
