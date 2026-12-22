// dil::media -- the device's photo and video library: what a gallery app
// lists, shows, trashes and moves.
//
// On Android it is MediaStore. Every photo and video on shared storage is a
// row there, and the "albums" a gallery shows are its buckets: the folders
// that hold media (DCIM/Camera, Pictures/Screenshots, WhatsApp Images...). An
// album here is such a folder, named by its path relative to the volume
// ("DCIM/Camera/", with MediaStore's trailing slash), so moving a picture to
// another album is moving its file.
//
//     auto albums = dil::media::albums();                 // newest first
//     dil::media::Query q;
//     q.folder = albums[0].folder;
//     auto items = dil::media::items(q);                  // newest first
//     dil::media::trash({items[0].id}, true);             // into the system's trash
//
// Desktop (Windows, Linux, macOS, and the preview): the same calls over a
// folder of pictures -- set_desktop_root(), or $DIL_MEDIA_ROOT, or the user's
// Pictures folder -- each subfolder holding pictures an album, trash a hidden
// ".dil-trash" folder beside them. It is there so a gallery runs and is tested
// on the desktop, not to be a desktop photo manager.
//
// Pictures for an Image: register_image_providers() installs two sized
// providers, so
//
//     Image { source: "image://dilthumb/" + model.key; asynchronous: true; sourceSize.width: 256 }
//     Image { source: "image://dilmedia/" + model.key; asynchronous: true; sourceSize.width: w }
//
// show the system's cached thumbnail (MediaStore's loadThumbnail: no decode of
// the photo at all once it has one, HEIC and videos included) and the picture
// itself decoded at the size asked for (ImageDecoder: EXIF orientation applied,
// HEIC included). `key` is Item::key(): "i<id>" or "v<id>", and anything after
// a further "/" is ignored -- append the modification time so an edited photo
// is a new picture to the cache.
//
// Threads: any. Every call is a blocking query or update; the provider calls
// come from DIL's decode workers. A call made with no access answers empty or
// false, with `*error` saying so.
//
// Opt-in: dil_app(... MEDIA_LIBRARY). Android's half carries its Java as a dex
// of its own (dil/media/android/DilMedia.java), and the app's manifest names the
// permissions (MANAGE_EXTERNAL_STORAGE for a gallery that deletes and moves
// other apps' pictures without asking each time; READ_MEDIA_IMAGES and
// READ_MEDIA_VIDEO, or READ_EXTERNAL_STORAGE before Android 13, to read).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace media {

enum class Kind : uint8_t
{
    Image,
    Video,
};

struct Item
{
    int64_t     id = 0;            // MediaStore's _ID (desktop: a hash of the path)
    Kind        kind = Kind::Image;
    std::string name;              // the file's name, "IMG_20261029_101500.jpg"
    std::string folder;            // relative to the volume, with a trailing "/": "DCIM/Camera/"; "/" for the top level
    std::string path;              // absolute, for reading the bytes (needs all-files access on Android 11+)
    std::string mime;              // "image/jpeg", "video/mp4"
    int64_t     size = 0;          // bytes
    int64_t     taken_ms = 0;      // when it was taken (DATE_TAKEN), else when it was last modified
    int64_t     modified_ms = 0;   // the file's modification time, to the second
    int         width = 0;         // as stored, before `orientation`
    int         height = 0;
    int         orientation = 0;   // degrees clockwise the picture is shown turned: 0, 90, 180, 270
    int64_t     duration_ms = 0;   // a video's
    int64_t     generation = 0;    // MediaStore's GENERATION_MODIFIED (Android 11+), 0 elsewhere
    bool        trashed = false;
    int64_t     expires_ms = 0;    // a trashed item's: when the system deletes it for good

    // What the image providers take: "i<id>" or "v<id>".
    std::string key() const { return (kind == Kind::Video ? "v" : "i") + std::to_string(id); }
};

struct Album
{
    std::string folder;            // the key: "DCIM/Camera/"
    std::string name;              // what a gallery calls it: the folder's last part, "Camera"
    int         count = 0;         // photos and videos in it, not trashed
    int         videos = 0;        // of which videos
    int64_t     cover_id = 0;      // the newest item, for the album's picture
    Kind        cover_kind = Kind::Image;
    int64_t     cover_modified_ms = 0;
    int64_t     latest_ms = 0;     // when the newest one was taken
    int64_t     bytes = 0;         // the size of everything in it

    std::string cover_key() const { return (cover_kind == Kind::Video ? "v" : "i") + std::to_string(cover_id); }
};

enum class Access : uint8_t
{
    None,      // nothing can be listed
    Read,      // listing and reading (READ_MEDIA_*): no trashing or moving others' pictures
    All,       // all-files access: everything, with no prompt per change
};

//-----------------------------------------------------------------------------
// Access
//-----------------------------------------------------------------------------

// What the app may do now. Desktop: All whenever the root folder exists.
Access access();

// Opens the system's page where the person grants all-files access to this app
// (Android 11+), or asks for the storage permissions (before). Returns at once;
// look at access() again when the app comes back to the foreground. False when
// there is nothing to ask (desktop) or it could not be opened.
bool request_access();

