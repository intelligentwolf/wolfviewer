/**
 * @file llwindowmacosx-objc.mm
 * @brief Definition of functions shared between llwindowmacosx.cpp
 * and llwindowmacosx-objc.mm.
 *
 * $LicenseInfo:firstyear=2006&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include <AppKit/AppKit.h>
#include <Cocoa/Cocoa.h>
#include <algorithm>
#include <cmath>
#include <errno.h>
#include "llopenglview-objc.h"
#include "llwindowmacosx-objc.h"
#include "llappdelegate-objc.h"

extern bool gHiDPISupport;

/*
 * These functions are broken out into a separate file because the
 * objective-C typedef for 'BOOL' conflicts with the one in
 * llcommon/stdtypes.h.  This makes it impossible to use the standard
 * linden headers with any objective-C++ source.
 */

int createNSApp(int argc, const char *argv[])
{
    return NSApplicationMain(argc, argv);
}

void setupCocoa()
{
    static bool inited = false;

    if(!inited)
    {
        @autoreleasepool {
            // The following prevents the Cocoa command line parser from trying to open 'unknown' arguements as documents.
            // ie. running './secondlife -set Language fr' would cause a pop-up saying can't open document 'fr'
            // when init'ing the Cocoa App window.
            [[NSUserDefaults standardUserDefaults] setObject:@"NO" forKey:@"NSTreatUnknownArgumentsAsOpen"];
        }

        inited = true;
    }
}

bool copyToPBoard(const unsigned short *str, unsigned int len)
{
    @autoreleasepool {
        NSPasteboard *pboard = [NSPasteboard generalPasteboard];
        [pboard clearContents];

        NSArray *contentsToPaste = [[[NSArray alloc] initWithObjects:[NSString stringWithCharacters:str length:len], nil] autorelease];
        return [pboard writeObjects:contentsToPaste];
    }
}

bool pasteBoardAvailable()
{
    NSArray *classArray = [NSArray arrayWithObject:[NSString class]];
    return [[NSPasteboard generalPasteboard] canReadObjectForClasses:classArray options:[NSDictionary dictionary]];
}

unsigned short *copyFromPBoard()
{
    @autoreleasepool {
        NSPasteboard *pboard = [NSPasteboard generalPasteboard];
        NSArray *classArray = [NSArray arrayWithObject:[NSString class]];
        NSString *str = NULL;
        BOOL ok = [pboard canReadObjectForClasses:classArray options:[NSDictionary dictionary]];
        if (ok)
        {
            NSArray *objToPaste = [pboard readObjectsForClasses:classArray options:[NSDictionary dictionary]];
            str = [objToPaste objectAtIndex:0];
        }
        NSUInteger str_len = [str length];
        unichar* temp = (unichar*)calloc(str_len+1, sizeof(unichar));
        [str getCharacters:temp range:NSMakeRange(0, str_len)];
        return temp;
    }
}

CursorRef createImageCursor(const char *fullpath, int hotspotX, int hotspotY)
{
    NSCursor *cursor = nil;
    @autoreleasepool {
        // extra retain on the NSCursor since we want it to live for the lifetime of the app.
        cursor =
        [[[NSCursor alloc]
          initWithImage:
              [[[NSImage alloc] initWithContentsOfFile:
                    [NSString stringWithUTF8String:fullpath]
               ] autorelease]
          hotSpot:NSMakePoint(hotspotX, hotspotY)
         ] retain];
    }

    return (CursorRef)cursor;
}

void setArrowCursor()
{
    NSCursor *cursor = [NSCursor arrowCursor];
    [NSCursor unhide];
    [cursor set];
}

void setIBeamCursor()
{
    NSCursor *cursor = [NSCursor IBeamCursor];
    [cursor set];
}

void setPointingHandCursor()
{
    NSCursor *cursor = [NSCursor pointingHandCursor];
    [cursor set];
}

void setCopyCursor()
{
    NSCursor *cursor = [NSCursor dragCopyCursor];
    [cursor set];
}

void setCrossCursor()
{
    NSCursor *cursor = [NSCursor crosshairCursor];
    [cursor set];
}

void setNotAllowedCursor()
{
    NSCursor *cursor = [NSCursor operationNotAllowedCursor];
    [cursor set];
}

void hideNSCursor()
{
    [NSCursor hide];
}

void showNSCursor()
{
    [NSCursor unhide];
}

#if LL_DARWIN
// For CGCursorIsVisible no replacement in modern API
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

bool isCGCursorVisible()
{
    return CGCursorIsVisible();
}

#if LL_DARWIN
#pragma clang diagnostic pop
#endif

