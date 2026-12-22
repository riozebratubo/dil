// DIL - QR codes (ISO/IEC 18004), DIL's own encoder: text in, the matrix of
// modules out, and that matrix as RGBA for an Image. Byte mode (UTF-8 as it
// is), versions 1 to 40 picked by size, the four error-correction levels,
// Reed-Solomon over GF(256), and the mask the standard's penalty rules
// prefer. Encoding only: reading a code is the phone camera app's job.
//
//     dil::QrCode qr = dil::encode_qr("an app's files?...");
//     std::vector<uint8_t> rgba; int w, h;
//     dil::qr_to_rgba(qr, 8, rgba, w, h);      // 8 pixels a module, a 4-module quiet zone
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {

enum class QrLevel : uint8_t
{
    Low,        // ~7% of the code may be lost
    Medium,     // ~15%
    Quartile,   // ~25%
    High,       // ~30%
};

struct QrCode
{
    int                  version = 0;   // 1..40; 0 when the text did not fit
    int                  size = 0;      // modules a side: 17 + 4 * version
    int                  mask = 0;
    std::vector<uint8_t> modules;       // size * size, row by row, 1 dark

    bool valid() const { return version > 0; }
    bool dark(int x, int y) const { return modules[(size_t)y * size + x] != 0; }
};

// The smallest version that holds `text` at `level` (raised to a better level
// while it still fits in that version). Invalid when it is longer than
// version 40 holds (2953 bytes at Low).
QrCode encode_qr(const std::string& text, QrLevel level = QrLevel::Medium);

// Black on white, `scale` pixels a module, `border` modules of white around
// (4 is what readers expect).
void qr_to_rgba(const QrCode& qr, int scale, std::vector<uint8_t>& rgba, int& width, int& height, int border = 4);

} // namespace dil
