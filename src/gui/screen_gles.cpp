// SPDX-License-Identifier: MPL-2.0
#include "screen_gles.hpp"

#if NBT_WAL_DISPLAY

#include "nbt/log.h"
#include <dlfcn.h>
#include <new>
#include <stdio.h>
#include <string.h>

namespace nbt {
namespace gui {
namespace {

// The unit's own texture-copy program. Its binaries are read in place.
const char kVertex[] = "/opt/hmi/data/ro/common/shader/ContentShader_vertex.shd";
const char kFragment[] = "/opt/hmi/data/ro/common/shader/ContentShader_fragment.shd";

const unsigned kVertexShader = 0x8B31, kFragmentShader = 0x8B30, kNvPlatformBinary = 0x890B,
               kCompileStatus = 0x8B81, kLinkStatus = 0x8B82, kTexture2d = 0x0DE1, kRgba = 0x1908,
               kUnsignedByte = 0x1401, kFloat = 0x1406, kTriangleStrip = 0x0005,
               kColorBuffer = 0x4000;
const unsigned kShaderBinaryFormats = 0x8DF8, kNumShaderBinaryFormats = 0x8DF9;

const float kIdentity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// The firmware vertex shader flips texture Y. The frame's first row goes on top.
const float kPosition[][2] = {{-1, 1}, {-1, -1}, {1, 1}, {1, -1}};
const float kTexcoord[][2] = {{0, 1}, {0, 0}, {1, 1}, {1, 0}};

template <typename Symbol> bool resolve(Symbol &symbol, const app::kd::Api &api, const char *name) {
    void *address = dlsym(api.gles, name);
    if (!address && api.eglGetProcAddress) {
        address = api.eglGetProcAddress(name);
    }
    static_assert(sizeof(address) == sizeof(symbol), "GLES symbol size");
    memcpy(&symbol, &address, sizeof(symbol));
    return symbol != NULL;
}

} // namespace

bool GlesMenu::load(const app::kd::Api &api, char *why, size_t size) {
    if (!api.gles) {
        snprintf(why, size, "no GLES library");
        return false;
    }
#define NBT_MENU_GL(name)                                                                          \
    if (!resolve(gl_.name, api, "gl" #name)) {                                                     \
        snprintf(why, size, "GLES menu needs gl" #name);                                           \
        return false;                                                                              \
    }
    NBT_MENU_GL(GetError)
    NBT_MENU_GL(CreateShader)
    NBT_MENU_GL(ShaderBinary)
    NBT_MENU_GL(GetShaderiv)
    NBT_MENU_GL(CreateProgram)
    NBT_MENU_GL(AttachShader)
    NBT_MENU_GL(LinkProgram)
    NBT_MENU_GL(GetProgramiv)
    NBT_MENU_GL(UseProgram)
    NBT_MENU_GL(GetAttribLocation)
    NBT_MENU_GL(GetUniformLocation)
    NBT_MENU_GL(Uniform1i)
    NBT_MENU_GL(Uniform1f)
    NBT_MENU_GL(UniformMatrix4fv)
    NBT_MENU_GL(GenTextures)
    NBT_MENU_GL(BindTexture)
    NBT_MENU_GL(TexParameteri)
    NBT_MENU_GL(TexImage2D)
    NBT_MENU_GL(TexSubImage2D)
    NBT_MENU_GL(EnableVertexAttribArray)
    NBT_MENU_GL(VertexAttribPointer)
    NBT_MENU_GL(Viewport)
    NBT_MENU_GL(DrawArrays)
#undef NBT_MENU_GL
    (void)resolve(gl_.GetIntegerv, api, "glGetIntegerv");
    return true;
}

// GL can keep several error flags. Consume them here so the next call gets
// its own reading. Bound the drain if the driver keeps reporting an error.
unsigned GlesMenu::takeErrors() const {
    const unsigned first = gl_.GetError();
    if (first) {
        for (unsigned i = 0; i < 8 && gl_.GetError(); ++i) {
        }
    }
    return first;
}

void GlesMenu::logShaderFormats() const {
    const unsigned before = takeErrors();
    nbt_logf("GLES shader diagnostic: format passed 0x%x, initial GL error 0x%x",
             kNvPlatformBinary, before);
    if (!gl_.GetIntegerv) {
        nbt_logf("GLES shader diagnostic: glGetIntegerv unavailable");
        return;
    }
    int count = 0;
    gl_.GetIntegerv(kNumShaderBinaryFormats, &count);
    const unsigned countError = takeErrors();
    nbt_logf("GLES shader diagnostic: binary format count %d (GL error 0x%x)", count, countError);
    int formats[32] = {};
    if (countError || count <= 0 || count > static_cast<int>(sizeof(formats) / sizeof(formats[0]))) {
        return;
    }
    gl_.GetIntegerv(kShaderBinaryFormats, formats);
    const unsigned formatsError = takeErrors();
    nbt_logf("GLES shader diagnostic: format list query GL error 0x%x", formatsError);
    if (!formatsError) {
        for (int i = 0; i < count; ++i) {
            nbt_logf("GLES shader diagnostic: binary format %d = 0x%x", i,
                     static_cast<unsigned>(formats[i]));
        }
    }
}

unsigned GlesMenu::shader(unsigned type, const char *path, char *why, size_t size) const {
    const size_t limit = 16 * 1024;
    std::unique_ptr<unsigned char[]> binary(new (std::nothrow) unsigned char[limit]);
    if (!binary) {
        snprintf(why, size, "no memory for a GLES shader");
        return 0;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        snprintf(why, size, "GLES shader unavailable: %s", path);
        return 0;
    }
    const size_t bytes = fread(binary.get(), 1, limit, file);
    const bool read = bytes && bytes < limit && feof(file) && !ferror(file);
    fclose(file);
    if (!read) {
        snprintf(why, size, "could not read GLES shader: %s", path);
        return 0;
    }
    const char *stage = type == kVertexShader ? "vertex" : "fragment";
    const unsigned before = takeErrors();
    const unsigned id = gl_.CreateShader(type);
    const unsigned createError = takeErrors();
    nbt_logf("GLES shader diagnostic: %s glCreateShader id %u, GL error before 0x%x, after 0x%x",
             stage, id, before, createError);
    int ready = 0;
    if (!id || createError) {
        snprintf(why, size, "GLES %s glCreateShader failed (GL error 0x%x)", stage, createError);
        return 0;
    }
    nbt_logf("GLES shader diagnostic: %s glShaderBinary format 0x%x, %lu bytes", stage,
             kNvPlatformBinary, static_cast<unsigned long>(bytes));
    gl_.ShaderBinary(1, &id, kNvPlatformBinary, binary.get(), static_cast<int>(bytes));
    const unsigned loadError = takeErrors();
    nbt_logf("GLES shader diagnostic: %s glShaderBinary GL error 0x%x", stage, loadError);
    gl_.GetShaderiv(id, kCompileStatus, &ready);
    const unsigned statusError = takeErrors();
    nbt_logf("GLES shader diagnostic: %s glGetShaderiv status %d, GL error 0x%x", stage,
             ready, statusError);
    if (loadError || statusError || !ready) {
        snprintf(why, size, "GLES %s shader status %d (load error 0x%x, status error 0x%x)",
                 stage, ready, loadError, statusError);
        return 0;
    }
    return id;
}

bool GlesMenu::configure(unsigned program, char *why, size_t size) {
    const int position = gl_.GetAttribLocation(program, "a_Position");
    const int texcoord = gl_.GetAttribLocation(program, "a_TextureCoordinate");
    const int matrix = gl_.GetUniformLocation(program, "u_MVPMatrix");
    const int texture = gl_.GetUniformLocation(program, "tex0");
    const int alpha = gl_.GetUniformLocation(program, "u_ConstAlpha");
    if (position < 0 || texcoord < 0 || matrix < 0 || texture < 0 || alpha < 0) {
        snprintf(why, size, "GLES menu shader interface differs on this unit");
        return false;
    }
    position_ = static_cast<unsigned>(position);
    texcoord_ = static_cast<unsigned>(texcoord);
    gl_.UseProgram(program);
    gl_.UniformMatrix4fv(matrix, 1, 0, kIdentity);
    gl_.Uniform1i(texture, 0);
    gl_.Uniform1f(alpha, 1);
    unsigned object = 0;
    gl_.GenTextures(1, &object);
    if (!object) {
        snprintf(why, size, "no GLES menu texture");
        return false;
    }
    gl_.BindTexture(kTexture2d, object);
    gl_.TexParameteri(kTexture2d, 0x2800, 0x2600); // magnification: nearest
    gl_.TexParameteri(kTexture2d, 0x2801, 0x2600); // minification: nearest
    gl_.TexParameteri(kTexture2d, 0x2802, 0x812F); // wrap S: clamp to edge
    gl_.TexParameteri(kTexture2d, 0x2803, 0x812F); // wrap T: clamp to edge
    return checked("setting up the GLES menu texture", why, size);
}

bool GlesMenu::checked(const char *step, char *why, size_t size) const {
    const unsigned error = gl_.GetError();
    if (error) {
        snprintf(why, size, "%s (GL error 0x%x)", step, error);
        return false;
    }
    return true;
}

bool GlesMenu::open(const app::kd::Api &api, char *why, size_t size) {
    api_ = &api;
    if (!load(api, why, size)) {
        return false;
    }
    logShaderFormats();
    const unsigned vertex = shader(kVertexShader, kVertex, why, size);
    const unsigned fragment = vertex ? shader(kFragmentShader, kFragment, why, size) : 0;
    if (!fragment) {
        return false;
    }
    const unsigned program = gl_.CreateProgram();
    int linked = 0;
    if (program) {
        gl_.AttachShader(program, vertex);
        gl_.AttachShader(program, fragment);
        gl_.LinkProgram(program);
        gl_.GetProgramiv(program, kLinkStatus, &linked);
    }
    if (!linked) {
        snprintf(why, size, "could not link the GLES menu program (GL error 0x%x)", gl_.GetError());
        return false;
    }
    return configure(program, why, size);
}

bool GlesMenu::draw(const Frame &frame, int width, int height, char *why, size_t size) {
    if (!frame.pixels || frame.width == 0 || frame.height == 0 ||
        frame.width > static_cast<size_t>(width) || frame.height > static_cast<size_t>(height) ||
        frame.stride < frame.width * 4) {
        snprintf(why, size, "GLES menu frame does not fit the window");
        return false;
    }
    const int w = static_cast<int>(frame.width), h = static_cast<int>(frame.height);
    if (!rgba_ || width_ != w || height_ != h) {
        rgba_.reset(new (std::nothrow) unsigned char[frame.width * frame.height * 4]);
        if (!rgba_) {
            snprintf(why, size, "no memory for the GLES menu texture");
            return false;
        }
        gl_.TexImage2D(kTexture2d, 0, kRgba, w, h, 0, kRgba, kUnsignedByte, NULL);
        if (!checked("allocating the GLES menu texture", why, size)) {
            return false;
        }
        width_ = w;
        height_ = h;
    }
    for (size_t y = 0; y < frame.height; ++y) {
        const unsigned char *src = frame.pixels + y * frame.stride;
        unsigned char *dst = rgba_.get() + y * frame.width * 4;
        for (size_t x = 0; x < frame.width; ++x, src += 4, dst += 4) {
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            dst[3] = 255;
        }
    }
    gl_.TexSubImage2D(kTexture2d, 0, 0, 0, w, h, kRgba, kUnsignedByte, rgba_.get());
    const int scale = width / w < height / h ? width / w : height / h;
    api_->glClearColor(0, 0, 0, 1);
    api_->glClear(kColorBuffer);
    gl_.Viewport((width - w * scale) / 2, (height - h * scale) / 2, w * scale, h * scale);
    gl_.EnableVertexAttribArray(position_);
    gl_.EnableVertexAttribArray(texcoord_);
    gl_.VertexAttribPointer(position_, 2, kFloat, 0, 0, kPosition);
    gl_.VertexAttribPointer(texcoord_, 2, kFloat, 0, 0, kTexcoord);
    gl_.DrawArrays(kTriangleStrip, 0, 4);
    if (!drawn_) {
        api_->glFinish(); // finish the first frame before the hidden window can be shown
    }
    if (!checked("drawing the GLES menu frame", why, size)) {
        return false;
    }
    drawn_ = true;
    return true;
}

} // namespace gui
} // namespace nbt
#endif
