// dil::volume on macOS: CoreAudio's default output device (see dil_volume.h).
// Written without a Mac to try it on, from an app's macOS server, which
// ran it.
//
// A device has a master volume element, or only per-channel ones (many USB
// headsets and HDMI outputs): the level is then the louder of left and right,
// and setting it sets both. Some have no volume at all (a digital output the
// receiver controls): level() is -1 there.

#import <CoreAudio/CoreAudio.h>

#include <algorithm>

#include "dil/volume/dil_volume_backend.h"

namespace dil {
namespace volume {
namespace detail {

namespace {

const AudioObjectPropertyElement kMain       = kAudioObjectPropertyElementMain;
const AudioObjectPropertyElement kChannels[] = { 1, 2 };

AudioObjectPropertyAddress address_of(AudioObjectPropertySelector sel, AudioObjectPropertyElement el)
{
    AudioObjectPropertyAddress a{};
    a.mSelector = sel;
    a.mScope    = kAudioDevicePropertyScopeOutput;
    a.mElement  = el;
    return a;
}

bool has(AudioObjectID d, AudioObjectPropertySelector sel, AudioObjectPropertyElement el)
{
    const AudioObjectPropertyAddress a = address_of(sel, el);
    return AudioObjectHasProperty(d, &a) == TRUE;
}

template <class T> bool read(AudioObjectID d, AudioObjectPropertySelector sel, AudioObjectPropertyElement el, T& out)
{
    const AudioObjectPropertyAddress a = address_of(sel, el);
    UInt32                           n = sizeof(out);
    return AudioObjectGetPropertyData(d, &a, 0, nullptr, &n, &out) == noErr;
}

template <class T> bool write(AudioObjectID d, AudioObjectPropertySelector sel, AudioObjectPropertyElement el, T v)
{
    const AudioObjectPropertyAddress a        = address_of(sel, el);
    Boolean                          settable = false;
    if (AudioObjectIsPropertySettable(d, &a, &settable) != noErr || !settable)
        return false;
    return AudioObjectSetPropertyData(d, &a, 0, nullptr, sizeof(v), &v) == noErr;
}

AudioObjectID default_output()
{
    AudioObjectPropertyAddress a{};
    a.mSelector      = kAudioHardwarePropertyDefaultOutputDevice;
    a.mScope         = kAudioObjectPropertyScopeGlobal;
    a.mElement       = kAudioObjectPropertyElementMain;
    AudioObjectID d  = kAudioObjectUnknown;
    UInt32        n  = sizeof(d);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &n, &d) != noErr)
        return kAudioObjectUnknown;
    return d;
}

} // namespace

bool available() { return default_output() != kAudioObjectUnknown; }

int level()
{
    const AudioObjectID d = default_output();
    if (d == kAudioObjectUnknown)
        return -1;
    Float32 v = 0;
    if (has(d, kAudioDevicePropertyVolumeScalar, kMain))
    {
        if (!read(d, kAudioDevicePropertyVolumeScalar, kMain, v))
            return -1;
    }
    else
    {
        bool any = false;
        for (AudioObjectPropertyElement c : kChannels)
        {
            Float32 cv = 0;
            if (has(d, kAudioDevicePropertyVolumeScalar, c) && read(d, kAudioDevicePropertyVolumeScalar, c, cv))
            {
                v   = std::max(v, cv);
                any = true;
            }
        }
        if (!any)
            return -1;
    }
    return (int)(v * 100.0f + 0.5f);
}

bool set_level(int percent)
{
    const AudioObjectID d = default_output();
    if (d == kAudioObjectUnknown)
        return false;
    const Float32 v = (Float32)percent / 100.0f;
    if (has(d, kAudioDevicePropertyVolumeScalar, kMain))
        return write(d, kAudioDevicePropertyVolumeScalar, kMain, v);
    bool any = false;
    for (AudioObjectPropertyElement c : kChannels)
        if (has(d, kAudioDevicePropertyVolumeScalar, c))
            any = write(d, kAudioDevicePropertyVolumeScalar, c, v) || any;
    return any;
}

int muted()
{
    const AudioObjectID d = default_output();
    UInt32              m = 0;
    if (d == kAudioObjectUnknown || !has(d, kAudioDevicePropertyMute, kMain) ||
        !read(d, kAudioDevicePropertyMute, kMain, m))
        return -1;
    return m ? 1 : 0;
}

bool set_muted(bool m)
{
    const AudioObjectID d = default_output();
    return d != kAudioObjectUnknown && has(d, kAudioDevicePropertyMute, kMain) &&
           write(d, kAudioDevicePropertyMute, kMain, (UInt32)(m ? 1 : 0));
}

} // namespace detail
} // namespace volume
} // namespace dil
