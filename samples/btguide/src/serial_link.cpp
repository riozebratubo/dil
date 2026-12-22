#include "serial_link.h"

namespace pulse {

void SerialLink::connect(const std::string& address, bool secure)
{
    close();
    dil::bt::RfcommOptions o;   // the Serial Port Profile's UUID by default
    o.secure = secure;          // secure pairs first when it has to; an adapter that cannot pair needs false

    dil::bt::StreamEvents ev;   // dil::net::tcp's shape: the same protocol code runs over either
    ev.on_connected = [this] { state("connected"); };
    ev.on_data      = [this](const std::string& bytes) {
        // A chunk is however much arrived, not a message: split it ourselves.
        pending_ += bytes;
        size_t nl;
        while ((nl = pending_.find('\n')) != std::string::npos)
        {
            std::string line = pending_.substr(0, nl);
            pending_.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (ev_.on_line)
                ev_.on_line(line);
        }
    };
    ev.on_closed = [this](const std::string& why) {
        link_.reset();
        state(why.empty() ? "closed by the device" : "closed: " + why);
    };
    pending_.clear();
    link_ = dil::bt::Rfcomm::connect(address, o, std::move(ev));
    state("connecting");
}

bool SerialLink::send_line(const std::string& text) { return link_ && link_->send(text + "\r\n"); }

void SerialLink::close()
{
    if (!link_)
        return;
    link_->close();   // no callback runs again, so say it ourselves
    link_.reset();
    state("closed");
}

} // namespace pulse
