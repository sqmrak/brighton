#include <GLES3/gl3.h>
#include "brighton_ios_gl.h"
#include <stdio.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%s:%d: %s, EGL %#x GL %#x\n", \
    __FILE__, __LINE__, #test, eglGetError(), glGetError()); return 1; } } while (0)

int main(void) {
    uint32_t writer = 0, reader = 0, child = 0, surface = 0, length = 0, output = 0;
    CHECK(brighton_ios_gl_create(0, &writer) == 0);
    printf("%s on %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    CHECK(major == 3 && minor == 0);
    char extensions[4096];
    CHECK(brighton_ios_gl_string(writer, GL_EXTENSIONS, extensions, sizeof(extensions), &length) == 0);
    CHECK(!strstr(extensions, "GL_EXT_separate_shader_objects"));
    CHECK(strstr(extensions, "GL_EXT_texture_storage"));
    uint32_t pipeline = 0;
    CHECK(brighton_ios_gl_scalar(writer, 814, &pipeline, 1, &output) == BRIGHTON_GL_UNSUPPORTED);
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(brighton_ios_gl_create(writer, &child) == 0);
    CHECK(brighton_ios_gl_destroy(child) == 0);
    CHECK(brighton_ios_gl_surface_create(writer, 4, 4, &surface) == 0);
    CHECK(brighton_ios_gl_create(0, &reader) == 0);
    GLuint texture, framebuffer;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &framebuffer);
    for (unsigned i = 0; i < 6; i++) {
        CHECK(brighton_ios_gl_surface_bind(writer, surface) == 0);
        glClearColor(i & 1, 0, !(i & 1), 1);
        glClear(GL_COLOR_BUFFER_BIT);
        CHECK(brighton_ios_gl_present(writer, surface) == 0);
        glFinish();
        CHECK(brighton_ios_gl_current(reader) == 0);
        struct brighton_gl_frame frame = {0};
        CHECK(brighton_ios_gl_acquire(texture, &frame) == 0);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
        unsigned char pixel[4];
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        CHECK(glGetError() == GL_NO_ERROR);
        CHECK(pixel[0] == (i & 1 ? 255 : 0) && !pixel[1] && pixel[2] == (i & 1 ? 0 : 255) && pixel[3] == 255);
        CHECK(brighton_ios_gl_release(frame.lease) == 0);
    }
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteTextures(1, &texture);
    CHECK(brighton_ios_gl_destroy(reader) == 0);
    CHECK(brighton_ios_gl_surface_destroy(writer, surface) == 0);
    CHECK(brighton_ios_gl_destroy(writer) == 0);
    puts("ES 3.0 shared contexts and frame presentation passed");
    return 0;
}
