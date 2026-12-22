// dil::audio on Android 7 (API 24/25): OpenSL ES, behind AAudio, only with
// dil_app(... AUDIO opensl) -- the cost of reaching phones without AAudio is
// this file, libOpenSLES, and a little more latency there.
//
// A buffer-queue player (or recorder) of 16-bit PCM, double-buffered: each
// completed buffer's callback renders (or hands over) the next. 16-bit rather
// than float because float PCM through SLAndroidDataFormat_PCM_EX is not
// dependable on the devices old enough to need this.

#include "dil/audio/dil_audio_backend.h"

#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/log.h>

#include <atomic>
#include <cmath>
#include <vector>

#define DIL_SL_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "dil.audio", __VA_ARGS__)

namespace dil {
namespace audio {
namespace detail {
namespace {

class SlDevice final : public Device
{
public:
    SlDevice(bool input, const StreamOptions& want, const Callbacks& cb)
        : input_(input), want_(want), cb_(cb)
    {
    }

    ~SlDevice() override
    {
        if (player_)
            (*player_)->Destroy(player_);
        if (mix_)
            (*mix_)->Destroy(mix_);
        if (engine_obj_)
            (*engine_obj_)->Destroy(engine_obj_);
    }

    bool open(std::string& error)
    {
        rate_ = want_.sample_rate > 0 ? want_.sample_rate : 48000;
        ch_   = want_.channels == 1 ? 1 : 2;
        // 10 ms a buffer (20 with PowerSaving), two in flight.
        frames_ = rate_ / (want_.latency == Latency::PowerSaving ? 50 : 100);
        if (want_.latency == Latency::Low)
            frames_ = rate_ / 200;
        for (auto& b : pcm_)
            b.assign((size_t)frames_ * ch_, 0);
        f32_.assign((size_t)frames_ * ch_, 0.0f);

        if (slCreateEngine(&engine_obj_, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS ||
            (*engine_obj_)->Realize(engine_obj_, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS ||
            (*engine_obj_)->GetInterface(engine_obj_, SL_IID_ENGINE, &engine_) != SL_RESULT_SUCCESS)
        {
            error = "OpenSL ES: no engine";
            return false;
        }

        SLDataLocator_AndroidSimpleBufferQueue loc_bq = { SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, 2 };
        SLDataFormat_PCM fmt = {};
        fmt.formatType    = SL_DATAFORMAT_PCM;
        fmt.numChannels   = (SLuint32)ch_;
        fmt.samplesPerSec = (SLuint32)rate_ * 1000;   // milliHz
        fmt.bitsPerSample = SL_PCMSAMPLEFORMAT_FIXED_16;
        fmt.containerSize = SL_PCMSAMPLEFORMAT_FIXED_16;
        fmt.channelMask   = ch_ == 1 ? SL_SPEAKER_FRONT_CENTER : (SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT);
        fmt.endianness    = SL_BYTEORDER_LITTLEENDIAN;

        SLresult r;
        if (input_)
        {
            SLDataLocator_IODevice loc_dev = { SL_DATALOCATOR_IODEVICE, SL_IODEVICE_AUDIOINPUT,
                                               SL_DEFAULTDEVICEID_AUDIOINPUT, nullptr };
            SLDataSource src = { &loc_dev, nullptr };
            SLDataSink   snk = { &loc_bq, &fmt };
            const SLInterfaceID ids[] = { SL_IID_ANDROIDSIMPLEBUFFERQUEUE };
            const SLboolean     req[] = { SL_BOOLEAN_TRUE };
            r = (*engine_)->CreateAudioRecorder(engine_, &player_, &src, &snk, 1, ids, req);
        }
        else
        {
            if ((*engine_)->CreateOutputMix(engine_, &mix_, 0, nullptr, nullptr) != SL_RESULT_SUCCESS ||
                (*mix_)->Realize(mix_, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
            {
                error = "OpenSL ES: no output mix";
                return false;
            }
            SLDataLocator_OutputMix loc_mix = { SL_DATALOCATOR_OUTPUTMIX, mix_ };
            SLDataSource src = { &loc_bq, &fmt };
            SLDataSink   snk = { &loc_mix, nullptr };
            const SLInterfaceID ids[] = { SL_IID_ANDROIDSIMPLEBUFFERQUEUE };
            const SLboolean     req[] = { SL_BOOLEAN_TRUE };
            r = (*engine_)->CreateAudioPlayer(engine_, &player_, &src, &snk, 1, ids, req);
        }
        if (r != SL_RESULT_SUCCESS || (*player_)->Realize(player_, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
        {
            error = input_ ? "OpenSL ES: could not open the microphone" : "OpenSL ES: could not open the output";
            return false;
        }
        if (input_)
            (*player_)->GetInterface(player_, SL_IID_RECORD, &rec_itf_);
        else
            (*player_)->GetInterface(player_, SL_IID_PLAY, &play_itf_);
        (*player_)->GetInterface(player_, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &bq_);
        (*bq_)->RegisterCallback(bq_, on_buffer, this);

        granted_.sample_rate   = rate_;
        granted_.channels      = ch_;
        granted_.buffer_frames = frames_;
        granted_.latency_ms    = 2000.0 * frames_ / rate_;
        start();
        return true;
    }

    Granted  granted() const override { return granted_; }
    uint64_t glitches() const override { return 0; }

    void start() override
    {
        if (input_)
        {
            // The callback reads pcm_[next_] as the one that finished: after a
            // stop on an odd count it would hand over the buffer still filling
            // and queue it a second time, for the rest of the recording.
            next_ = 0;
            for (auto& b : pcm_)
                (*bq_)->Enqueue(bq_, b.data(), (SLuint32)(b.size() * 2));
            (*rec_itf_)->SetRecordState(rec_itf_, SL_RECORDSTATE_RECORDING);
        }
        else
        {
            for (int i = 0; i < 2; ++i)
                fill_and_enqueue();
            (*play_itf_)->SetPlayState(play_itf_, SL_PLAYSTATE_PLAYING);
        }
    }

    void stop() override
    {
        if (input_)
            (*rec_itf_)->SetRecordState(rec_itf_, SL_RECORDSTATE_STOPPED);
        else
            (*play_itf_)->SetPlayState(play_itf_, SL_PLAYSTATE_STOPPED);
        (*bq_)->Clear(bq_);
    }

private:
    const bool    input_;
    StreamOptions want_;
    Callbacks     cb_;
    int           rate_ = 48000, ch_ = 2, frames_ = 480;
    std::vector<int16_t> pcm_[2];
    std::vector<float>   f32_;
    int           next_ = 0;
    Granted       granted_;

    SLObjectItf   engine_obj_ = nullptr;
    SLEngineItf   engine_     = nullptr;
    SLObjectItf   mix_        = nullptr;
    SLObjectItf   player_     = nullptr;
    SLPlayItf     play_itf_   = nullptr;
    SLRecordItf   rec_itf_    = nullptr;
    SLAndroidSimpleBufferQueueItf bq_ = nullptr;

    void fill_and_enqueue()
    {
        std::vector<int16_t>& b = pcm_[next_];
        next_ ^= 1;
        cb_.render(cb_.user, f32_.data(), frames_, ch_);
        for (size_t i = 0; i < b.size(); ++i)
            b[i] = (int16_t)std::lrint(clamp_sample(f32_[i]) * 32767.0f);
        (*bq_)->Enqueue(bq_, b.data(), (SLuint32)(b.size() * 2));
    }

    static void on_buffer(SLAndroidSimpleBufferQueueItf, void* user)
    {
        SlDevice* d = (SlDevice*)user;
        if (!d->input_)
        {
            d->fill_and_enqueue();
            return;
        }
        std::vector<int16_t>& b = d->pcm_[d->next_];
        d->next_ ^= 1;
        for (size_t i = 0; i < b.size(); ++i)
            d->f32_[i] = b[i] / 32768.0f;
        d->cb_.capture(d->cb_.user, d->f32_.data(), d->frames_, d->ch_);
        (*d->bq_)->Enqueue(d->bq_, b.data(), (SLuint32)(b.size() * 2));
    }
};

} // namespace

std::unique_ptr<Device> opensl_open(bool input, const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    std::unique_ptr<SlDevice> d(new SlDevice(input, want, cb));
    if (!d->open(error))
        return nullptr;
    return d;
}

} // namespace detail
} // namespace audio
} // namespace dil