//-----------------------------------------------------------------------------
// Reading
//-----------------------------------------------------------------------------

// Every folder that holds a photo or a video, the newest first.
std::vector<Album> albums(std::string* error = nullptr);

struct Query
{
    std::string folder;              // "" = every folder; "/" = the volume's top level
    bool        trashed = false;     // the trash instead (Android 11+; desktop's .dil-trash)
    bool        images  = true;
    bool        videos  = true;
    int64_t     since_generation = 0; // only what changed after this (Android 11+): see generation()
    int         limit  = 0;          // 0 = all
    int         offset = 0;
    bool        oldest_first = false;
};

// Newest first (by taken_ms) unless the query says otherwise.
std::vector<Item> items(const Query& q, std::string* error = nullptr);

// Every photo and video not trashed, as kind and id only: the cheap listing that
// tells which items went (a sync keeping its own copy of the library compares
// it, then asks items() with since_generation for what changed).
struct ItemId
{
    Kind    kind = Kind::Image;
    int64_t id   = 0;
};
std::vector<ItemId> ids(std::string* error = nullptr);

// Where a folder of the library is on disk, with a trailing "/" ("/" or "" is
// the volume's top level): Android's shared storage
// (/storage/emulated/0/DCIM/Camera/), a desktop's root folder. Writing there
// needs all-files access on Android 11+.
std::string folder_path(const std::string& folder);

// Files written into the library by the app itself, made known to it now
// (MediaScannerConnection.scanFile, waited for, up to a minute): they show up
// in items() and albums() with their own dates. True when every one was taken
// in. Desktop: nothing to do (the folder is the library).
bool scan(const std::vector<std::string>& paths, std::string* error = nullptr);

// One item, by kind and id; false when it is gone.
bool item(Kind kind, int64_t id, Item& out, std::string* error = nullptr);

// A number that grows every time anything in the library is added, changed or
// removed (MediaStore.getGeneration over every external volume, Android 11+).
// Cheap: a gallery polls it to know whether to look again. 0 when the
// platform cannot say -- then compare a fresh items() instead.
int64_t generation();

// Changes when the library was rebuilt and generations started over
// (MediaStore.getVersion); "" when the platform cannot say.
std::string version();

// The content:// URI another app is handed (Android); the file:// URL on a
// desktop.
std::string uri(Kind kind, int64_t id);

// Opens it in the app the system picks for it (a video player, an editor):
// ACTION_VIEW with read permission granted. Desktop: the shell's default app.
bool open_external(Kind kind, int64_t id);

// The system's share sheet with these photos and videos (ACTION_SEND or
// ACTION_SEND_MULTIPLE, their content:// URIs, read permission granted).
// False where there is no share sheet (a desktop) or nothing to share.
bool share(const std::vector<Item>& items, const std::string& title = std::string());

//-----------------------------------------------------------------------------
// Pictures
//-----------------------------------------------------------------------------

// The system's thumbnail, about `w` x `h` (the aspect kept), as straight RGBA.
bool thumbnail(Kind kind, int64_t id, int w, int h, std::vector<uint8_t>& rgba, int& out_w, int& out_h,
               std::string* error = nullptr);

// The picture itself, turned upright, no larger than `max_w` x `max_h` (0 on an
// axis: unbounded), as straight RGBA. A video gives a frame.
bool decode(Kind kind, int64_t id, int max_w, int max_h, std::vector<uint8_t>& rgba, int& out_w, int& out_h,
            std::string* error = nullptr);

// "dilthumb" and "dilmedia", as above. Once, from the UI thread (dil_main()).
void register_image_providers();

//-----------------------------------------------------------------------------
// Changing
//-----------------------------------------------------------------------------
//
// Each takes a batch and answers how many it changed; `*error` says why the
// first that failed did. Android: an app without all-files access can change
// only what it made itself.

// Into the system's trash (Android 11+: hidden, deleted for good by the system
// after 30 days) or back out of it.
int trash(const std::vector<Item>& items, bool trashed, std::string* error = nullptr);

// Deleted for good, now.
int remove(const std::vector<Item>& items, std::string* error = nullptr);

// Into another folder (an album; made if it is not there yet), keeping their
// names -- the system adds " (1)" when the name is taken. `folder` is relative
// to the volume, like Item::folder; a trailing "/" is optional. The new ids
// may differ from the old on a desktop (they hash the path); Android keeps
// them.
int move(const std::vector<Item>& items, const std::string& folder, std::string* error = nullptr);

// The folder a new album goes in: "Pictures/<name>/", the name cleaned of
// what a folder name cannot hold. "" for a name with nothing usable in it.
std::string album_folder_for(const std::string& name);

//-----------------------------------------------------------------------------
// Desktop
//-----------------------------------------------------------------------------

// The folder the desktop library is read from. Default: $DIL_MEDIA_ROOT, else
// the user's Pictures folder. No effect on Android.
void        set_desktop_root(const std::string& path);
std::string desktop_root();

// The content URIs a dil::work Request's `content_uris` watches for new or
// changed media (Android): images and videos on every external volume.
std::vector<std::string> watch_uris();

} // namespace media
} // namespace dil
