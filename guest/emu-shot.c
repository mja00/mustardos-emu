/*
 * emu-shot: saves the screen as a PPM image from inside the guest.
 *
 * In GPU mode the scanout is a virgl texture that only the host GPU holds, and QEMU's
 * screendump cannot read GL scanouts. This copies the active CRTC's framebuffer back from
 * the host with a virtio-gpu transfer and writes it out. Usage: emu-shot out.ppm
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <drm/virtgpu_drm.h>

static int fail(const char *what)
{
    fprintf(stderr, "emu-shot: %s: %s\n", what, strerror(errno));
    return 1;
}

static uint32_t active_fb(int fd)
{
    struct drm_mode_card_res res = { 0 };
    uint32_t crtcs[16];
    uint32_t i;

    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        return 0;
    }
    if (res.count_crtcs > 16) {
        res.count_crtcs = 16;
    }
    res.crtc_id_ptr = (uintptr_t)crtcs;
    res.count_fbs = res.count_connectors = res.count_encoders = 0;
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        return 0;
    }
    for (i = 0; i < res.count_crtcs; ++i) {
        struct drm_mode_crtc crtc = { .crtc_id = crtcs[i] };
        if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) == 0 && crtc.fb_id && crtc.mode_valid) {
            return crtc.fb_id;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct drm_mode_fb_cmd2 fb = { 0 };
    struct drm_virtgpu_map map = { 0 };
    struct drm_gem_close close_req = { 0 };
    const uint8_t *pixels;
    size_t size;
    uint8_t *row;
    FILE *out;
    uint32_t x, y;
    int fd;

    if (argc != 2) {
        fprintf(stderr, "usage: emu-shot out.ppm\n");
        return 2;
    }
    fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        return fail("/dev/dri/card0");
    }
    fb.fb_id = active_fb(fd);
    if (!fb.fb_id) {
        fprintf(stderr, "emu-shot: no active framebuffer\n");
        return 1;
    }
    /* Root gets a GEM handle to another client's framebuffer */
    if (ioctl(fd, DRM_IOCTL_MODE_GETFB2, &fb) < 0 || !fb.handles[0]) {
        return fail("GETFB2");
    }
    if (fb.pixel_format != DRM_FORMAT_XRGB8888 && fb.pixel_format != DRM_FORMAT_ARGB8888) {
        fprintf(stderr, "emu-shot: unsupported pixel format 0x%08x\n", fb.pixel_format);
        return 1;
    }

    {
        struct drm_virtgpu_3d_transfer_from_host xfer = {
            .bo_handle = fb.handles[0],
            .box = { .w = fb.width, .h = fb.height, .d = 1 },
        };
        struct drm_virtgpu_3d_wait wait = { .handle = fb.handles[0] };

        /* Fails on plain 2D buffers, whose guest copy is already current */
        if (ioctl(fd, DRM_IOCTL_VIRTGPU_TRANSFER_FROM_HOST, &xfer) == 0) {
            while (ioctl(fd, DRM_IOCTL_VIRTGPU_WAIT, &wait) < 0 && errno == EBUSY) {
            }
        }
    }

    map.handle = fb.handles[0];
    if (ioctl(fd, DRM_IOCTL_VIRTGPU_MAP, &map) < 0) {
        return fail("VIRTGPU_MAP");
    }
    size = (size_t)fb.pitches[0] * fb.height + fb.offsets[0];
    pixels = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, (off_t)map.offset);
    if (pixels == MAP_FAILED) {
        return fail("mmap");
    }
    pixels += fb.offsets[0];

    out = fopen(argv[1], "wb");
    row = malloc((size_t)fb.width * 3);
    if (!out || !row) {
        return fail(argv[1]);
    }
    fprintf(out, "P6\n%u %u\n255\n", fb.width, fb.height);
    for (y = 0; y < fb.height; ++y) {
        const uint8_t *src = pixels + (size_t)y * fb.pitches[0];
        for (x = 0; x < fb.width; ++x) {
            /* XRGB8888 is B, G, R, X in memory */
            row[x * 3 + 0] = src[x * 4 + 2];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 0];
        }
        fwrite(row, 3, fb.width, out);
    }
    if (fclose(out) != 0) {
        return fail(argv[1]);
    }

    close_req.handle = fb.handles[0];
    ioctl(fd, DRM_IOCTL_GEM_CLOSE, &close_req);
    return 0;
}
