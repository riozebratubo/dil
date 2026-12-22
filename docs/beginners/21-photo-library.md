# 21. The photo library: dil::media

**Module:** `dil/media` — the device's photos and videos: albums, items,
thumbnails, sharing, trash, moving. **Switch it on:** `MEDIA_LIBRARY` in
`dil_app()`.

A gallery, a backup tool or a photo picker of your own needs the phone's
photo library. On Android that is MediaStore; on a computer, `dil::media`
works over a folder of pictures (your Pictures folder, or one you choose),
so you can build and test a gallery without a phone.

## Before you start

```cmake
dil_app(... MEDIA_LIBRARY)
```

and in `AndroidManifest.xml`, the permission to read pictures:

```xml
<uses-permission android:name="android.permission.READ_MEDIA_IMAGES" />
<uses-permission android:name="android.permission.READ_MEDIA_VIDEO" />
<uses-permission android:name="android.permission.READ_EXTERNAL_STORAGE" android:maxSdkVersion="32" />
```

## Step 1 — Ask for access

```cpp
#include "dil/media/dil_media.h"

void make_sure_we_can_read()
{
    if (dil::media::access() != dil::media::Access::All)
        dil::media::request_access();      // the system's question; check again when the app comes back
}
```

## Step 2 — Albums and pictures

An **album** is a folder (`"DCIM/Camera/"`, `"Pictures/Screenshots/"`):

```cpp
for (const dil::media::Album& a : dil::media::albums())          // newest first
    printf("%s: %d items\n", a.name.c_str(), (int)a.count);

dil::media::Query q;
q.folder = "DCIM/Camera/";                                        // "" for everything
std::vector<dil::media::Item> items = dil::media::items(q);       // newest first
```

Every call **waits** for the answer, so call them from a thread of your own
(see [Talking to C++](06-talking-to-cpp.md#4-work-on-another-thread-dilpost))
and post the results to the screen.

## Step 3 — Show them

Call `dil::media::register_image_providers()` once, from `dil_main()`. Then
a screen shows a thumbnail or a full picture by the item's `key()`
(`"i123"` for an image, `"v45"` for a video):

```dil
Thumb : Item {
    property string key: ""
    width: 120; height: 120

    Image {
        anchors.fill: parent
        source: "image://dilthumb/" + key           // the system's cached thumbnail
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        sourceSize.width: 120 * Screen.devicePixelRatio
    }
}
```

`image://dilmedia/<key>` is the picture itself, decoded at the size asked
for. Both are loaded on a worker thread, so scrolling stays smooth.

## Step 4 — Share, trash, move

```cpp
dil::media::share({ items[0], items[1] }, "Share");                    // the share sheet
dil::media::trash({ items[0] }, true);                                  // the system trash (30 days)
dil::media::move({ items[1] }, dil::media::album_folder_for("Trip"));   // into "Pictures/Trip/"
```

## Noticing changes cheaply

`dil::media::generation()` is a number that grows whenever anything in the
library changes. Remember the last one you saw; when it moved, ask only for
what is new with `Query::since_generation`. `dil::media::ids()` lists every
item's id (nothing else), to find what was deleted.

## On a computer

The same calls run over a folder: `dil::media::set_desktop_root(path)`, or the
`DIL_MEDIA_ROOT` environment variable, or else your Pictures folder. Each
subfolder is an album. That is enough to develop and test a gallery in the
preview.

## Going further

- [The photo library reference](../../dil/README.md#the-photo-library-dilmedia)
- [Keep-alive](20-keep-alive.md), for a backup that runs on with the app closed

## Next

[22. More than one window](22-windows.md)