void hideNSCursorTillMove(bool hide)
{
    [NSCursor setHiddenUntilMouseMoves:hide];
}

// This is currently unused, since we want all our cursors to persist for the life of the app, but I've included it for completeness.
OSErr releaseImageCursor(CursorRef ref)
{
    if( ref != NULL )
    {
        @autoreleasepool {
            NSCursor *cursor = (NSCursor*)ref;
            [cursor autorelease];
        }
    }
    else
    {
        return paramErr;
    }

    return noErr;
}

OSErr setImageCursor(CursorRef ref)
{
    if( ref != NULL )
    {
        @autoreleasepool {
            NSCursor *cursor = (NSCursor*)ref;
            [cursor set];
        }
    }
    else
    {
        return paramErr;
    }

    return noErr;
}

// Now for some unholy juggling between generic pointers and casting them to Obj-C objects!
// Note: things can get a bit hairy from here.  This is not for the faint of heart.

NSWindowRef createNSWindow(int x, int y, int width, int height)
{
    LLNSWindow *window = [[LLNSWindow alloc]initWithContentRect:NSMakeRect(x, y, width, height)
                                                      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
                                                        backing:NSBackingStoreBuffered defer:NO];
    [window makeKeyAndOrderFront:nil];
    [window setAcceptsMouseMovedEvents:TRUE];
    [window setRestorable:FALSE]; // Viewer manages state from own settings
    return window;
}

