// FFmpeg, as a table of functions loaded at run time (dil::video only).
#pragma once

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/mediacodec.h>   // Android's route; a stub in every other build
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <string>

namespace dil {
namespace video {

#define DIL_FF_AVUTIL(F)                                                                             \
    F(av_frame_alloc) F(av_frame_free) F(av_frame_unref) F(av_frame_move_ref) F(av_malloc) F(av_free) \
    F(av_buffer_ref) F(av_buffer_unref) F(av_hwdevice_ctx_alloc) F(av_hwdevice_ctx_init)              \
    F(av_hwdevice_ctx_create) F(av_hwframe_transfer_data) F(av_hwframe_map) F(av_strerror)            \
    F(av_log_set_level) F(av_display_rotation_get) F(av_channel_layout_default)                       \
    F(av_channel_layout_uninit)

#define DIL_FF_AVCODEC(F)                                                                            \
    F(avcodec_find_decoder) F(avcodec_find_decoder_by_name) F(avcodec_alloc_context3)                 \
    F(avcodec_free_context) F(avcodec_parameters_to_context) F(avcodec_open2) F(avcodec_send_packet)  \
    F(avcodec_receive_frame) F(avcodec_flush_buffers) F(avcodec_get_hw_config) F(av_packet_alloc)     \
    F(av_packet_free) F(av_packet_unref) F(av_packet_side_data_get) F(av_mediacodec_release_buffer)

#define DIL_FF_AVFORMAT(F)                                                                           \
    F(avformat_alloc_context) F(avformat_open_input) F(avformat_find_stream_info)                     \
    F(avformat_close_input) F(av_read_frame) F(av_seek_frame) F(avio_alloc_context)                   \
    F(avio_context_free) F(av_find_best_stream)

#define DIL_FF_SWSCALE(F) F(sws_getCachedContext) F(sws_scale) F(sws_freeContext) F(sws_getCoefficients) F(sws_setColorspaceDetails)

#define DIL_FF_SWRESAMPLE(F) F(swr_alloc_set_opts2) F(swr_init) F(swr_convert) F(swr_free)

#define DIL_FF_ALL(F) DIL_FF_AVUTIL(F) DIL_FF_AVCODEC(F) DIL_FF_AVFORMAT(F) DIL_FF_SWSCALE(F) DIL_FF_SWRESAMPLE(F)

struct Ff
{
#define DIL_FF_MEMBER(name) decltype(&::name) name = nullptr;
    DIL_FF_ALL(DIL_FF_MEMBER)
#undef DIL_FF_MEMBER
};

// The table, loading the libraries the first time. Null when they cannot be
// loaded; `err` then says why. Any thread.
const Ff* ff(std::string* err = nullptr);

} // namespace video
} // namespace dil
