// SPDX-License-Identifier: MPL-2.0
// Exercise the real menu against a small deterministic GLES 2 test double.
// No NVIDIA, QNX, display, firmware, local .shd files or device required.
#include "nbt/log.h"
#include "screen_gles.hpp"
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <vector>

namespace {
enum Case {
    BinaryOnly,
    HasCompiler,
    BadFlag,
    BadVertex,
    BadFragment,
    BadCreation,
    BadStatus,
    BadStatusQuery,
    BadAttach,
    BadLinkCall,
    BadLink,
    BadLinkQuery,
    BadDraw,
    NoFile,
    UnexpectedFlag,
    PriorError,
    NoProgram,
    MissingQuery,
    BinaryNoQuery,
    NoLinkLog,
    NoLinkLogFail,
    NoFlagGetter,
    Count
};
struct State {
    Case test;
    unsigned error, binaries, attached, linked, used;
    int flags, queries, status, infoLogs, uploads, draws, finishes;
} s;
void setError() {
    s.error = 0x502;
}
void clearColor(float, float, float, float) {
}
void clear(unsigned) {
}
void finish() {
    ++s.finishes;
}
bool compiler() {
    return s.test == HasCompiler || s.test == MissingQuery || s.test == BadStatus ||
           s.test == BadStatusQuery;
}
} // namespace