GLViewRef createOpenGLView(NSWindowRef window, unsigned int samples, bool vsync, bool with_gl)
{
    LLNSWindow *win = (LLNSWindow*)window;
    NSRect initialFrame = [[win contentView] bounds];
    if (NSIsEmptyRect(initialFrame))
    {
        initialFrame = [win contentLayoutRect];
    }
    LLOpenGLView *glview = [[LLOpenGLView alloc]initWithFrame:initialFrame withSamples:samples andVsync:vsync withGL:(with_gl ? YES : NO)];
    [glview setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [win setContentView:glview];
    return glview;
}

void glSwapBuffers(void* context)
{
    [(NSOpenGLContext*)context flushBuffer];
}

CGLContextObj getCGLContextObj(GLViewRef view)
{
    return [(LLOpenGLView *)view getCGLContextObj];
}

CGLPixelFormatObj* getCGLPixelFormatObj(NSWindowRef window)
{
    LLOpenGLView *glview = [(LLNSWindow*)window contentView];
    return [glview getCGLPixelFormatObj];
}

unsigned long getVramSize(GLViewRef view)
{
    return [(LLOpenGLView *)view getVramSize];
}

float wolfEffectiveBackingScaleForWindow(NSWindowRef window)
{
    if (!gHiDPISupport)
    {
        return 1.0f;
    }
    CGFloat scale = window ? [(LLNSWindow*)window backingScaleFactor] : 0.0;
    if (scale <= 0.0)
    {
        NSScreen* screen = window ? [(LLNSWindow*)window screen] : nil;
        if (!screen)
        {
            screen = [NSScreen mainScreen];
        }
        scale = screen ? [screen backingScaleFactor] : 1.0;
    }
    return (scale > 0.0) ? static_cast<float>(scale) : 1.0f;
}

float getDeviceUnitSize(GLViewRef view)
{
    NSWindow* win = view ? [(LLOpenGLView*)view window] : nil;
    return wolfEffectiveBackingScaleForWindow((__bridge NSWindowRef)win);
}

CGRect getContentViewRect(NSWindowRef window)
{
    return [[(LLNSWindow*)window contentView] bounds];
}

CGRect getBackingViewRect(NSWindowRef window, GLViewRef view)
{
    (void)view;
    NSRect bounds = [[(LLNSWindow*)window contentView] bounds];
    const CGFloat scale = static_cast<CGFloat>(wolfEffectiveBackingScaleForWindow(window));
    const CGFloat bw = static_cast<CGFloat>(std::max<long>(1L, std::lround(bounds.size.width * scale)));
    const CGFloat bh = static_cast<CGFloat>(std::max<long>(1L, std::lround(bounds.size.height * scale)));
    return CGRectMake(bounds.origin.x * scale, bounds.origin.y * scale, bw, bh);
}

void getWindowSize(NSWindowRef window, float* size)
{
    NSRect frame = [(LLNSWindow*)window frame];
    size[0] = frame.origin.x;
    size[1] = frame.origin.y;
    size[2] = frame.size.width;
    size[3] = frame.size.height;
}

void setWindowSize(NSWindowRef window, int width, int height)
{
    NSRect frame = [(LLNSWindow*)window frame];
    frame.size.width = width;
    frame.size.height = height;
    [(LLNSWindow*)window setFrame:frame display:TRUE];
}

void clampWindowToVisibleScreen(NSWindowRef window)
{
    LLNSWindow* w = (LLNSWindow*)window;
    if (!w || w.wolfSpanning || ([w styleMask] & NSWindowStyleMaskFullScreen))
    {
        return;
    }
    NSScreen* screen = [w screen] ? [w screen] : [NSScreen mainScreen];
    if (!screen)
    {
        return;
    }
    NSRect vis = [screen visibleFrame];
    if (NSIsEmptyRect(vis))
    {
        return;
    }
    NSRect frame = [w frame];
    frame.size.width = std::min(frame.size.width, vis.size.width);
    frame.size.height = std::min(frame.size.height, vis.size.height);
    const CGFloat max_x = vis.origin.x + vis.size.width - frame.size.width;
    const CGFloat max_y = vis.origin.y + vis.size.height - frame.size.height;
    if (frame.origin.x < vis.origin.x) frame.origin.x = vis.origin.x;
    if (frame.origin.x > max_x) frame.origin.x = max_x;
    if (frame.origin.y < vis.origin.y) frame.origin.y = vis.origin.y;
    if (frame.origin.y > max_y) frame.origin.y = max_y;
    if (!NSEqualRects(frame, [w frame]))
    {
        [w setFrame:frame display:YES];
    }
}

void setWindowContentSizeBacking(NSWindowRef window, int backing_width, int backing_height)
{
    LLNSWindow* w = (LLNSWindow*)window;
    if (!w || w.wolfSpanning || ([w styleMask] & NSWindowStyleMaskFullScreen))
    {
        return;
    }
    const CGFloat scale = static_cast<CGFloat>(wolfEffectiveBackingScaleForWindow(window));
    const CGFloat w_pts = std::max<CGFloat>(100.0, static_cast<CGFloat>(backing_width) / scale);
    const CGFloat h_pts = std::max<CGFloat>(100.0, static_cast<CGFloat>(backing_height) / scale);
    NSRect newFrame = [w frameRectForContentRect:NSMakeRect(0.0, 0.0, w_pts, h_pts)];
    NSRect oldFrame = [w frame];
    newFrame.origin.x = oldFrame.origin.x;
    newFrame.origin.y = NSMaxY(oldFrame) - newFrame.size.height;
    [w setFrame:newFrame display:YES];
    clampWindowToVisibleScreen(window);
}

bool isWindowMaximized(NSWindowRef window)
{
    LLNSWindow* w = (LLNSWindow*)window;
    if (!w)
    {
        return false;
    }
    if ([w styleMask] & NSWindowStyleMaskFullScreen)
    {
        return true;
    }
    NSScreen* screen = [w screen] ? [w screen] : [NSScreen mainScreen];
    if (!screen)
    {
        return false;
    }
    NSRect vis = [screen visibleFrame];
    if (NSIsEmptyRect(vis))
    {
        return false;
    }
    NSRect frame = [w frame];
    return std::fabs(frame.size.width - vis.size.width) <= 2.0 &&
           std::fabs(frame.size.height - vis.size.height) <= 2.0;
}

bool maximizeWindow(NSWindowRef window)
{
    LLNSWindow* w = (LLNSWindow*)window;
    if (!w || w.wolfSpanning)
    {
        return false;
    }
    if (isWindowMaximized(window))
    {
        return true;
    }
    NSScreen* screen = [w screen] ? [w screen] : [NSScreen mainScreen];
    if (!screen)
    {
        return false;
    }
    NSRect vis = [screen visibleFrame];
    if (NSIsEmptyRect(vis))
    {
        return false;
    }
    w.wolfSavedPreZoomFrame = [w frame];
    w.wolfHasSavedPreZoomFrame = YES;
    [w setFrame:vis display:YES];
    return isWindowMaximized(window);
}

void unmaximizeWindow(NSWindowRef window)
{
    LLNSWindow* w = (LLNSWindow*)window;
    if (!w || ([w styleMask] & NSWindowStyleMaskFullScreen))
    {
        return;
    }
    if (w.wolfHasSavedPreZoomFrame && !NSIsEmptyRect(w.wolfSavedPreZoomFrame))
    {
        [w setFrame:w.wolfSavedPreZoomFrame display:YES];
        clampWindowToVisibleScreen(window);
    }
}

// <WolfViewer 2026-10-10> Spread across all screens (see llwindow.h spanAllScreens). One
// borderless window over the union of every NSScreen frame (all in the same global coordinates),
// the Dock and menu bar hidden while it is there. macOS draws a window on one display only while
// "Displays have separate Spaces" is on ([NSScreen screensHaveSeparateSpaces]), so then it says so
// instead. The window's resize notification (llopenglview-objc.mm windowResized) resizes the viewer.
static NSRect sSpanSavedFrame;
static NSWindowStyleMask sSpanSavedStyle = 0;
static bool sSpanSaved = false;

bool spanWindowAllScreens(NSWindowRef window, bool span, std::string& message)
{
    LLNSWindow* w = (LLNSWindow*)window;
    if (!w)
    {
        message = "The viewer window is not open yet.";
        return false;
    }
    if (span)
    {
        if ([w styleMask] & NSWindowStyleMaskFullScreen)
        {
            message = "Leave macOS full screen first; the viewer then spreads its window over every screen.";
            return false;
        }
        NSArray<NSScreen*>* screens = [NSScreen screens];
        if ([screens count] > 1 && [NSScreen screensHaveSeparateSpaces])
        {
            message = "macOS keeps each window on one screen while \"Displays have separate Spaces\" is on. "
                      "Turn it off in System Settings > Desktop & Dock > Mission Control, log out and back in, then try again.";
            return false;
        }
        NSRect all = NSZeroRect;
        for (NSScreen* s in screens)
        {
            all = NSIsEmptyRect(all) ? [s frame] : NSUnionRect(all, [s frame]);
        }
        if (NSIsEmptyRect(all))
        {
            message = "macOS did not report the screen layout.";
            return false;
        }
        sSpanSavedFrame = [w frame];
        sSpanSavedStyle = [w styleMask];
        sSpanSaved = true;
        w.wolfSpanning = YES;
        [w setStyleMask:NSWindowStyleMaskBorderless];
        [NSApp setPresentationOptions:NSApplicationPresentationAutoHideDock | NSApplicationPresentationAutoHideMenuBar];
        [w setFrame:all display:YES];
        [w makeKeyAndOrderFront:nil];
        [w makeFirstResponder:[w contentView]];
    }
    else
    {
        w.wolfSpanning = NO;
        [NSApp setPresentationOptions:NSApplicationPresentationDefault];
        if (sSpanSaved)
        {
            [w setStyleMask:sSpanSavedStyle];
            [w setFrame:sSpanSavedFrame display:YES];
            sSpanSaved = false;
        }
        [w makeKeyAndOrderFront:nil];
        [w makeFirstResponder:[w contentView]];
    }
    return true;
}
// </WolfViewer>

void setWindowPos(NSWindowRef window, float* pos)
{
    NSPoint point;
    point.x = pos[0];
    point.y = pos[1];
    [(LLNSWindow*)window setFrameOrigin:point];
}

void getCursorPos(NSWindowRef window, float* pos)
{
    LLNSWindow* w = (LLNSWindow*)window;
    NSPoint mLoc = [w mouseLocationOutsideOfEventStream];
    NSView* cv = [w contentView];
    NSPoint local = cv ? [cv convertPoint:mLoc fromView:nil] : mLoc;
    pos[0] = local.x;
    pos[1] = local.y;
}

void makeWindowOrderFront(NSWindowRef window)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
    [(LLNSWindow*)window makeKeyAndOrderFront:nil];
}

