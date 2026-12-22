// dil::toast::system_show()'s DilSystemToast.java, absent: compiled in place of
// the generated dex when the build was given no javac, d8 or android.jar.
// system_show() is then DIL's drawn toast.
namespace dil {
namespace notify {

extern const unsigned char kSystemToastDex[] = { 0 };
extern const unsigned int  kSystemToastDexSize = 0;

} // namespace notify
} // namespace dil
