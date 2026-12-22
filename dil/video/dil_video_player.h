// dil::video's insides: a Player (a thread demuxing and decoding one file, a
// clock, the sound), and the hardware backend's seam. Not for apps.
#pragma once

#include "dil/render/dil_draw.h"
#include "dil/video/dil_ffmpeg.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace dil {
namespace video {

// One decoded picture, waiting for its time.
struct Frame
{
    AVFrame*             hw = nullptr;   // still on the GPU (hw_blit()'s route)
    std::shared_ptr<void> shared;        // or converted on the GPU into a texture the renderer opens (hw_convert())
    std::vector<uint8_t> rgba;           // or already converted (premultiplied = opaque)
    int                  w = 0, h = 0;   // of rgba or shared
    double               pts = 0.0;      // seconds on the player's clock, loops included
    ~Frame();
};

class Voice;

class Player
{
public:
    Player(std::string path, AVBufferRef* hw_device);   // takes the reference
    ~Player();

    const std::string& path() const { return path_; }

    // All frame thread.
    void set_target(int w, int h);        // the size software frames are converted to
    void set_playing(bool on, double now);
    void set_muted(bool on);
    void set_loop(bool on);
    void seek(double seconds);
    void rewind_to_warm();                // back to the start, paused and muted
    void fall_back_to_software();         // the GPU route failed at presenting
    void first_presented();               // current() has been put on screen: the clock may run
    // Waiting in the warm list, off screen: one frame decoded ahead, not kQueueMax
    // (2026-12-17: six 4K frames each, converted for nothing, on threads the frames
    // and the keys then waited behind). Taken for the screen, it goes on.
    void set_waiting(bool on);

    // Moves the clock to `now`. True when current() has become a newer frame.
    // `next_due` gets the seconds until something changes, or -1 to look again soon.
    bool                    update(double now, double& next_due);
    std::unique_ptr<Frame>& current() { return current_; }

    bool        has_frame() const { return shown_any_; }
    double      position() const;
    double      duration() const { return duration_.load(); }
    bool        has_audio() const { return has_audio_.load(); }
    bool        failed(std::string* err = nullptr) const;
    int         rotation() const { return rotation_.load(); }   // clockwise degrees
    void        display_size(int& w, int& h) const;             // upright, 0x0 until known
    bool        hdr() const { return hdr_.load(); }

    // Stops the thread (blocks). The reaper's.
    void stop();

private:
    void run();
    bool open_file();
    bool open_video(bool use_hw);
    bool open_audio();
    void close_audio();
    void decode_video(const AVPacket* pkt);
    void decode_audio(const AVPacket* pkt);
    void push_frame(AVFrame* f);
    bool wait_for_room();
    void set_error(const std::string& e);

    std::string  path_;
    AVBufferRef* hw_device_ = nullptr;

public:
    AVBufferRef* hw_device() const { return hw_device_; }

private:

    // The decoding thread's.
    void*            input_     = nullptr;
    AVFormatContext* fmt_       = nullptr;
    AVIOContext*     avio_      = nullptr;
    AVCodecContext*  vctx_      = nullptr;
    AVCodecContext*  actx_      = nullptr;
    SwrContext*      swr_       = nullptr;
    SwsContext*      sws_       = nullptr;
    void*            conv_      = nullptr;   // hw_convert()'s state
    AVFrame*         tmp_       = nullptr;
    int              vstream_   = -1, astream_ = -1;
    bool             using_hw_  = false;
    int              frames_out_ = 0;
    double           start_time_ = 0.0;     // of the video stream, seconds
    double           loop_offset_ = 0.0;
    double           run_end_    = 0.0;     // where this pass through the file ends
    double           frame_dur_  = 1.0 / 30.0;
    double           drop_before_ = -1.0;   // a seek: frames before this are not shown
    bool             cannot_decode_ = false;
    bool             audio_open_ = false;

    std::thread             thread_;
    mutable std::mutex      mu_;
    std::condition_variable cv_;
    std::deque<std::unique_ptr<Frame>> queue_;
    bool   quit_      = false;
    bool   want_loop_ = true;
    double seek_to_   = -1.0;
    std::shared_ptr<Voice> voice_for_decoder_;
    std::string error_;
    bool   failed_ = false;
    bool   ended_  = false;   // played out and not looping: nothing more will come
    bool   waiting_ = false;  // set_waiting(): the queue holds one frame
    int    target_w_ = 1920, target_h_ = 1080;

