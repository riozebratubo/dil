// DIL settings: what `persist property` writes to and reads
// back, so a screen's own state survives the app being killed.
//
// A file in internal storage in DIL's own format, not SharedPreferences through
// JNI.
// That makes it identical on the device and in the desktop preview -- the same
// parser, the same file, the same behaviour -- which is what a preview is for,
// and it costs no Java, no dex and no JNI round trip.
//
// The format is one `key=value` line per setting, UTF-8, with `\\`, `\n` and
// `\r` escaped in the value so a string setting may hold anything:
//
//     # dil settings 1
//     MainScreen.page=12
//     MainScreen.darkMode=true
//     MainScreen.lastUser=Ada\nLovelace
//
// A key dilc generates is "<Component>.<property>". A key it does not know is
// left alone by load/flush, so two components (or a future version) may share
// a file without treading on each other.
//
// Writes are held in memory and written through immediately by default, since
// a `persist` property moves rarely (a page, a toggle, a name) and losing one
// to a kill is worse than the write. set_autoflush(false) plus an explicit
// flush() is there for a screen that knows it is about to write a burst.
//
// A write goes to "<path>.new" and is renamed over the file in one step, so a
// kill at any moment leaves the old file or the new one, whole.
#pragma once

#include <stdint.h>

#include <stddef.h>
#include <string>

namespace dil {
namespace settings {

// Where the file lives. On Android that is the activity's internalDataPath;
// in the preview it is next to the build. Loads it immediately, replacing
// whatever was held. Safe to call with a path that does not exist yet -- that
// is simply an empty store, and the first flush() creates it.
void open(const std::string& path);

// Whether open() found a file to read. False is not an error; it is a first
// run.
bool loaded();

// A read with a fallback for a key that is not there -- which is what every
// `persist` property does at construction, with its own default.
bool        get_bool(const char* key, bool fallback);
int         get_int(const char* key, int fallback);
float       get_real(const char* key, float fallback);
// A .dil's real is a double: `persist property real` reads and writes these,
// which keep every digit (the float pair cut 12.3456789012 to 12.3456789).
double      get_real(const char* key, double fallback);
std::string get_string(const char* key, const std::string& fallback);
unsigned    get_color(const char* key, unsigned fallback);

// Writes. Each is a no-op when the stored value is already what is being
// written, so the generated per-frame watcher costs nothing while nothing
// moves.
void set_bool(const char* key, bool v);
void set_int(const char* key, int v);
void set_real(const char* key, float v);
void set_real(const char* key, double v);
void set_string(const char* key, const std::string& v);
void set_color(const char* key, unsigned v);

// Off makes set_*() only mark the store dirty; flush() then writes. On (the
// default) writes through on every change.
void set_autoflush(bool on);

// Writes the file if anything changed since the last one. True when the file
// is up to date afterwards -- including "nothing to do". A host should call it
// when the app is going away as well, in case autoflush was turned off.
bool flush();

// Forgets everything held, without touching the file. For a test, and for a
// host swapping stores.
void clear();

// Instance state: what Android keeps in the activity's saved state for a task
// the system killed in the background and restores, and forgets when the user
// swipes the task away -- unlike the file above, which survives both. The host
// hands over what it was given back at start (set_restored_state), and on
// APP_CMD_SAVE_STATE asks the saver, if anything set one (a Navigator with
// `persist`). Other platforms have no such thing and never
// call these; what would use them keeps its state in the file instead.
void               set_restored_state(const void* bytes, size_t size);
const std::string& restored_state();
void               set_state_saver(std::string (*fn)());
bool               save_state(std::string& out);   // false: nothing to save

} // namespace settings
} // namespace dil
