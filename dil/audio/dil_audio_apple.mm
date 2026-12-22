// dil::audio on macOS and iOS: CoreAudio, an output AudioUnit.
//
// macOS: kAudioUnitSubType_DefaultOutput, which follows the default device by
// itself and converts whatever format it is given; the microphone through a
// HAL output unit with only its input bus enabled.
// iOS: RemoteIO for both, after the AVAudioSession is given its category --
// Playback, or PlayAndRecord once something records -- and made active. The
// session's interruptions (a call, Siri) are what audio focus is on iOS: they
// reach Player's focus handlers through focus_request() below.
//
// Always 32-bit float, interleaved, at the device's rate unless one was
// asked for (the unit converts).

#include "dil/audio/dil_audio_backend.h"

#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <AVFoundation/AVFoundation.h>
#else
#include <CoreAudio/CoreAudio.h>
#endif

#include <atomic>
#include <vector>

namespace dil {
namespace audio {
namespace detail {
namespace {

#if TARGET_OS_IPHONE
// The session: Playback for output alone, PlayAndRecord once an input opens.
bool g_session_record = false;

bool session_up(bool record, Latency latency, std::string& error)
{
    AVAudioSession* s = [AVAudioSession sharedInstance];
    NSError* err = nil;
    if (record)
        g_session_record = true;
    NSString* category = g_session_record ? AVAudioSessionCategoryPlayAndRecord : AVAudioSessionCategoryPlayback;
    AVAudioSessionCategoryOptions opts = g_session_record ? AVAudioSessionCategoryOptionDefaultToSpeaker |
                                                                AVAudioSessionCategoryOptionAllowBluetoothA2DP
                                                          : 0;
    if (![s setCategory:category withOptions:opts error:&err])
    {
        error = std::string("AVAudioSession setCategory: ") + (err ? err.localizedDescription.UTF8String : "failed");
        return false;
    }
    if (latency == Latency::Low)
        [s setPreferredIOBufferDuration:0.005 error:nil];
    else if (latency == Latency::PowerSaving)
        [s setPreferredIOBufferDuration:0.093 error:nil];
    if (![s setActive:YES error:&err])
    {
        error = std::string("AVAudioSession setActive: ") + (err ? err.localizedDescription.UTF8String : "failed");
        return false;
    }
    return true;
}
#endif

class AppleDevice final : public Device
{
public:
    AppleDevice(bool input, const StreamOptions& want, const Callbacks& cb)
        : input_(input), want_(want), cb_(cb)
    {
    }

    ~AppleDevice() override
    {
        if (unit_)
        {
            AudioOutputUnitStop(unit_);
            AudioUnitUninitialize(unit_);
            AudioComponentInstanceDispose(unit_);
        }
    }

    bool open(std::string& error)
    {
#if TARGET_OS_IPHONE
        if (!session_up(input_, want_.latency, error))
            return false;
#endif
        AudioComponentDescription d = {};
        d.componentType         = kAudioUnitType_Output;
        d.componentManufacturer = kAudioUnitManufacturer_Apple;
#if TARGET_OS_IPHONE
        d.componentSubType = kAudioUnitSubType_RemoteIO;
#else
        d.componentSubType = input_ ? kAudioUnitSubType_HALOutput : kAudioUnitSubType_DefaultOutput;
#endif
        AudioComponent comp = AudioComponentFindNext(nullptr, &d);
        if (!comp || AudioComponentInstanceNew(comp, &unit_) != noErr)
        {
            error = "no CoreAudio output unit";
            return false;
        }

        const UInt32 on = 1, off = 0;
        if (input_)
        {
            // Input on bus 1, output off on bus 0.
            if (AudioUnitSetProperty(unit_, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &on,
                                     sizeof on) != noErr)
            {
                error = "the microphone could not be enabled";
                return false;
            }
            AudioUnitSetProperty(unit_, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &off,
                                 sizeof off);
#if !TARGET_OS_IPHONE
            AudioObjectPropertyAddress a = { kAudioHardwarePropertyDefaultInputDevice,
                                             kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
            AudioDeviceID dev = 0;
            UInt32 size = sizeof dev;
            if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, &dev) != noErr || !dev)
            {
                error = "no microphone";
                return false;
            }
            AudioUnitSetProperty(unit_, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &dev,
                                 sizeof dev);
#endif
        }

        // The hardware side's format: its rate is the device's.
        AudioStreamBasicDescription hw = {};
        UInt32 size = sizeof hw;
        AudioUnitGetProperty(unit_, kAudioUnitProperty_StreamFormat,
                             input_ ? kAudioUnitScope_Input : kAudioUnitScope_Output, input_ ? 1 : 0, &hw, &size);
        double rate = want_.sample_rate > 0 ? want_.sample_rate : hw.mSampleRate;
#if TARGET_OS_IPHONE
        if (want_.sample_rate <= 0)
            rate = [AVAudioSession sharedInstance].sampleRate;
#endif
        if (rate <= 0)
            rate = 48000;
        ch_ = want_.channels == 1 ? 1 : 2;

        AudioStreamBasicDescription f = {};
        f.mSampleRate       = rate;
        f.mFormatID         = kAudioFormatLinearPCM;
        f.mFormatFlags      = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        f.mFramesPerPacket  = 1;
        f.mChannelsPerFrame = (UInt32)ch_;
        f.mBitsPerChannel   = 32;
        f.mBytesPerFrame    = 4 * (UInt32)ch_;
        f.mBytesPerPacket   = f.mBytesPerFrame;
        // Ours is the app side: the output unit's input scope, the input unit's output scope.
        if (AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat,
                                 input_ ? kAudioUnitScope_Output : kAudioUnitScope_Input, input_ ? 1 : 0, &f,
                                 sizeof f) != noErr)
        {
            error = "CoreAudio refused float samples";
            return false;
        }

