#include "brighton_egl.h"
#include "../../core/host/brighton_host_threads.h"

/* eglTerminate invalidates every context on a display, including other threads */
static brighton_mutex lock = BRIGHTON_MUTEX_INITIALIZER;
static EGLDisplay shared = EGL_NO_DISPLAY;
static unsigned owners;

#ifdef _WIN32
#include <EGL/eglext.h>
#include <stdlib.h>
#include <string.h>

/* prefer Vulkan for ES 3.1 unless ANGLE_DEFAULT_PLATFORM selects another renderer */
static EGLDisplay open_display(void) {
    char *chosen = NULL;
    size_t length = 0;
    int forced = !_dupenv_s(&chosen, &length, "ANGLE_DEFAULT_PLATFORM") && chosen && *chosen;
    int warp = forced && !strcmp(chosen, "d3d11-warp");
    free(chosen);
    PFNEGLGETPLATFORMDISPLAYEXTPROC platform_display =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (warp) {
        /* WARP runs the same D3D11 path on Windows hosts without a hardware adapter */
        const EGLint attributes[] = {0x3203, 0x3208 /* EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE */,
            0x3209, 0x320B /* EGL_PLATFORM_ANGLE_DEVICE_TYPE_D3D_WARP_ANGLE */, EGL_NONE};
        if (!platform_display) return EGL_NO_DISPLAY;
        EGLDisplay display = platform_display(0x3202, EGL_DEFAULT_DISPLAY, attributes);
        return display != EGL_NO_DISPLAY && eglInitialize(display, NULL, NULL) ? display : EGL_NO_DISPLAY;
    }
    if (!forced && platform_display) {
        const EGLint attributes[] = {0x3203 /* EGL_PLATFORM_ANGLE_TYPE_ANGLE */,
            0x3450 /* EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE */, EGL_NONE};
        EGLDisplay display = platform_display(0x3202 /* EGL_PLATFORM_ANGLE_ANGLE */, EGL_DEFAULT_DISPLAY, attributes);
        if (display != EGL_NO_DISPLAY && eglInitialize(display, NULL, NULL)) return display;
    }
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display != EGL_NO_DISPLAY && !eglInitialize(display, NULL, NULL)) display = EGL_NO_DISPLAY;
    return display;
}
#else
static EGLDisplay open_display(void) {
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display != EGL_NO_DISPLAY && !eglInitialize(display, NULL, NULL)) display = EGL_NO_DISPLAY;
    return display;
}
#endif

EGLDisplay brighton_egl_acquire(void) {
    brighton_mutex_lock(&lock);
    if (!owners) shared = open_display();
    EGLDisplay result = shared;
    if (result != EGL_NO_DISPLAY) owners++;
    brighton_mutex_unlock(&lock);
    return result;
}

int brighton_egl_release(EGLDisplay display) {
    int status = 0;
    brighton_mutex_lock(&lock);
    if (!owners || shared != display) status = -7;
    else if (--owners == 0) {
        if (!eglTerminate(shared)) status = -7;
        shared = EGL_NO_DISPLAY;
    }
    brighton_mutex_unlock(&lock);
    return status;
}
