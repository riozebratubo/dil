// The clipboard beyond text on the Mac and on iOS -- the
// platform half of dil/runtime/dil_clipboard_rich.h, over NSPasteboard and
// UIPasteboard.
//
// A picture is read as PNG (or TIFF re-encoded to PNG on the Mac, which is
// what screenshots put) and written as the file's own bytes under its type.
// Files are file URLs; on iOS they are only those another app put as files.
// iOS 16 and later may ask the person "allow paste?" on the reads, as they
// do for Clipboard.text; has_image() asks without reading.

#include "dil/runtime/dil_clipboard_rich.h"

#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace clip {
namespace {

void bytes_of(NSData* d, std::vector<uint8_t>& out)
{
    out.assign((const uint8_t*)d.bytes, (const uint8_t*)d.bytes + d.length);
}

NSString* type_of(const std::vector<uint8_t>& file)
{
    if (file.size() > 8 && file[0] == 0x89 && file[1] == 'P')
        return UTTypePNG.identifier;
    if (file.size() > 3 && file[0] == 0xFF && file[1] == 0xD8)
        return UTTypeJPEG.identifier;
    return UTTypeGIF.identifier;
}

} // namespace

#if TARGET_OS_IPHONE

bool has_image() { return UIPasteboard.generalPasteboard.hasImages; }

bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int&, int&)
{
    UIPasteboard* pb = UIPasteboard.generalPasteboard;
    for (NSString* t in @[ UTTypePNG.identifier, UTTypeJPEG.identifier, UTTypeGIF.identifier ])
        if (NSData* d = [pb dataForPasteboardType:t])
        {
            bytes_of(d, bytes);
            rgba = false;
            return !bytes.empty();
        }
    if (UIImage* img = pb.image)
        if (NSData* d = UIImagePNGRepresentation(img))
        {
            bytes_of(d, bytes);
            rgba = false;
            return !bytes.empty();
        }
    return false;
}

bool write_image(const std::string&, const std::vector<uint8_t>& file, const std::vector<uint8_t>&, int, int)
{
    NSData* d = [NSData dataWithBytes:file.data() length:file.size()];
    [UIPasteboard.generalPasteboard setData:d forPasteboardType:type_of(file)];
    return true;
}

bool read_files(std::vector<std::string>& paths)
{
    for (NSURL* u in UIPasteboard.generalPasteboard.URLs)
        if (u.isFileURL)
            paths.push_back(std::string(u.path.fileSystemRepresentation));
    return true;
}

bool write_files(const std::vector<std::string>& paths)
{
    NSMutableArray<NSURL*>* urls = [NSMutableArray array];
    for (const std::string& p : paths)
        [urls addObject:[NSURL fileURLWithPath:[NSString stringWithUTF8String:p.c_str()]]];
    UIPasteboard.generalPasteboard.URLs = urls;
    return urls.count > 0;
}

#else

bool has_image()
{
    return [NSPasteboard.generalPasteboard canReadObjectForClasses:@[ NSImage.class ] options:nil];
}

bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int&, int&)
{
    NSPasteboard* pb = NSPasteboard.generalPasteboard;
    if (NSData* d = [pb dataForType:NSPasteboardTypePNG])
    {
        bytes_of(d, bytes);
        rgba = false;
        return !bytes.empty();
    }
    // TIFF (screenshots, Preview) or anything else NSImage reads: re-encoded as PNG.
    NSArray* imgs = [pb readObjectsForClasses:@[ NSImage.class ] options:nil];
    NSImage* img  = imgs.firstObject;
    if (!img)
        return false;
    NSData* tiff = img.TIFFRepresentation;
    NSBitmapImageRep* rep = tiff ? [NSBitmapImageRep imageRepWithData:tiff] : nil;
    NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    if (!png)
        return false;
    bytes_of(png, bytes);
    rgba = false;
    return true;
}

bool write_image(const std::string&, const std::vector<uint8_t>& file, const std::vector<uint8_t>&, int, int)
{
    NSPasteboard* pb = NSPasteboard.generalPasteboard;
    [pb clearContents];
    NSData* d = [NSData dataWithBytes:file.data() length:file.size()];
    NSImage* img = [[NSImage alloc] initWithData:d];
    // The image object (TIFF for older readers) and, for a PNG, the PNG itself.
    BOOL ok = img ? [pb writeObjects:@[ img ]] : NO;
    if (file.size() > 8 && file[0] == 0x89 && file[1] == 'P')
        ok = [pb setData:d forType:NSPasteboardTypePNG] || ok;
    return ok;
}

