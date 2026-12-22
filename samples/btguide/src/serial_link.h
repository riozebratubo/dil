#pragma once

// SerialLink: a Classic Bluetooth serial port (RFCOMM, the Serial Port
// Profile an HC-05 speaks), turned into lines of text. Pulse's "Serial" page
// uses it for a second kind of gadget; docs/BLUETOOTH.md, "Classic RFCOMM".
//
// Android only in dil::bt today: elsewhere connect() fails with "unsupported".

#include "dil/bt/dil_bt.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pulse {

struct SerialEvents
{
    std::function<void(const std::string& state)> on_state;   // "connecting", "connected", "closed: ..."
    std::function<void(const std::string& line)>  on_line;    // one line received, without its CR LF
};

class SerialLink
{
public:
    explicit SerialLink(SerialEvents events) : ev_(std::move(events)) {}
    ~SerialLink()
    {
        if (link_)
            link_->close();   // quietly: nothing is listening any more
    }

    // The phone's paired devices: an HC-05 has to be paired (PIN 1234 or
    // 0000) before it shows here, in the system's Bluetooth settings or by a
    // `secure` connect, which pairs first.
    static std::vector<dil::bt::Device> paired_devices() { return dil::bt::paired(); }

    void connect(const std::string& address, bool secure);
    bool send_line(const std::string& text);   // adds CR LF; false when not connected
    void close();

    bool connected() const { return link_ && link_->state() == dil::bt::State::Connected; }

private:
    void state(const std::string& s)
    {
        if (ev_.on_state)
            ev_.on_state(s);
    }

    SerialEvents                     ev_;
    std::shared_ptr<dil::bt::Rfcomm> link_;
    std::string                      pending_;   // bytes after the last line end
};

} // namespace pulse