void convertScreenToWindow(NSWindowRef window, float *coord)
{
    NSRect point = NSMakeRect(coord[0], coord[1], 0,0);
    point = [(LLNSWindow*)window convertRectFromScreen:point];
    coord[0] = point.origin.x;
    coord[1] = point.origin.y;
}

void convertRectToScreen(NSWindowRef window, float *coord)
{
    NSRect rect = NSMakeRect(coord[0], coord[1], coord[2], coord[3]);;
    rect = [(LLNSWindow*)window convertRectToScreen:rect];

    coord[0] = rect.origin.x;
    coord[1] = rect.origin.y;
    coord[2] = rect.size.width;
    coord[3] = rect.size.height;
}

void convertRectFromScreen(NSWindowRef window, float *coord)
{
    NSRect point = NSMakeRect(coord[0], coord[1], coord[2], coord[3]);
    point = [(LLNSWindow*)window convertRectFromScreen:point];

    coord[0] = point.origin.x;
    coord[1] = point.origin.y;
    coord[2] = point.size.width;
    coord[3] = point.size.height;
}

void convertWindowToScreen(NSWindowRef window, float *coord)
{
    NSRect rect = NSMakeRect(coord[0], coord[1], 0, 0);
    rect = [(LLNSWindow*)window convertRectToScreen:rect];

      coord[0] = rect.origin.x;
    coord[1] = [[NSScreen screens][0] frame].size.height - rect.origin.y;
}

