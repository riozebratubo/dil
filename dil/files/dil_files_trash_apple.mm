// dil::files' trash on the Mac (D92 stage 4): the Finder's, through NSFileManager's
// trashItemAtURL:resultingItemURL:error:, which names where the item went (the
// volume's own .Trashes for one on another disk), so it can be moved back.
//
// rdil: rdil-sys's macos/files.rs.

#import <Foundation/Foundation.h>

#include <string>

namespace dil {
namespace files {

bool trash_apple(const std::string& path, std::string& went, std::string& err)
{
    @autoreleasepool
    {
        NSURL*   url    = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()] ?: @""];
        NSURL*   result = nil;
        NSError* error  = nil;
        if (![NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:&result error:&error])
        {
            NSString* why = error.localizedDescription;
            err = why.length ? std::string(why.UTF8String) : std::string("the file could not be put in the Trash");
            return false;
        }
        went = result.path ? std::string(result.path.UTF8String) : std::string();
        return true;
    }
}

} // namespace files
} // namespace dil
