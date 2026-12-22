// DIL - which adverts a scan hands on (ScanOptions::every_advert).
//
// Kept by each backend beside its scan and asked on whatever thread the
// platform reports adverts on, before the advert is posted to the frame
// thread: an advert that says nothing new costs no frame. The Android backend
// filters in Java instead (DilBluetooth.java), before anything crosses JNI.
#pragma once

#include <mutex>
#include <string>
#include <unordered_map>

#include "dil/bt/dil_bt.h"

namespace dil {
namespace bt {

class AdvertFilter
{
public:
    explicit AdvertFilter(bool every = false) : every_(every) {}

    // ScanOptions::every_advert, set before the scan starts.
    void set_every(bool on) { every_ = on; }

    // Whether `a` is the first heard from its address, or says something the
    // ones before it from there did not. The signal strength is left out.
    //
    // What an advert leaves out is filled in from those before it: an active
    // scan hears a device's advert and its scan response apart (Windows
    // reports them so), the name in one and the services in the other, and
    // each alone would read as news every time. `a` is handed on filled in.
    bool pass(Advert& a)
    {
        if (every_)
            return true;
        std::lock_guard<std::mutex> hold(lock_);
        auto it = seen_.find(a.address);
        if (it == seen_.end())
        {
            seen_.emplace(a.address, a);
            return true;
        }
        Advert& was = it->second;
        if (a.name.empty())
            a.name = was.name;
        if (a.services.empty())
            a.services = was.services;
        if (a.manufacturer_id < 0)
        {
            a.manufacturer_id   = was.manufacturer_id;
            a.manufacturer_data = was.manufacturer_data;
        }
        a.connectable = a.connectable || was.connectable;
        // The rule: manufacturer data is updated in place (its deviceUpdated,
        // not deviceDiscovered) -- phones and earbuds turn theirs over all the
        // time, and each one handed on was a frame. Kept, so the next advert
        // handed on carries the latest.
        const bool news = a.name != was.name || a.services != was.services || a.connectable != was.connectable;
        if (news)
            was = a;
        else
        {
            was.manufacturer_id   = a.manufacturer_id;
            was.manufacturer_data = a.manufacturer_data;
        }
        return news;
    }

private:
    bool                                    every_;
    std::mutex                              lock_;
    std::unordered_map<std::string, Advert> seen_;
};

} // namespace bt
} // namespace dil
