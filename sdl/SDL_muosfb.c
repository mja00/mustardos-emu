/*
 * muosfb: software framebuffer video driver for the MustardOS emulator.
 *
 * The device SDL2 renders through the Mali EGL blob, which has no GPU to talk
 * to under QEMU. This driver gives every SDL app a fullscreen window backed by
 * an SDL surface and copies it to /dev/fb0, so the stock software renderer
 * draws exactly what the app asked for. It is compiled with the dummy driver
 * sources and registered ahead of it.
 */
#include "../../SDL_internal.h"

#if SDL_VIDEO_DRIVER_DUMMY

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "SDL_hints.h"
#include "SDL_timer.h"
#include "SDL_video.h"
#include "../SDL_sysvideo.h"
#include "../../events/SDL_keyboard_c.h"
#include "../../events/SDL_mouse_c.h"
#include "../../events/SDL_windowevents_c.h"

#define MUOSFB_DRIVER_NAME "muosfb"
#define MUOSFB_SURFACE     "_SDL_MuosFbSurface"

typedef struct
{
    int fd;
    int width;
    int height;
    int stride;
    int bytes_per_pixel;
    Uint32 format;
    Uint64 last_present;
} MUOSFB_Data;

static MUOSFB_Data fbdata = { -1, 0, 0, 0, 0, SDL_PIXELFORMAT_UNKNOWN, 0 };

/* Stands in for the device's vsync, which apps rely on to throttle their main loop */
static void MUOSFB_WaitForVBlank(void)
{
    const Uint64 freq = SDL_GetPerformanceFrequency();
    const Uint64 interval = freq / 60;
    Uint64 now = SDL_GetPerformanceCounter();

    if (fbdata.last_present && now - fbdata.last_present < interval) {
        SDL_Delay((Uint32)(((interval - (now - fbdata.last_present)) * 1000) / freq));
        now = SDL_GetPerformanceCounter();
    }
    fbdata.last_present = now;
}

static const char *MUOSFB_Path(void)
{
    const char *path = SDL_getenv("SDL_FBDEV");
    return (path && *path) ? path : "/dev/fb0";
}

/* run.sh GPU=virgl boots with emu.gpu=virgl; KMSDRM then drives the screen through Mesa's GLES */
static SDL_bool MUOSFB_GpuMode(void)
{
    char cmdline[4096];
    ssize_t len;
    int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        return SDL_FALSE;
    }
    len = read(fd, cmdline, sizeof(cmdline) - 1);
    close(fd);
    if (len <= 0) {
        return SDL_FALSE;
    }
    cmdline[len] = '\0';
    return SDL_strstr(cmdline, "emu.gpu=virgl") != NULL;
}

static int MUOSFB_Available(void)
{
    const char *hint = SDL_GetHint(SDL_HINT_VIDEODRIVER);

    if (hint && SDL_strcasecmp(hint, MUOSFB_DRIVER_NAME) == 0) {
        return access(MUOSFB_Path(), R_OK | W_OK) == 0;
    }
    /* Apps launched for the device may still ask for the Mali driver by name */
    if (hint && SDL_strcasecmp(hint, "mali") != 0) {
        return 0;
    }
    return !MUOSFB_GpuMode() && access(MUOSFB_Path(), R_OK | W_OK) == 0;
}

static int MUOSFB_VideoInit(_THIS)
{
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    SDL_DisplayMode mode;

    fbdata.fd = open(MUOSFB_Path(), O_RDWR | O_CLOEXEC);
    if (fbdata.fd < 0) {
        return SDL_SetError("muosfb: unable to open %s: %s", MUOSFB_Path(), strerror(errno));
    }
    if (ioctl(fbdata.fd, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(fbdata.fd, FBIOGET_FSCREENINFO, &fix) < 0) {
        close(fbdata.fd);
        fbdata.fd = -1;
        return SDL_SetError("muosfb: unable to query framebuffer: %s", strerror(errno));
    }

    fbdata.width = (int)var.xres;
    fbdata.height = (int)var.yres;
    fbdata.stride = (int)fix.line_length;
    fbdata.bytes_per_pixel = (int)(var.bits_per_pixel / 8);
    fbdata.format = SDL_MasksToPixelFormatEnum((int)var.bits_per_pixel,
                                               ((1u << var.red.length) - 1) << var.red.offset,
                                               ((1u << var.green.length) - 1) << var.green.offset,
                                               ((1u << var.blue.length) - 1) << var.blue.offset,
                                               0);
    if (fbdata.format == SDL_PIXELFORMAT_UNKNOWN) {
        close(fbdata.fd);
        fbdata.fd = -1;
        return SDL_SetError("muosfb: unsupported framebuffer format (%u bpp)", var.bits_per_pixel);
    }

    SDL_zero(mode);
    mode.format = fbdata.format;
    mode.w = fbdata.width;
    mode.h = fbdata.height;
    mode.refresh_rate = 60;
    if (SDL_AddBasicVideoDisplay(&mode) < 0) {
        return -1;
    }
    /* No GPU renderer exists here; the frontend asks for opengles2 by name, so this must outrank app hints */
    SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE);
    return 0;
}