        AURenderCallbackStruct rcb = {};
        rcb.inputProcRefCon = this;
        if (input_)
        {
            rcb.inputProc = on_input;
            AudioUnitSetProperty(unit_, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &rcb,
                                 sizeof rcb);
        }
        else
        {
            rcb.inputProc = on_render;
            AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &rcb,
                                 sizeof rcb);
        }

        UInt32 max_frames = 4096;
        size = sizeof max_frames;
        AudioUnitGetProperty(unit_, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0,
                             &max_frames, &size);
        in_buf_.assign((size_t)(max_frames > 0 ? max_frames : 4096) * ch_ * 2, 0.0f);

        if (AudioUnitInitialize(unit_) != noErr)
        {
            error = "AudioUnitInitialize failed";
            return false;
        }

        granted_.sample_rate   = (int)rate;
        granted_.channels      = ch_;
        granted_.buffer_frames = (int)max_frames;
#if TARGET_OS_IPHONE
        AVAudioSession* s      = [AVAudioSession sharedInstance];
        granted_.buffer_frames = (int)(s.IOBufferDuration * rate);
        granted_.latency_ms    = 1000.0 * ((input_ ? s.inputLatency : s.outputLatency) + s.IOBufferDuration);
#else
        granted_.latency_ms = 1000.0 * max_frames / rate;
#endif
        if (AudioOutputUnitStart(unit_) != noErr)
        {
            error = "AudioOutputUnitStart failed";
            return false;
        }
        return true;
    }

    Granted  granted() const override { return granted_; }
    void     start() override { AudioOutputUnitStart(unit_); }
    void     stop() override { AudioOutputUnitStop(unit_); }
    uint64_t glitches() const override { return glitches_.load(); }

private:
    const bool         input_;
    StreamOptions      want_;
    Callbacks          cb_;
    AudioUnit          unit_ = nullptr;
    int                ch_   = 2;
    Granted            granted_;
    std::vector<float> in_buf_;
    std::atomic<uint64_t> glitches_{0};

    static OSStatus on_render(void* ref, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 frames,
                              AudioBufferList* io)
    {
        AppleDevice* d = (AppleDevice*)ref;
        float* out = (float*)io->mBuffers[0].mData;
        d->cb_.render(d->cb_.user, out, (int)frames, d->ch_);
        return noErr;
    }

    static OSStatus on_input(void* ref, AudioUnitRenderActionFlags* flags, const AudioTimeStamp* ts, UInt32 bus,
                             UInt32 frames, AudioBufferList*)
    {
        AppleDevice* d = (AppleDevice*)ref;
        if ((size_t)frames * d->ch_ > d->in_buf_.size())
        {
            d->glitches_.fetch_add(1);
            return noErr;
        }
        AudioBufferList list;
        list.mNumberBuffers              = 1;
        list.mBuffers[0].mNumberChannels = (UInt32)d->ch_;
        list.mBuffers[0].mDataByteSize   = frames * 4 * (UInt32)d->ch_;
        list.mBuffers[0].mData           = d->in_buf_.data();
        if (AudioUnitRender(d->unit_, flags, ts, bus, frames, &list) != noErr)
        {
            d->glitches_.fetch_add(1);
            return noErr;
        }
        d->cb_.capture(d->cb_.user, d->in_buf_.data(), (int)frames, d->ch_);
        return noErr;
    }
};

} // namespace

std::unique_ptr<Device> open_output(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    std::unique_ptr<AppleDevice> d(new AppleDevice(false, want, cb));
    if (!d->open(error))
        return nullptr;
    return d;
}

std::unique_ptr<Device> open_input(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
#if DIL_AUDIO_RECORD
    std::unique_ptr<AppleDevice> d(new AppleDevice(true, want, cb));
    if (!d->open(error))
        return nullptr;
    return d;
#else
    (void)want;
    (void)cb;
    error = "recording is not in this build (dil_app(... AUDIO record))";
    return nullptr;
#endif
}

bool backend_available() { return true; }

#if TARGET_OS_IPHONE
//-----------------------------------------------------------------------------
// Focus on iOS: the session's interruptions
//-----------------------------------------------------------------------------

namespace {
void (*g_focus_notify)(int) = nullptr;
id   g_observer             = nil;
} // namespace

bool focus_request(void (*notify)(int), int /*usage*/)
{
    g_focus_notify = notify;
    if (g_observer)
        return true;
    g_observer = [[NSNotificationCenter defaultCenter]
        addObserverForName:AVAudioSessionInterruptionNotification
                    object:[AVAudioSession sharedInstance]
                     queue:nil
                usingBlock:^(NSNotification* n) {
                  NSNumber* type = n.userInfo[AVAudioSessionInterruptionTypeKey];
                  if (!g_focus_notify || !type)
                      return;
                  if (type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan)
                      g_focus_notify((int)focus::Change::LostTransient);
                  else
                  {
                      // Ended: the session comes back only when asked to.
                      [[AVAudioSession sharedInstance] setActive:YES error:nil];
                      g_focus_notify((int)focus::Change::Gained);
                  }
                }];
    return true;
}

void focus_abandon()
{
    if (g_observer)
        [[NSNotificationCenter defaultCenter] removeObserver:g_observer];
    g_observer     = nil;
    g_focus_notify = nullptr;
}
#endif

} // namespace detail
} // namespace audio
} // namespace dil
