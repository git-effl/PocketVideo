/*
 * Vita3K / PS Vita Kernel RNG replacement
 *
 * OpenSSL calls sceKernelGetRandomNumber to seed its PRNG.
 * Vita3K HLE does not implement this kernel NID, resulting in an unhandled instruction.
 * Implementing it here in userspace provides entropy without syscall traps.
 */

#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>

int sceKernelGetRandomNumber(void *output, unsigned int size) {
    if (!output || size == 0) return 0;
    unsigned char *p = (unsigned char *)output;
    static unsigned int seed = 0x9e3779b9;
    for (unsigned int i = 0; i < size; i++) {
        seed = seed * 1664525u + 1013904223u;
        p[i] = (unsigned char)((seed >> 16) & 0xFF);
    }
    return 0;
}

int getentropy(void *buffer, size_t length) {
    return sceKernelGetRandomNumber(buffer, (unsigned int)length);
}

/*
 * VitaSDK's prebuilt libSDL2.a is compiled with vitaGL support enabled, so
 * SDL_vitagles_vgl.c.obj and SDL_vitamessagebox.c.obj reference these vitaGL /
 * OpenGL ES symbols at link time even when PocketVideo runs strictly with
 * SDL_RENDERER_SOFTWARE (CPU framebuffer). Providing weak no-op stubs lets us
 * link cleanly without pulling in vitaGL / GPU shader dependencies.
 */
#if defined(__GNUC__)
#define PV_WEAK __attribute__((weak))
#else
#define PV_WEAK
#endif

PV_WEAK unsigned char vglInitExtended(int legacy_pool_size, int width, int height,
                                      int ram_threshold, int msaa) {
    (void)legacy_pool_size; (void)width; (void)height;
    (void)ram_threshold; (void)msaa;
    return 0;
}

PV_WEAK void vglSwapBuffers(unsigned char has_commondialog) {
    (void)has_commondialog;
}

PV_WEAK void *vglGetProcAddress(const char *name) {
    (void)name;
    return NULL;
}

PV_WEAK void glFinish(void) {
}

PV_WEAK void glClearColor(float r, float g, float b, float a) {
    (void)r; (void)g; (void)b; (void)a;
}

PV_WEAK void glClear(unsigned int mask) {
    (void)mask;
}

PV_WEAK unsigned int eglSwapInterval(void *dpy, int interval) {
    (void)dpy; (void)interval;
    return 0;
}