static void MUOSFB_VideoQuit(_THIS)
{
    if (fbdata.fd >= 0) {
        close(fbdata.fd);
        fbdata.fd = -1;
    }
}

static int MUOSFB_SetDisplayMode(_THIS, SDL_VideoDisplay *display, SDL_DisplayMode *mode)
{
    return 0;
}

static int MUOSFB_CreateWindow(_THIS, SDL_Window *window)
{
    /* Like the device driver, every window is the whole screen */
    window->x = 0;
    window->y = 0;
    window->w = window->windowed.w = fbdata.width;
    window->h = window->windowed.h = fbdata.height;
    window->flags |= SDL_WINDOW_FULLSCREEN | SDL_WINDOW_SHOWN | SDL_WINDOW_INPUT_FOCUS;
    window->flags &= ~SDL_WINDOW_OPENGL;

    SDL_SetMouseFocus(window);
    SDL_SetKeyboardFocus(window);
    return 0;
}

static void MUOSFB_SetWindowSize(_THIS, SDL_Window *window)
{
    SDL_SendWindowEvent(window, SDL_WINDOWEVENT_RESIZED, fbdata.width, fbdata.height);
}

static void MUOSFB_PumpEvents(_THIS)
{
}

static int MUOSFB_CreateWindowFramebuffer(_THIS, SDL_Window *window, Uint32 *format, void **pixels, int *pitch)
{
    SDL_Surface *surface;
    int w, h;

    SDL_FreeSurface((SDL_Surface *)SDL_SetWindowData(window, MUOSFB_SURFACE, NULL));
    SDL_GetWindowSizeInPixels(window, &w, &h);
    surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 0, fbdata.format);
    if (!surface) {
        return -1;
    }

    SDL_SetWindowData(window, MUOSFB_SURFACE, surface);
    *format = fbdata.format;
    *pixels = surface->pixels;
    *pitch = surface->pitch;
    return 0;
}

static int MUOSFB_UpdateWindowFramebuffer(_THIS, SDL_Window *window, const SDL_Rect *rects, int numrects)
{
    SDL_Surface *surface = (SDL_Surface *)SDL_GetWindowData(window, MUOSFB_SURFACE);
    const Uint8 *src;
    int rows, row_bytes, y;

    if (!surface) {
        return SDL_SetError("muosfb: window has no framebuffer");
    }

    rows = SDL_min(surface->h, fbdata.height);
    row_bytes = SDL_min(surface->w, fbdata.width) * fbdata.bytes_per_pixel;
    src = (const Uint8 *)surface->pixels;

    MUOSFB_WaitForVBlank();

    /*
     * write() rather than mmap: DRM fbdev emulation flushes written pages at
     * once but only scans mmap'd pages every 50 ms, which caps apps at 20 fps.
     */
    if (row_bytes == surface->pitch && row_bytes == fbdata.stride) {
        if (pwrite(fbdata.fd, src, (size_t)row_bytes * rows, 0) < 0) {
            return SDL_SetError("muosfb: write failed: %s", strerror(errno));
        }
        return 0;
    }
    for (y = 0; y < rows; ++y) {
        if (pwrite(fbdata.fd, src + (size_t)y * surface->pitch, row_bytes, (off_t)y * fbdata.stride) < 0) {
            return SDL_SetError("muosfb: write failed: %s", strerror(errno));
        }
    }
    return 0;
}

static void MUOSFB_DestroyWindowFramebuffer(_THIS, SDL_Window *window)
{
    SDL_FreeSurface((SDL_Surface *)SDL_SetWindowData(window, MUOSFB_SURFACE, NULL));
}

static void MUOSFB_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *MUOSFB_CreateDevice(void)
{
    SDL_VideoDevice *device;

    if (!MUOSFB_Available()) {
        return NULL;
    }

    device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(SDL_VideoDevice));
    if (!device) {
        SDL_OutOfMemory();
        return NULL;
    }

    device->VideoInit = MUOSFB_VideoInit;
    device->VideoQuit = MUOSFB_VideoQuit;
    device->SetDisplayMode = MUOSFB_SetDisplayMode;
    device->PumpEvents = MUOSFB_PumpEvents;
    device->CreateSDLWindow = MUOSFB_CreateWindow;
    device->SetWindowSize = MUOSFB_SetWindowSize;
    device->CreateWindowFramebuffer = MUOSFB_CreateWindowFramebuffer;
    device->UpdateWindowFramebuffer = MUOSFB_UpdateWindowFramebuffer;
    device->DestroyWindowFramebuffer = MUOSFB_DestroyWindowFramebuffer;
    device->free = MUOSFB_DeleteDevice;
    return device;
}

VideoBootStrap MUOSFB_bootstrap = {
    MUOSFB_DRIVER_NAME, "MustardOS emulator framebuffer",
    MUOSFB_CreateDevice
};

#endif /* SDL_VIDEO_DRIVER_DUMMY */