bool read_files(std::vector<std::string>& paths)
{
    NSArray<NSURL*>* urls = [NSPasteboard.generalPasteboard readObjectsForClasses:@[ NSURL.class ]
                                                                         options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
    for (NSURL* u in urls)
        paths.push_back(std::string(u.path.fileSystemRepresentation));
    return true;
}

bool write_files(const std::vector<std::string>& paths)
{
    NSMutableArray<NSURL*>* urls = [NSMutableArray array];
    for (const std::string& p : paths)
        [urls addObject:[NSURL fileURLWithPath:[NSString stringWithUTF8String:p.c_str()]]];
    NSPasteboard* pb = NSPasteboard.generalPasteboard;
    [pb clearContents];
    return urls.count > 0 && [pb writeObjects:urls];
}

#endif

//-----------------------------------------------------------------------------
// HTML and any MIME type
//-----------------------------------------------------------------------------
//
// A pasteboard names its types by UTI; UTType turns a MIME type into one (a type
// the system does not know becomes a dynamic UTI that round-trips) and back,
// which `formats` reports. HTML is public.html; text/plain is the pasteboard's
// string.

namespace {

NSString* uti_of(const std::string& mime)
{
    if (mime == "text/html")
        return UTTypeHTML.identifier;
    if (mime == "text/plain")
        return UTTypeUTF8PlainText.identifier;
    UTType* t = [UTType typeWithMIMEType:[NSString stringWithUTF8String:mime.c_str()]];
    return t ? t.identifier : nil;
}

std::string mime_of(NSString* uti)
{
    UTType* t = [UTType typeWithIdentifier:uti];
    NSString* m = t.preferredMIMEType;
    return m ? std::string(m.UTF8String) : std::string();
}

NSData* data_of(const std::string& s)
{
    return [NSData dataWithBytes:s.data() length:s.size()];
}

} // namespace

#if TARGET_OS_IPHONE

bool read_html(std::string& out)
{
    NSData* d = [UIPasteboard.generalPasteboard dataForPasteboardType:UTTypeHTML.identifier];
    if (!d)
        return false;
    out.assign((const char*)d.bytes, d.length);
    return true;
}

bool write_html(const std::string& html, const std::string& plain)
{
    UIPasteboard.generalPasteboard.items = @[ @{
        UTTypeHTML.identifier : data_of(html),
        UTTypeUTF8PlainText.identifier : [NSString stringWithUTF8String:(plain.empty() ? html : plain).c_str()]
    } ];
    return true;
}

void formats(std::vector<std::string>& out)
{
    for (NSString* uti in UIPasteboard.generalPasteboard.pasteboardTypes)
    {
        const std::string m = mime_of(uti);
        bool have = m.empty();
        for (const std::string& x : out)
            have = have || x == m;
        if (!have)
            out.push_back(m);
    }
}

bool read_data(const std::string& mime, std::string& out)
{
    if (mime == "text/plain")
    {
        NSString* s = UIPasteboard.generalPasteboard.string;
        if (!s)
            return false;
        out = s.UTF8String;
        return true;
    }
    NSString* uti = uti_of(mime);
    NSData* d = uti ? [UIPasteboard.generalPasteboard dataForPasteboardType:uti] : nil;
    if (!d)
        return false;
    out.assign((const char*)d.bytes, d.length);
    return true;
}

bool write_data(const std::string& mime, const std::string& bytes)
{
    if (mime == "text/plain")
    {
        UIPasteboard.generalPasteboard.string = [NSString stringWithUTF8String:bytes.c_str()];
        return true;
    }
    NSString* uti = uti_of(mime);
    if (!uti)
        return false;
    UIPasteboard.generalPasteboard.items = @[ @{ uti : data_of(bytes) } ];
    return true;
}

#else

bool read_html(std::string& out)
{
    NSData* d = [NSPasteboard.generalPasteboard dataForType:NSPasteboardTypeHTML];
    if (!d)
        return false;
    out.assign((const char*)d.bytes, d.length);
    return true;
}

bool write_html(const std::string& html, const std::string& plain)
{
    NSPasteboard* pb = NSPasteboard.generalPasteboard;
    [pb clearContents];
    const BOOL ok = [pb setData:data_of(html) forType:NSPasteboardTypeHTML];
    [pb setString:[NSString stringWithUTF8String:(plain.empty() ? html : plain).c_str()] forType:NSPasteboardTypeString];
    return ok;
}

void formats(std::vector<std::string>& out)
{
    for (NSString* uti in NSPasteboard.generalPasteboard.types)
    {
        const std::string m = mime_of(uti);
        bool have = m.empty();
        for (const std::string& x : out)
            have = have || x == m;
        if (!have)
            out.push_back(m);
    }
}

bool read_data(const std::string& mime, std::string& out)
{
    if (mime == "text/plain")
    {
        NSString* s = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
        if (!s)
            return false;
        out = s.UTF8String;
        return true;
    }
    NSString* uti = uti_of(mime);
    NSData* d = uti ? [NSPasteboard.generalPasteboard dataForType:uti] : nil;
    if (!d)
        return false;
    out.assign((const char*)d.bytes, d.length);
    return true;
}

bool write_data(const std::string& mime, const std::string& bytes)
{
    NSPasteboard* pb = NSPasteboard.generalPasteboard;
    [pb clearContents];
    if (mime == "text/plain")
        return [pb setString:[NSString stringWithUTF8String:bytes.c_str()] forType:NSPasteboardTypeString];
    NSString* uti = uti_of(mime);
    return uti && [pb setData:data_of(bytes) forType:uti];
}

#endif

} // namespace clip
} // namespace platform
} // namespace dil
