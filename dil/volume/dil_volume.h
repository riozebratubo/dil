// dil::volume -- the system's master output volume and mute: what the
// taskbar's speaker or the menu bar's sound slider moves.
//
//     int  v = dil::volume::level();          // 0..100, -1 when it cannot say
//     dil::volume::adjust(+5);                // and unmutes, as a volume key does
//     dil::volume::set_muted(true);
//     int  m = dil::volume::muted();          // 1, 0, or -1 when it cannot say
//
// Always the current default output device: plugging headphones in, or picking
// another output in the system's settings, moves every call here to it.
//
//   Windows  Core Audio (IAudioEndpointVolume of the default console render
//            endpoint), re-resolved when the default device changes.
//   Linux    PulseAudio's default sink (PipeWire answers it too, through
//            pipewire-pulse), libpulse opened at run time: without it,
//            available() is false.
//   macOS    CoreAudio's default output device: its master volume, else the
//            left and right channels (written without a Mac to try it on).
//   Android, iOS: available() is false and every call fails.
//
// Each call asks the system then and there (a few microseconds on Windows and
// macOS, one round trip to the sound server on Linux), so a caller that shows
// the level polls it -- the system's own slider may move it at any time.
// Frame thread, or any one thread at a time.
//
// Opt-in: dil_app(... SYSTEM_VOLUME).
#pragma once

namespace dil {
namespace volume {

// Whether there is an output device whose volume can be read.
bool available();

// 0..100; -1 when there is no device, or it has no volume of its own.
int level();

// Sets the level (clamped to 0..100). False when it could not be set.
bool set_level(int percent);

// level() + delta, clamped; a positive delta unmutes first, as a volume key does.
bool adjust(int delta);

// 1 muted, 0 not, -1 when it cannot say.
int muted();

bool set_muted(bool muted);

// Mutes when not muted, and the other way round.
bool toggle_muted();

} // namespace volume
} // namespace dil
