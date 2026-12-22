#include "hr_protocol.h"

namespace pulse {

namespace {

int u8(const std::string& b, size_t i) { return (unsigned char)b[i]; }
int u16(const std::string& b, size_t i) { return u8(b, i) | (u8(b, i + 1) << 8); }   // little-endian, as GATT is

} // namespace

// Flags, then the value, then what the flags say follows:
//   bit 0      the heart rate is a uint16 (else a uint8)
//   bits 1-2   sensor contact: bit 2 "supported", bit 1 "detected"
//   bit 3      energy expended follows, uint16 kJ
//   bit 4      RR intervals follow, uint16 each in 1/1024 s, to the end
HeartRate parse_heart_rate(const std::string& b)
{
    HeartRate hr;
    if (b.size() < 2)
        return hr;
    const int flags = u8(b, 0);
    size_t    i     = 1;
    if (flags & 0x01)
    {
        if (b.size() < 3)
            return hr;
        hr.bpm = u16(b, i);
        i += 2;
    }
    else
        hr.bpm = u8(b, i++);
    hr.contact_supported = (flags & 0x04) != 0;
    hr.contact           = (flags & 0x02) != 0;
    if (flags & 0x08)
    {
        if (i + 2 > b.size())
            return hr;
        hr.energy_kj = u16(b, i);
        i += 2;
    }
    if (flags & 0x10)
        for (; i + 2 <= b.size(); i += 2)
            hr.rr_ms.push_back(u16(b, i) * 1000 / 1024);
    hr.ok = true;
    return hr;
}

const char* body_location_name(int code)
{
    switch (code)
    {
    case 0: return "other";
    case 1: return "chest";
    case 2: return "wrist";
    case 3: return "finger";
    case 4: return "hand";
    case 5: return "ear lobe";
    case 6: return "foot";
    default: return "";
    }
}

std::string encode_heart_rate(int bpm, bool contact, const std::vector<int>& rr_ms)
{
    std::string b;
    int         flags = 0x04 | (contact ? 0x02 : 0) | (rr_ms.empty() ? 0 : 0x10);
    b += (char)flags;
    b += (char)(bpm & 0xff);
    for (int ms : rr_ms)
    {
        const int v = ms * 1024 / 1000;
        b += (char)(v & 0xff);
        b += (char)((v >> 8) & 0xff);
    }
    return b;
}

} // namespace pulse
