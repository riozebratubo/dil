#pragma once

// Tapes' C++: the memo list and what is done to memos (kept, deleted,
// shared), and the tone generator. ui/studio.dil's Studio global is written
// from here, and the Memos page binds memos().
//
// Memos live in files_dir()/memos as Ogg Opus. AudioRecorder records a WAV at
// Studio.recordPath (the cache); keep_take() encodes it to Opus on a worker
// thread and adds it to the list, deleting the WAV.

#include "studio.dil.h"

#include "dil/runtime/dil_model.h"

#include <string>

namespace tapes {

// Sets the globals up and reads the memo folder; harmless to call again.
void ensure();

dil::Model<ui::MemoRow>* memos();

void keep_take(const std::string& wav);
void delete_memo(const std::string& file);
void share_memo(const std::string& file);   // as MP3, through the share sheet

void tone_start(double hz, double gain);
void tone_stop();
void tone_set(double hz, double gain);
void set_low_latency(bool on);
std::string device_line();

} // namespace tapes