extern "C" {
void *__real_dlsym(void *, const char *);
void *__wrap_dlsym(void *handle, const char *name) {
    if ((s.test == MissingQuery || s.test == BinaryNoQuery) && !strcmp(name, "glGetShaderiv")) {
        return NULL;
    }
    if ((s.test == NoLinkLog || s.test == NoLinkLogFail) && !strcmp(name, "glGetProgramInfoLog")) {
        return NULL;
    }
    if (s.test == NoFlagGetter && !strcmp(name, "glGetIntegerv")) {
        return NULL;
    }
    return __real_dlsym(handle, name);
}
// Linker wrapping only affects fopen calls in the test executable.
FILE *__wrap_fopen(const char *name, const char *mode) {
    assert(!strcmp(mode, "rb"));
    const bool vertex = !strcmp(name, "/opt/hmi/data/ro/common/shader/ContentShader_vertex.shd");
    assert(vertex || !strcmp(name, "/opt/hmi/data/ro/common/shader/ContentShader_fragment.shd"));
    if (s.test == NoFile) {
        return NULL;
    }
    static unsigned char vertices[2000] = {0x12};
    static unsigned char fragments[672] = {0x34};
    return vertex ? fmemopen(vertices, sizeof vertices, mode)
                  : fmemopen(fragments, sizeof fragments, mode);
}
void nbt_logf(const char *format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
}
unsigned glGetError() {
    const unsigned error = s.error;
    s.error = 0;
    return error;
}
void glGetIntegerv(unsigned pname, int *out) {
    switch (pname) {
    case 0x8dfa:
        ++s.flags;
        if (s.test == BadFlag) {
            setError();
        } else if (s.test == UnexpectedFlag) {
            *out = -1;
        } else {
            *out = compiler() ? 1 : 0;
        }
        break;
    case 0x8df9:
        *out = 1;
        break;
    case 0x8df8:
        *out = 0x890b;
        break;
    default:
        std::abort();
    }
}
unsigned glCreateShader(unsigned type) {
    assert(type == 0x8b31 || type == 0x8b30);
    if (s.test == BadCreation) {
        setError();
    }
    return type == 0x8b31 ? 1 : 2;
}
void glShaderBinary(int n, const unsigned *ids, unsigned format, const void *data, int size) {
    assert(n == 1 && ids && data && format == 0x890b);
    const unsigned id = *ids;
    assert(id == s.binaries + 1 && id <= 2);
    assert(size == (id == 1 ? 2000 : 672));
    assert(*static_cast<const unsigned char *>(data) == (id == 1 ? 0x12 : 0x34));
    ++s.binaries;
    if ((s.test == BadVertex && id == 1) || (s.test == BadFragment && id == 2)) {
        setError();
    }
}
void glGetShaderiv(unsigned shader, unsigned pname, int *out) {
    assert(shader == s.binaries && pname == 0x8b81);
    ++s.queries;
    // GLES 2.0 sec. 6.1.8: leave the output unchanged on an invalid query.
    if (!compiler() || s.test == BadStatusQuery) {
        setError();
        return;
    }
    *out = s.test == BadStatus ? 0 : 1;
}
unsigned glCreateProgram() {
    assert(s.binaries == 2);
    return s.test == NoProgram ? 0 : 3;
}
void glAttachShader(unsigned program, unsigned id) {
    assert(program == 3 && id == s.attached + 1);
    ++s.attached;
    if (s.test == BadAttach) {
        setError();
    }
}
void glLinkProgram(unsigned program) {
    assert(program == 3 && s.attached == 2);
    ++s.linked;
    if (s.test == BadLinkCall) {
        setError();
    }
}
void glGetProgramiv(unsigned program, unsigned pname, int *out) {
    assert(program == 3 && s.linked);
    if (pname == 0x8b84) {
        *out = 23;
        return;
    }
    assert(pname == 0x8b82);
    ++s.status;
    if (s.test == BadLinkQuery) {
        setError();
    }
    *out = (s.test == BadLink || s.test == NoLinkLogFail) ? 0 : 1;
}
void glGetProgramInfoLog(unsigned program, int n, int *len, char *text) {
    assert(program == 3 && n > 0 && text);
    ++s.infoLogs;
    snprintf(text, static_cast<size_t>(n), "fake link failure");
    if (len) {
        *len = static_cast<int>(strlen(text));
    }
}
void glUseProgram(unsigned p) {
    assert(p == 3 && s.status);
    ++s.used;
}
int glGetAttribLocation(unsigned, const char *name) {
    return !strcmp(name, "a_Position") ? 0 : 1;
}
int glGetUniformLocation(unsigned, const char *) {
    return 1;
}
void glUniform1i(int, int) {
}
void glUniform1f(int, float) {
}
void glUniformMatrix4fv(int, int, unsigned char, const float *) {
}
void glGenTextures(int n, unsigned *out) {
    assert(n == 1);
    *out = 4;
}
void glBindTexture(unsigned, unsigned) {
}
void glTexParameteri(unsigned, unsigned, int) {
}
void glTexImage2D(unsigned, int, int, int, int, int, unsigned, unsigned, const void *) {
}
void glTexSubImage2D(unsigned, int, int, int, int w, int h, unsigned format, unsigned type,
                     const void *data) {
    assert(w == 1280 && h == 480 && format == 0x1908 && type == 0x1401);
    const unsigned char *rgba = static_cast<const unsigned char *>(data);
    assert(rgba && rgba[0] == 3 && rgba[1] == 2 && rgba[2] == 1 && rgba[3] == 255);
    ++s.uploads;
}
void glEnableVertexAttribArray(unsigned) {
}
void glVertexAttribPointer(unsigned, int, unsigned, unsigned char, int, const void *) {
}
void glViewport(int x, int y, int w, int h) {
    assert(!x && !y && w == 1280 && h == 480);
}
void glDrawArrays(unsigned mode, int start, int count) {
    assert(s.used == 1 && mode == 5 && !start && count == 4);
    ++s.draws;
    if (s.test == BadDraw) {
        setError();
    }
}
} // extern "C"

