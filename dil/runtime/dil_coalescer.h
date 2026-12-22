#pragma once

// dil::Coalescer<Key, Value> -- last-value-per-key batching on a fixed
// window, with an immediate lane alongside it for values that must not wait.
// A knob dragged sends many writes a second, only the
// latest of which matters by the time the window flushes; a press/release
// pair (rare, and where the order relative to the batch matters) should go
// out right away instead of waiting behind it or being replaced by it. What
// SynthController's ~20 Hz coalesced parameter writes need, with
// setParamNow as the immediate lane.
//
//     dil::Coalescer<int, float> writes;
//     writes.on_flush([](int id, float v) { link->write_param(id, v); });
//     writes.put(paramId, value);       // batched: only the last per id survives
//     writes.put_now(paramId, value);   // immediate: goes out on the next pump()
//     writes.pump();                    // called once per window, e.g. from a
//                                        // dil::SerialWorker's tick(50, ...)
//
// Header-only: it owns no thread and starts no timer of its own, so pay for
// it is one instantiation, not a translation unit. put()/put_now() may be
// called from any thread; pump() from one thread at a time, typically the
// worker whose tick drives the window, and not from inside on_flush(). on_flush() runs on whichever thread
// calls pump(), in this order: every immediate value, in the order put_now()
// was called, then each key still pending in the batch, in no particular
// order. Nothing is left pending once pump() returns.

#include <functional>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dil {

template <typename Key, typename Value>
class Coalescer
{
public:
    void on_flush(std::function<void(const Key&, const Value&)> fn) { flush_ = std::move(fn); }

    // Replaces whatever was pending for this key; only the latest survives.
    void put(const Key& key, Value value)
    {
        std::lock_guard<std::mutex> hold(lock_);
        batched_[key] = std::move(value);
    }

    // Queued ahead of the batch, in the order put_now() was called. Also drops
    // whatever put() left pending for this key: that value is older and would
    // otherwise flush AFTER this one (immediate values flush first in pump()),
    // silently overwriting it. A press/release pair landing inside the same
    // window as a knob dragged on the same key is the case this matters for.
    void put_now(const Key& key, Value value)
    {
        std::lock_guard<std::mutex> hold(lock_);
        batched_.erase(key);
        immediate_.emplace_back(key, std::move(value));
    }

    // Drops whatever put() left pending for this key, without queuing a value
    // of its own. For a caller that sends a key's frame itself, outside pump()
    // entirely, and only needs the batch not to re-send a now-stale value
    // later.
    void cancel(const Key& key)
    {
        std::lock_guard<std::mutex> hold(lock_);
        batched_.erase(key);
    }

    // Drops everything pending, immediate and batched alike, without flushing
    // any of it. For tearing down the link this is batching writes for: those
    // values are for a connection that is gone, not ones to send to the next
    // one.
    void clear()
    {
        std::lock_guard<std::mutex> hold(lock_);
        batched_.clear();
        immediate_.clear();
    }

    // What is pending is swapped with the last window's emptied containers,
    // which keep their capacity and buckets: a knob dragged for a while does
    // not allocate a map every window.
    void pump()
    {
        {
            std::lock_guard<std::mutex> hold(lock_);
            immediate_.swap(flushing_immediate_);
            batched_.swap(flushing_batched_);
        }
        if (flush_)
        {
            for (auto& kv : flushing_immediate_)
                flush_(kv.first, kv.second);
            for (auto& kv : flushing_batched_)
                flush_(kv.first, kv.second);
        }
        flushing_immediate_.clear();
        flushing_batched_.clear();
    }

    // True once put()/put_now() has queued something pump() has not yet run.
    bool pending() const
    {
        std::lock_guard<std::mutex> hold(lock_);
        return !immediate_.empty() || !batched_.empty();
    }

private:
    mutable std::mutex                            lock_;
    std::unordered_map<Key, Value>                batched_;
    std::vector<std::pair<Key, Value>>            immediate_;
    std::function<void(const Key&, const Value&)> flush_;

    // pump()'s own, outside the lock: only the thread pumping touches them.
    std::unordered_map<Key, Value>     flushing_batched_;
    std::vector<std::pair<Key, Value>> flushing_immediate_;
};

} // namespace dil
