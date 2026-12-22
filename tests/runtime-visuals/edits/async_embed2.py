import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

edit('dil/runtime/dil_image.cpp',
'''        Decoded d;
        if (decode_any(embed_, embed_len_, d, mw0, mh0, wants_frames()))
            take(t, d);
        else
            fail(t, "%s: %s", embed_key_.c_str(), d.error.c_str());
        return;
    }''',
'''        // The bytes are in the binary and last for the process, so a worker can
        // decode them exactly as it decodes a file's.
        if (asynchronous)
        {
            t->status = ImageStatus::Loading;
            const uint8_t* bytes  = embed_;
            const size_t   len    = embed_len_;
            const bool     frames = wants_frames();
            std::thread([t, bytes, len, mw0, mh0, frames]() {
                Decoded d;
                decode_any(bytes, len, d, mw0, mh0, frames);
                t->pending.swap(d.rgba);
                t->pending_frames.swap(d.frames);
                t->pending_w     = d.w;
                t->pending_h     = d.h;
                t->pending_error = d.error;
                t->done.store(true, std::memory_order_release);
            }).detach();
            return;
        }

        Decoded d;
        if (decode_any(embed_, embed_len_, d, mw0, mh0, wants_frames()))
            take(t, d);
        else
            fail(t, "%s: %s", embed_key_.c_str(), d.error.c_str());
        return;
    }''')
print('ok')
