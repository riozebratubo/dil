// The targets guide's C++ -- see exporter.h.

#include "exporter.h"

#include <cstdio>
#include <filesystem>
#include <utility>

#include "dil/platform/dil_platform.h"
#include "dil/support/dil_secret.h"

namespace exporter {
namespace {

const char* const kTokenKey = "notesexporter.token";

bool write_all(const std::string& path, const std::string& bytes)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok;
}

std::string token_path() { return dil::platform::files_dir() + "/token.sealed"; }

std::function<void(const std::string&)> g_open;

void open_hook(const std::string& path)
{
    if (g_open)
        g_open(path);
}

} // namespace

std::string write_export(const std::string& name, const std::string& text)
{
    const std::string dir = dil::platform::files_dir() + "/exports";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string path = dir + "/" + name;
    return write_all(path, text) ? path : std::string();
}

std::string read_text(const std::string& path)
{
    std::string out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    std::fclose(f);
    return out;
}

bool share_export(const std::string& name, const std::string& text)
{
    if (write_export(name, text).empty())
        return false;
    // The path is relative to files_dir(): on Android DIL's FileProvider hands
    // it out as a content:// URI, which is why the app says FILE_PROVIDER.
    return dil::platform::share_file("exports/" + name, "text/plain", "Share the note");
}

bool share_text(const std::string& text) { return dil::platform::share_text(text); }

bool secrets_available() { return dil::secret::available(); }

bool save_token(const std::string& token)
{
    std::error_code ec;
    if (token.empty())
        return std::filesystem::remove(token_path(), ec) || !ec;
    std::string sealed;
    if (!dil::secret::seal(kTokenKey, token, sealed))
        return false;
    return write_all(token_path(), sealed);
}

std::string load_token()
{
    const std::string sealed = read_text(token_path());
    std::string plain;
    // A blob that no longer opens (Android: the app's data was cleared, or the
    // keystore reset) is "ask again", never corruption.
    if (sealed.empty() || !dil::secret::open(kTokenKey, sealed, plain))
        return std::string();
    return plain;
}

void on_open_file(std::function<void(const std::string&)> fn)
{
    g_open = std::move(fn);
    dil::platform::set_open_file_hook(&open_hook);
}

} // namespace exporter
