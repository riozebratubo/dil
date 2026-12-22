// libX11 and friends, through dlopen -- in a header of their own: Xlib's macros (None, Bool, Status,
// KeyPress, Always ...) must not reach the rest of DIL, so only dil_desktop_x11.cpp includes this.
#pragma once

#include "dil/support/dil_dl.h"

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib-xcb.h>
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/extensions/XInput2.h>

namespace dil {
namespace dl {

#define DIL_FNS_X11(F, O)                                                                     \
    F(XOpenDisplay) F(XCloseDisplay) F(XConnectionNumber) F(XPending) F(XNextEvent)          \
    F(XFlush) F(XSync) F(XCreateWindow) F(XDestroyWindow) F(XMapWindow) F(XUnmapWindow)       \
    F(XMoveWindow)                                                                            \
    F(XInternAtom) F(XChangeProperty) F(XSetWMProtocols) F(XSetWMNormalHints)                \
    F(XAllocSizeHints) F(XFree) F(XSendEvent) F(XCreateColormap) F(XFreeColormap)            \
    F(XGetVisualInfo) F(XResourceManagerString) F(XDisplayWidthMM) F(XDisplayWidth)          \
    F(XAllocClassHint) F(XSetClassHint) F(XMoveResizeWindow) F(XResizeWindow)                \
    F(XIconifyWindow) F(XGetWindowProperty) F(XSetErrorHandler) F(XQueryExtension)           \
    F(XSelectInput) F(XStoreName) F(XDefaultScreen) F(XRootWindow) F(XDefaultVisual)         \
    F(XDefaultDepth) F(XGetGeometry) F(XTranslateCoordinates) F(XGetEventData)               \
    F(XFreeEventData) F(XkbSetDetectableAutoRepeat) F(XSetTransientForHint)                  \
    F(XRaiseWindow) F(XSetInputFocus) F(XGetInputFocus) F(XLookupKeysym)                     \
    F(XrmInitialize) F(XrmGetResource) F(XrmDestroyDatabase)         \
    F(XrmGetStringDatabase) F(XWarpPointer) F(XGrabPointer) F(XUngrabPointer)                \
    F(XSetWindowBackgroundPixmap) F(XMapRaised) F(XKeysymToKeycode)                          \
    F(XSetSelectionOwner) F(XGetSelectionOwner) F(XConvertSelection) F(XDeleteProperty)                          \
    F(XGetAtomName) F(XQueryPointer) F(XGrabKeyboard) F(XUngrabKeyboard)                      \
    F(XCreateFontCursor) F(XDefineCursor) F(XCreateBitmapFromData) F(XCreatePixmapCursor)    \
    F(XFreePixmap)                                                                            \
    F(XMaxRequestSize) F(XExtendedMaxRequestSize)                                             \
    O(XSetLocaleModifiers) O(XSupportsLocale)
DIL_DL_LIBRARY(X11, DIL_FNS_X11, "libX11.so.6")

#define DIL_FNS_X11_XCB(F, O) F(XGetXCBConnection)
DIL_DL_LIBRARY(X11Xcb, DIL_FNS_X11_XCB, "libX11-xcb.so.1")

#define DIL_FNS_XI(F, O) F(XISelectEvents) F(XIQueryVersion) F(XIQueryDevice) F(XIFreeDeviceInfo)
DIL_DL_LIBRARY(Xi, DIL_FNS_XI, "libXi.so.6")

} // namespace dl
} // namespace dil
