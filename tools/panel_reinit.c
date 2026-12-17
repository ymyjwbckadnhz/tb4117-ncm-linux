/*
 * panel_reinit - force a full CRTC disable -> enable cycle on the DSI panel.
 *
 * The kernel skips the panel reset + init sequence at boot (u-boot logo is
 * taken over with "loader protect"), so the panel and the kernel's DSI video
 * stream are never paired through a real init. If the panel's internal line
 * counter ends up offset, the image wraps (top lines shown at the bottom).
 * A display off/on cycle makes the kernel unprepare/prepare the panel again.
 *
 * Usage: panel_reinit [hold_ms]   (run while tb4117.gui.service is stopped)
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

#include <drm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

int main(int argc, char **argv)
{
    int hold_ms = (argc > 1) ? atoi(argv[1]) : 1200;
    int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "open /dev/dri/card0: %s\n", strerror(errno));
        return 1;
    }
    if (drmSetMaster(fd) != 0 && errno != EACCES)
        fprintf(stderr, "drmSetMaster: %s\n", strerror(errno));

    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        fprintf(stderr, "drmModeGetResources: %s\n", strerror(errno));
        return 1;
    }

    drmModeConnector *conn = NULL;
    for (int i = 0; i < res->count_connectors && !conn; i++) {
        drmModeConnector *c = drmModeGetConnector(fd, res->connectors[i]);
        if (!c)
            continue;
        if (c->connection == DRM_MODE_CONNECTED && c->count_modes > 0) {
            conn = c;
        } else {
            drmModeFreeConnector(c);
        }
    }
    if (!conn) {
        fprintf(stderr, "no connected connector\n");
        return 1;
    }

    uint32_t crtc_id = 0;
    if (conn->encoder_id) {
        drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoder_id);
        if (enc) {
            crtc_id = enc->crtc_id;
            drmModeFreeEncoder(enc);
        }
    }
    if (!crtc_id && res->count_crtcs > 0)
        crtc_id = res->crtcs[0];

    drmModeCrtc *crtc = drmModeGetCrtc(fd, crtc_id);
    drmModeModeInfo mode;
    memset(&mode, 0, sizeof(mode));
    if (crtc && crtc->mode_valid)
        mode = crtc->mode;
    else
        mode = conn->modes[0];

    struct drm_mode_create_dumb creq;
    memset(&creq, 0, sizeof(creq));
    creq.width = mode.hdisplay;
    creq.height = mode.vdisplay;
    creq.bpp = 32;
    if (drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) != 0) {
        fprintf(stderr, "CREATE_DUMB: %s\n", strerror(errno));
        return 1;
    }
    uint32_t fb_id = 0;
    if (drmModeAddFB(fd, creq.width, creq.height, 24, 32, creq.pitch,
                     creq.handle, &fb_id) != 0) {
        fprintf(stderr, "AddFB: %s\n", strerror(errno));
        return 1;
    }
    struct drm_mode_map_dumb mreq;
    memset(&mreq, 0, sizeof(mreq));
    mreq.handle = creq.handle;
    if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) != 0) {
        fprintf(stderr, "MAP_DUMB: %s\n", strerror(errno));
        return 1;
    }
    void *map = mmap(NULL, creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mreq.offset);
    if (map != MAP_FAILED) {
        memset(map, 0, creq.size);
        munmap(map, creq.size);
    }

    printf("panel_reinit: %ux%u crtc=%u conn=%u mode=%dx%d@%d\n",
           mode.hdisplay, mode.vdisplay, crtc_id, conn->connector_id,
           mode.hdisplay, mode.vdisplay, mode.vrefresh);
    fflush(stdout);

    if (drmModeSetCrtc(fd, crtc_id, 0, 0, 0, NULL, 0, NULL) != 0)
        fprintf(stderr, "CRTC off: %s\n", strerror(errno));
    usleep(200 * 1000);

    uint32_t conn_id = conn->connector_id;
    if (drmModeSetCrtc(fd, crtc_id, fb_id, 0, 0, &conn_id, 1, &mode) != 0)
        fprintf(stderr, "CRTC on: %s\n", strerror(errno));
    else
        printf("panel_reinit: CRTC re-enabled\n");

    usleep(hold_ms * 1000);

    drmModeFreeConnector(conn);
    drmModeFreeCrtc(crtc);
    drmModeFreeResources(res);
    close(fd);
    printf("panel_reinit: done\n");
    return 0;
}
