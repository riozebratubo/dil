// Probe header for t41_keyed_reads.dil (F4): a tiny C++
// backing store a keyed native global function reads from.
#pragma once

inline float g_param_values[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

inline float probe_param_value(int id)
{
    return (id >= 0 && id < 4) ? g_param_values[id] : 0.0f;
}
