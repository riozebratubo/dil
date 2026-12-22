// The running instance's message port: see dil_instance_port.h.

#include "dil/support/macos/dil_instance_port.h"

#include <CoreFoundation/CoreFoundation.h>

namespace dil {
namespace instance_port {
namespace {

void (*g_handler)(int, const std::string&) = nullptr;
CFMessagePortRef g_port = nullptr;   // the process's once made

CFStringRef name_of(const std::string& app_id)
{
    const std::string n = app_id + ".DilInstance";
    return CFStringCreateWithBytes(nullptr, (const UInt8*)n.data(), (CFIndex)n.size(), kCFStringEncodingUTF8, false);
}

CFDataRef callout(CFMessagePortRef, SInt32 msgid, CFDataRef data, void*)
{
    std::string bytes;
    if (data)
        bytes.assign((const char*)CFDataGetBytePtr(data), (size_t)CFDataGetLength(data));
    if (g_handler)
        g_handler((int)msgid, bytes);
    return nullptr;
}

} // namespace

bool serve(const std::string& app_id, void (*handler)(int, const std::string&))
{
    g_handler = handler;
    if (g_port)
        return true;
    CFStringRef      name = name_of(app_id);
    CFMessagePortContext ctx = { 0, nullptr, nullptr, nullptr, nullptr };
    Boolean          should_free = false;
    CFMessagePortRef p = CFMessagePortCreateLocal(nullptr, name, &callout, &ctx, &should_free);
    CFRelease(name);
    if (!p)
        return false;   // the name is taken: another instance serves
    CFRunLoopSourceRef src = CFMessagePortCreateRunLoopSource(nullptr, p, 0);
    if (!src)
        return false;
    CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
    g_port = p;   // the port and its source are the process's: never released
    return true;
}

bool send(const std::string& app_id, int msgid, const std::string& data)
{
    CFStringRef      name   = name_of(app_id);
    CFMessagePortRef remote = CFMessagePortCreateRemote(nullptr, name);
    CFRelease(name);
    if (!remote)
        return false;
    CFDataRef d  = CFDataCreate(nullptr, (const UInt8*)data.data(), (CFIndex)data.size());
    const bool ok = CFMessagePortSendRequest(remote, msgid, d, 5.0, 0.0, nullptr, nullptr) == kCFMessagePortSuccess;
    CFRelease(d);
    CFRelease(remote);
    return ok;
}

} // namespace instance_port
} // namespace dil
