/* Fallback when wayland-client / wayland-scanner are unavailable at build time. */
#include "live/live.h"

#include <stdio.h>

int mira_live_wayland_run(int scene, int fps, int scheme) {
    (void)scene;
    (void)fps;
    (void)scheme;
    fprintf(stderr, "atlas-bg: built without Wayland layer-shell support; live wallpapers are unavailable\n");
    return 1;
}
