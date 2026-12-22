// Compiles each Metal Shading Language file named on the command
// line with the system's own MSL compiler (MTLDevice newLibraryWithSource:, what
// the Metal backend does at start), as tools/macos/msl-cases.sh's validator
// when the offline toolchain (`xcrun metal`) is not installed. A development
// tool only. Prints the compiler's message and exits 1 on the first refusal.
//
//   clang -fobjc-arc -framework Metal -framework Foundation msl-compile.m -o msl-compile
//   msl-compile [-entry <name>] <file.metal>...
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

int main(int argc, const char** argv)
{
    @autoreleasepool
    {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev)
        {
            fprintf(stderr, "msl-compile: no Metal device\n");
            return 2;
        }
        MTLCompileOptions* opt = [MTLCompileOptions new];
        opt.languageVersion    = MTLLanguageVersion2_1;
        NSString* entry        = nil;
        for (int i = 1; i < argc; ++i)
        {
            if (strcmp(argv[i], "-entry") == 0 && i + 1 < argc)
            {
                entry = [NSString stringWithUTF8String:argv[++i]];
                continue;
            }
            NSError*  err = nil;
            NSString* src = [NSString stringWithContentsOfFile:[NSString stringWithUTF8String:argv[i]]
                                                      encoding:NSUTF8StringEncoding
                                                         error:&err];
            if (!src)
            {
                fprintf(stderr, "%s: cannot read\n", argv[i]);
                return 1;
            }
            id<MTLLibrary> lib = [dev newLibraryWithSource:src options:opt error:&err];
            if (!lib)
            {
                fprintf(stderr, "%s: %s\n", argv[i], err.localizedDescription.UTF8String);
                return 1;
            }
            if (entry && ![lib newFunctionWithName:entry])
            {
                fprintf(stderr, "%s: no function %s\n", argv[i], entry.UTF8String);
                return 1;
            }
        }
    }
    return 0;
}