static void run(nbt::app::kd::Api &api, Case test, const char *label, bool baseline) {
    s = State();
    s.test = test;
    if (test == PriorError) {
        setError();
    }
    nbt::gui::GlesMenu menu;
    char why[160] = {};
    const bool opened = menu.open(api, why, sizeof why);
    if (baseline) {
        assert(!opened && s.binaries == 1 && s.queries == 1 && !s.linked);
        assert(strstr(why, "0x502"));
        printf("REPRO %s | %s\n", label, why);
        return;
    }
    const bool expected = test == BinaryOnly || test == HasCompiler || test == BadDraw ||
                          test == BinaryNoQuery || test == NoLinkLog;
    if (opened != expected || (!opened && !*why)) {
        fprintf(stderr, "FAIL %s | open=%d | %s\n", label, opened, why);
        exit(1);
    }
    assert(compiler() || s.queries == 0);
    if (test == BadFlag || test == BadCreation || test == NoFile || test == UnexpectedFlag ||
        test == PriorError || test == MissingQuery || test == NoFlagGetter) {
        assert(!s.binaries);
    }
    if (test == NoProgram) {
        assert(!s.attached && !s.linked);
    }
    if (test == NoLinkLogFail) {
        assert(s.status == 1 && !s.infoLogs);
    }
    if (test == BadVertex) {
        assert(s.binaries == 1);
    }
    if (test == BadFragment) {
        assert(s.binaries == 2);
    }
    if (test == BadStatus || test == BadStatusQuery) {
        assert(s.queries == 1);
    }
    if (test == BadAttach) {
        assert(!s.linked);
    }
    if (test == BadLinkCall) {
        assert(s.linked == 1);
    }
    if (test == BadLink || test == BadLinkQuery) {
        assert(s.status == 1);
    }
    if (test == BadLink) {
        assert(s.infoLogs == 1);
    }
    if (!opened) {
        assert(!s.used && !s.draws);
        if (test < BadLinkCall || test == NoFile) {
            assert(!s.linked);
        }
    } else {
        assert(s.flags && s.binaries == 2 && s.queries == (compiler() ? 2 : 0));
        assert(s.attached == 2 && s.linked == 1 && s.status == 1 && s.used == 1);
        std::vector<unsigned char> px(1280u * 480u * 4u);
        px[0] = 1;
        px[1] = 2;
        px[2] = 3;
        const nbt::gui::Frame frame = {px.data(), px.size(), 1280, 480, 1280 * 4};
        const bool drawn = menu.draw(frame, 1280, 480, why, sizeof why);
        assert(drawn == (test != BadDraw));
        if (drawn) {
            assert(menu.draw(frame, 1280, 480, why, sizeof why));
        }
        assert(s.uploads == (drawn ? 2 : 1) && s.draws == s.uploads && s.finishes == 1);
    }
    printf("PASS %-23s | %s\n", label, *why ? why : "2 mock draws, 1280x480");
}
int main(int argc, char **argv) {
    if (argc != 2 || (strcmp(argv[1], "baseline") && strcmp(argv[1], "candidate"))) {
        return 2;
    }
    nbt::app::kd::Api api = {};
    api.gles = dlopen(NULL, RTLD_NOW);
    assert(api.gles);
    api.glClearColor = clearColor;
    api.glClear = clear;
    api.glFinish = finish;
    if (!strcmp(argv[1], "baseline")) {
        run(api, BinaryOnly, "binary-only", true);
    } else {
        const char *names[] = {"binary-only",
                               "compiler available",
                               "compiler query error",
                               "vertex load error",
                               "fragment load error",
                               "create shader error",
                               "compile status false",
                               "compile query error",
                               "attach error",
                               "link call error",
                               "link status false",
                               "link query error",
                               "draw error",
                               "missing stock shader",
                               "unexpected flag",
                               "prior GL error",
                               "program ID zero",
                               "missing required query",
                               "no query, binary-only",
                               "no log symbol, success",
                               "no log symbol, failure",
                               "no compiler getter"};
        static_assert(sizeof(names) / sizeof(*names) == Count, "missing case name");
        for (int i = 0; i < Count; ++i) {
            run(api, static_cast<Case>(i), names[i], false);
        }
    }
    dlclose(api.gles);
    return 0;
}
