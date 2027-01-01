// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_GUI_SCREEN_GLES_HPP
#define NBT_GUI_SCREEN_GLES_HPP

#include "nbt/display/wal.hpp"

#if NBT_WAL_DISPLAY
#include "nbt/app/video_kd.hpp"
#include "nbt/gui/frame.hpp"

#include <memory>

namespace nbt {
namespace gui {

/* Transfers the CPU-rendered menu to a current GLES 2 window. All GL objects
 * belong to that window's context. */
class GlesMenu {
public:
    GlesMenu() : gl_() {
    }
    /* The unit's shader files, before any limit on the graphics calls: the disk has none. */
    bool readShaders(char *why, size_t size);
    bool open(const app::kd::Api &api, char *why, size_t size);
    /* The call draw() is in, for the log of one that never returned (manager #21). */
    const char *step() const {
        return step_;
    }
    /* `finish`: waits until the graphics chip has done it, as after the first frame. */
    bool draw(const Frame &frame, int width, int height, char *why, size_t size,
              bool finish = false);

private:
    struct Gl {
        unsigned (*GetError)();
        void (*GetIntegerv)(unsigned, int *);
        unsigned (*CreateShader)(unsigned);
        void (*ShaderBinary)(int, const unsigned *, unsigned, const void *, int);
        void (*GetShaderiv)(unsigned, unsigned, int *);
        unsigned (*CreateProgram)();
        void (*AttachShader)(unsigned, unsigned);
        void (*LinkProgram)(unsigned);
        void (*GetProgramiv)(unsigned, unsigned, int *);
        void (*GetProgramInfoLog)(unsigned, int, int *, char *);
        void (*UseProgram)(unsigned);
        int (*GetAttribLocation)(unsigned, const char *);
        int (*GetUniformLocation)(unsigned, const char *);
        void (*Uniform1i)(int, int);
        void (*Uniform1f)(int, float);
        void (*UniformMatrix4fv)(int, int, unsigned char, const float *);
        void (*GenTextures)(int, unsigned *);
        void (*BindTexture)(unsigned, unsigned);
        void (*TexParameteri)(unsigned, unsigned, int);
        void (*TexImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
        void (*TexSubImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
        void (*EnableVertexAttribArray)(unsigned);
        void (*VertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void *);
        void (*Viewport)(int, int, int, int);
        void (*DrawArrays)(unsigned, int, int);
    } gl_;

    bool load(const app::kd::Api &api, char *why, size_t size);
    struct Binary {
        std::unique_ptr<unsigned char[]> data;
        size_t size = 0;
    };
    static bool readShader(const char *path, Binary &out, char *why, size_t size);
    unsigned shader(unsigned type, const Binary &binary, char *why, size_t size) const;
    bool configure(unsigned program, char *why, size_t size);
    bool checked(const char *step, char *why, size_t size) const;
    const app::kd::Api *api_ = NULL;
    unsigned position_ = 0, texcoord_ = 0;
    int width_ = 0, height_ = 0;
    bool drawn_ = false;
    std::unique_ptr<unsigned char[]> rgba_;
    Binary vertex_, fragment_;
    const char *volatile step_ = "";
};

} // namespace gui
} // namespace nbt
#endif

#endif