void closeWindow(NSWindowRef window)
{
    [(LLNSWindow*)window close];
    [(LLNSWindow*)window release];
}

void removeGLView(GLViewRef view)
{
    [(LLOpenGLView*)view clearGLContext];
    [(LLOpenGLView*)view removeFromSuperview];
}

void setupInputWindow(NSWindowRef window, GLViewRef glview)
{
    [[(LLAppDelegate*)[NSApp delegate] inputView] setGLView:(LLOpenGLView*)glview];
}

void commitCurrentPreedit(GLViewRef glView)
{
    [(LLOpenGLView*)glView commitCurrentPreedit];
}

void allowDirectMarkedTextInput(bool allow, GLViewRef glView)
{
    [(LLOpenGLView*)glView allowMarkedTextInput:allow];
}

NSWindowRef getMainAppWindow()
{
    LLNSWindow *winRef = [(LLAppDelegate*)[[NSApplication sharedApplication] delegate] window];

    [winRef setAcceptsMouseMovedEvents:TRUE];
    return winRef;
}

void makeFirstResponder(NSWindowRef window, GLViewRef view)
{
    [(LLNSWindow*)window makeFirstResponder:(LLOpenGLView*)view];
}

void requestUserAttention()
{
    [[NSApplication sharedApplication] requestUserAttention:NSInformationalRequest];
}

static NSString* wolfNSStringFromUTF8(const std::string& s);   // <WolfViewer 2026-11-11/> below, by setTitleCocoa

long showAlert(std::string text, std::string title, int type)
{
    long ret = 0;
    @autoreleasepool {
        NSAlert *alert = [[[NSAlert alloc] init] autorelease];

        // <WolfViewer 2026-11-11/> UTF-8, as the window title (wolfNSStringFromUTF8): OSMessageBox text is UTF-8 too
        [alert setMessageText:wolfNSStringFromUTF8(title)];
        [alert setInformativeText:wolfNSStringFromUTF8(text)];
        if (type == 0)
        {
            [alert addButtonWithTitle:@"Okay"];
        } else if (type == 1)
        {
            [alert addButtonWithTitle:@"Okay"];
            [alert addButtonWithTitle:@"Cancel"];
        } else if (type == 2)
        {
            [alert addButtonWithTitle:@"Yes"];
            [alert addButtonWithTitle:@"No"];
        }
        ret = [alert runModal];
    }

    if (ret == NSAlertFirstButtonReturn)
    {
        if (type == 1)
        {
            ret = 3;
        } else if (type == 2)
        {
            ret = 0;
        }
    } else if (ret == NSAlertSecondButtonReturn)
    {
        if (type == 0 || type == 1)
        {
            ret = 2;
        } else if (type == 2)
        {
            ret = 1;
        }
    }

    return ret;
}

/*
 GLViewRef getGLView()
 {
 return [(LLAppDelegate*)[[NSApplication sharedApplication] delegate] glview];
 }
 */

unsigned int getModifiers()
{
    return [NSEvent modifierFlags];
}

// <FS:CR> Set Window Title - sigh.
// <WolfViewer 2026-11-11> The viewer's strings are UTF-8 (the window title: llappviewer.cpp "WolfViewer \xE2\x80\x94
// <release>" and " \xC2\xB7 AVX2"). defaultCStringEncoding is the legacy system encoding (MacRoman on an English
// macOS, per Apple's NSString documentation), which read the em dash and middle dot as several wrong characters - the
// macOS twin of the Linux title fix (llwindowsdl2.cpp setX11TitleUTF8) and the Windows one (W103 f1f8ac8845).
// stringWithCString:encoding: returns nil for bytes that are not valid UTF-8 (a title cut at 255 bytes by
// LLStringUtil::truncate can end inside a character), so the old encoding stays as the fall-back.
static NSString* wolfNSStringFromUTF8(const std::string& s)
{
    NSString* str = [NSString stringWithCString:s.c_str() encoding:NSUTF8StringEncoding];
    return str ? str : [NSString stringWithCString:s.c_str() encoding:[NSString defaultCStringEncoding]];
}
// </WolfViewer>

void setTitleCocoa(NSWindowRef window, const std::string &title)
{
    NSString *str = wolfNSStringFromUTF8(title);   // <WolfViewer 2026-11-11/> was defaultCStringEncoding
    [(LLNSWindow*)window setTitle:str];
}
// </FS:CR>
