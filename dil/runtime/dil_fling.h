// DIL - Android's fling curve.
//
// What a flick coasts along after the finger lets go, taken from
// android.widget.OverScroller's SplineOverScroller so that a DIL list comes to
// rest where a Java one would: the same friction, the same duration, and the
// same shape -- quick off the mark with a long soft tail -- rather than the
// constant deceleration Flickable uses or the exponential decay a
// ScrollView used to.
//
// Everything here is in device pixels and seconds; `scale` is pixels per dp.
#pragma once

namespace dil {
namespace fling {

// ViewConfiguration's, in dp per second: a finger that lifts slower than the
// first leaves nothing behind, and anything above the second is clamped to it.
constexpr float kMinVelocity = 50.0f;
constexpr float kMaxVelocity = 8000.0f;

// How long the coast lasts, in seconds, and how far it carries, in px. The
// velocity is a magnitude and must be above kMinVelocity * scale.
float duration(float velocity_px, float scale);
float distance(float velocity_px, float scale);

// Where the coast is once `t` of its duration has passed, 0..1: `d` is the
// share of the distance covered, and `v` the share covered per unit of t --
// so the speed in px per second is v * distance / duration.
void sample(float t, float& d, float& v);

} // namespace fling
} // namespace dil
