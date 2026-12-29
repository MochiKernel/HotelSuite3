/* The part of SDL that Affogato's display.c and nvn_vk.c use, on the console: one window that is the whole screen. SDL's
   headers say what each function does; here is what is true of this window. The Vulkan surface is a plane of the display
   (VK_KHR_display), as ps5-kit's host/ps5/hos_sdl_ps5.c makes it (MIT, Mihawk). */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "platform_ps5.h"

PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);

struct SDL_Window { char title[128]; };
static struct SDL_Window window;
static char error[160] = "";
static SDL_DisplayMode mode = {.displayID = 1, .w = 3840, .h = 2160, .pixel_density = 1, .refresh_rate = 59.94f};

const char *SDL_GetError(void) { return error; }
static bool fail(const char *why) { snprintf(error, sizeof error, "%s", why); return false; }

/* 4K, which the console makes smaller for a 1080p television. LM3_DISPLAY=<width>x<height>: 3840x2160, 2560x1440 or 1920x1080 */
bool SDL_InitSubSystem(SDL_InitFlags flags) {
    (void)flags;
    const char *e = getenv("LM3_DISPLAY");
    int w, h;
    if (e && sscanf(e, "%dx%d", &w, &h) == 2 && w >= 1280 && w <= 3840 && h >= 720 && h <= 2160) mode.w = w, mode.h = h;
    return true;
}
bool SDL_SetAppMetadata(const char *name, const char *version, const char *id) { (void)name, (void)version, (void)id; return true; }
const char *SDL_GetCurrentVideoDriver(void) { return "ps5"; }
void SDL_free(void *p) { free(p); }

/* ---- the display and the window ---- */
SDL_DisplayID SDL_GetPrimaryDisplay(void) { return 1; }
SDL_DisplayID SDL_GetDisplayForWindow(SDL_Window *w) { (void)w; return 1; }
const SDL_DisplayMode *SDL_GetDesktopDisplayMode(SDL_DisplayID d) { (void)d; return &mode; }
bool SDL_GetDisplayUsableBounds(SDL_DisplayID d, SDL_Rect *r) { (void)d; *r = (SDL_Rect){0, 0, mode.w, mode.h}; return true; }

SDL_Window *SDL_CreateWindow(const char *title, int w, int h, SDL_WindowFlags flags) {
    (void)w, (void)h, (void)flags;
    SDL_SetWindowTitle(&window, title);
    return &window;
}
SDL_WindowID SDL_GetWindowID(SDL_Window *w) { return w ? 1 : 0; }
SDL_WindowFlags SDL_GetWindowFlags(SDL_Window *w) { (void)w; return SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_INPUT_FOCUS; }
bool SDL_GetWindowSizeInPixels(SDL_Window *w, int *x, int *y) { (void)w; if (x) *x = mode.w; if (y) *y = mode.h; return true; }
float SDL_GetWindowPixelDensity(SDL_Window *w) { (void)w; return 1; }
const char *SDL_GetWindowTitle(SDL_Window *w) { return w->title; }
bool SDL_SetWindowTitle(SDL_Window *w, const char *title) { snprintf(w->title, sizeof w->title, "%s", title ? title : ""); return true; }
bool SDL_SetWindowFullscreen(SDL_Window *w, bool on) { (void)w, (void)on; return true; }
bool SDL_SetWindowSize(SDL_Window *w, int x, int y) { (void)w, (void)x, (void)y; return true; }
bool SDL_SetWindowRelativeMouseMode(SDL_Window *w, bool on) { (void)w, (void)on; return true; }
bool SDL_ShowWindow(SDL_Window *w) { (void)w; return true; }
bool SDL_SyncWindow(SDL_Window *w) { (void)w; return true; }
char *SDL_GetClipboardText(void) { return calloc(1, 1); }
bool SDL_SetClipboardText(const char *text) { (void)text; return fail("no clipboard"); }

/* ---- properties: none, so everyone gets their default (no HDR) ---- */
SDL_PropertiesID SDL_GetGlobalProperties(void) { return 0; }
SDL_PropertiesID SDL_GetWindowProperties(SDL_Window *w) { (void)w; return 0; }
void *SDL_GetPointerProperty(SDL_PropertiesID p, const char *name, void *otherwise) { (void)p, (void)name; return otherwise; }
bool SDL_GetBooleanProperty(SDL_PropertiesID p, const char *name, bool otherwise) { (void)p, (void)name; return otherwise; }
float SDL_GetFloatProperty(SDL_PropertiesID p, const char *name, float otherwise) { (void)p, (void)name; return otherwise; }