    // The frame thread's (and position()).
    std::unique_ptr<Frame> current_;
    bool   playing_   = false;
    bool   started_   = false;
    bool   shown_any_ = false;
    bool   awaiting_present_ = false;   // started, and the clock held until the first frame is up
    bool   presented_        = false;
    double base_pts_  = 0.0, base_wall_ = 0.0, paused_at_ = 0.0;
    double last_pts_  = 0.0;
    bool   muted_     = true;
    uint32_t voice_id_ = 0;
    std::shared_ptr<Voice> voice_;

    std::atomic<double> clock_{ 0.0 };
    std::atomic<double> duration_{ 0.0 };
    std::atomic<bool>   has_audio_{ false };
    std::atomic<bool>   want_audio_{ false };
    std::atomic<int>    rotation_{ 0 };
    std::atomic<int>    disp_w_{ 0 }, disp_h_{ 0 };
    std::atomic<bool>   hdr_{ false };
    std::atomic<bool>   quit_atomic_{ false };
    std::atomic<bool>   want_software_{ false };
};

// What turns frames into the texture the element draws. Frame thread.
struct Presenter
{
    ~Presenter();
    TextureId tex  = 0;
    int       w    = 0, h = 0;
    int       gen  = -1;
    void*     blit = nullptr;   // the hardware backend's state
    bool      target = false;   // tex is a target texture (hardware), not an uploaded one
    bool present(Frame& f, Player& p, int want_w, int want_h);
    void reset();
};

// Whether FFmpeg has finished loading; starts it if not. Never blocks.
bool loaded_now();

// The hardware backend (dil_video_d3d11.cpp, dil_video_vaapi.cpp).
// The device the decoders use: the renderer's own (VAAPI), or one of their own
// on the renderer's adapter (D3D11), so decoding never holds up the frames.
// hw_device_for_renderer() gives the first (a new reference); for the second it
// notes the renderer's device and gives null, and each Player's thread asks
// hw_device_for_decoder(), which makes the device once, there.
AVBufferRef*  hw_device_for_renderer();   // a new reference, or null. Frame thread.
AVBufferRef*  hw_device_for_decoder();    // a new reference, or null. Any thread.
AVPixelFormat hw_pixel_format();
AVHWDeviceType hw_device_type();
// Two routes from a decoded GPU frame to the element's texture. hw_converts()
// says which this backend takes.
//  - hw_blit(): the frame thread converts the decoder's own frame (VAAPI).
//  - hw_convert(): the decoding thread converts it, on the decoders' device, into
//    a texture the renderer's device can open (Frame::shared); the frame thread
//    then only copies that on the GPU, hw_present_shared() (D3D11).
bool hw_converts();
// `device`: the Player's (MediaCodec's frames say nothing of the decoder they came from).
bool hw_blit(void*& state, AVFrame* frame, AVBufferRef* device, TextureId target, int w, int h, int rotation);   // frame thread
// The decoder that drives the hardware for `id`, by name, where it is one of its own
// (Android's <codec>_mediacodec); null where the software decoder's hwaccel is.
const char* hw_decoder_name(AVCodecID id);
bool hw_convert(void*& state, const AVFrame* frame, int w, int h, int rotation, Frame& out);   // decoding thread
void hw_convert_free(void*& state);   // the Player's teardown
bool hw_present_shared(void*& state, const Frame& f, TextureId target);   // frame thread; target is f.w x f.h
// `context_alive`: false after the GPU's context went (its objects went with it).
// Frees hw_blit()'s or hw_present_shared()'s state.
void hw_blit_free(void*& state, bool context_alive);   // frame thread

// Colours (dil_video.cpp): whether a frame needs tone mapping.
inline bool frame_is_hdr(const AVFrame* f)
{
    return f->color_trc == AVCOL_TRC_SMPTE2084 || f->color_trc == AVCOL_TRC_ARIB_STD_B67;
}

// Tears a Player down on a thread of its own.
void retire(std::shared_ptr<Player> p);

// The registry the element and set_warm() share. Frame thread.
std::shared_ptr<Player> acquire(const std::string& path);
void                    give_back(std::shared_ptr<Player> p);
void                    set_active(const std::shared_ptr<Player>& p);
void                    clear_active(const Player* p);

} // namespace video
} // namespace dil
