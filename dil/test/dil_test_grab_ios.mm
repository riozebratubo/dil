// The offscreen OpenGL ES 3 context the picture checks draw in on iOS (dil_test_grab.cpp).
#import <OpenGLES/EAGL.h>

extern "C" bool dil_test_ios_make_eagl()
{
    static EAGLContext* ctx = nil;
    if (!ctx)
        ctx = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
    return ctx && [EAGLContext setCurrentContext:ctx];
}