/* ---- events: only the ones the program sends itself (its end, a changed setting) ---- */
enum { EVENTS = 64 };
static SDL_Event queue[EVENTS];
static unsigned first, last;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

Uint32 SDL_RegisterEvents(int n) {
    static Uint32 next = SDL_EVENT_USER;
    return __atomic_fetch_add(&next, (Uint32)n, __ATOMIC_RELAXED);
}
bool SDL_PushEvent(SDL_Event *e) {
    pthread_mutex_lock(&lock);
    const bool room = last - first < EVENTS;
    if (room) queue[last++ % EVENTS] = *e;
    pthread_mutex_unlock(&lock);
    return room || fail("too many events");
}
bool SDL_WaitEventTimeout(SDL_Event *e, Sint32 ms) {
    for (;; ms -= 10) {
        pthread_mutex_lock(&lock);
        const bool got = first != last;
        if (got) *e = queue[first++ % EVENTS];
        pthread_mutex_unlock(&lock);
        if (got || ms <= 0) return got;
        nanosleep(&(struct timespec){0, (ms < 10 ? ms : 10) * 1000000L}, NULL);
    }
}

/* ---- Vulkan ---- */
char const *const *SDL_Vulkan_GetInstanceExtensions(Uint32 *n) {
    static const char *const names[] = {"VK_KHR_surface", "VK_KHR_display"};
    *n = 2;
    return names;
}
bool SDL_Vulkan_CreateSurface(SDL_Window *w, VkInstance instance, const VkAllocationCallbacks *allocator, VkSurfaceKHR *surface) {
    (void)w;
#define GET(name) const PFN_##name name = (PFN_##name)vk_icdGetInstanceProcAddr(instance, #name)
    GET(vkEnumeratePhysicalDevices);
    GET(vkGetPhysicalDeviceDisplayPropertiesKHR);
    GET(vkGetDisplayModePropertiesKHR);
    GET(vkCreateDisplayPlaneSurfaceKHR);
#undef GET
    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceDisplayPropertiesKHR || !vkGetDisplayModePropertiesKHR || !vkCreateDisplayPlaneSurfaceKHR)
        return fail("the driver has no VK_KHR_display");
    uint32_t n = 1;
    VkPhysicalDevice gpu;
    VkDisplayPropertiesKHR display;
    VkDisplayModePropertiesKHR modes[16];
    if (vkEnumeratePhysicalDevices(instance, &n, &gpu) < 0 || !n) return fail("no graphics device");
    n = 1;
    if (vkGetPhysicalDeviceDisplayPropertiesKHR(gpu, &n, &display) < 0 || !n) return fail("no display");
    n = 16;
    if (vkGetDisplayModePropertiesKHR(gpu, display.display, &n, modes) < 0 || !n) return fail("the display has no modes");
    uint32_t pick = n;
    for (uint32_t i = 0; i < n; i++) {                       /* the size asked for, at 60 Hz rather than 120 */
        const VkDisplayModeParametersKHR *p = &modes[i].parameters;
        if ((int)p->visibleRegion.width != mode.w || (int)p->visibleRegion.height != mode.h) continue;
        if (pick == n || (p->refreshRate < 61000 && modes[pick].parameters.refreshRate >= 61000)) pick = i;
    }
    if (pick == n) printf("display: no mode of %dx%d, the first one instead\n", mode.w, mode.h), pick = 0;
    const VkDisplayModeParametersKHR *p = &modes[pick].parameters;
    mode.w = (int)p->visibleRegion.width, mode.h = (int)p->visibleRegion.height, mode.refresh_rate = (float)p->refreshRate / 1000;
    printf("display: %dx%d at %.2f Hz\n", mode.w, mode.h, mode.refresh_rate);
    const VkDisplaySurfaceCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR, .displayMode = modes[pick].displayMode,
        .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
        .globalAlpha = 1, .imageExtent = p->visibleRegion};
    return vkCreateDisplayPlaneSurfaceKHR(instance, &info, allocator, surface) == VK_SUCCESS || fail("the display's surface could not be made");
}
