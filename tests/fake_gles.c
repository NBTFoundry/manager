// SPDX-License-Identifier: MPL-2.0
/* The GLES 2 calls of the NBT's menu (src/gui/screen_gles.cpp), for the SDK's fake_kd.c, which this
 * is added to (tests/test_car_screen_faults.py): each one without a current context is an ERROR
 * line, and NBT_FAKE_KD_HANG=draw never returns from glDrawArrays. */
#define GLES(name)                                                                                 \
    if (!current)                                                                                  \
    say("ERROR gl" #name " without a context")

unsigned glGetError(void) {
    return 0;
}
unsigned glCreateShader(unsigned kind) {
    GLES(CreateShader);
    return kind ? 1 : 0;
}
void glShaderBinary(int n, const unsigned *s, unsigned f, const void *d, int l) {
    (void)n, (void)s, (void)f, (void)d, (void)l;
    GLES(ShaderBinary);
}
void glGetShaderiv(unsigned s, unsigned name, int *value) {
    (void)s, (void)name;
    *value = 1;
}
unsigned glCreateProgram(void) {
    GLES(CreateProgram);
    return 1;
}
void glAttachShader(unsigned p, unsigned s) {
    (void)p, (void)s;
}
void glLinkProgram(unsigned p) {
    (void)p;
    GLES(LinkProgram);
}
void glGetProgramiv(unsigned p, unsigned name, int *value) {
    (void)p, (void)name;
    *value = 1;
}
void glUseProgram(unsigned p) {
    (void)p;
    GLES(UseProgram);
}
int glGetAttribLocation(unsigned p, const char *name) {
    (void)p;
    return name[0] == 'a' ? 0 : 1;
}
int glGetUniformLocation(unsigned p, const char *name) {
    (void)p, (void)name;
    return 1;
}
void glUniform1i(int at, int value) {
    (void)at, (void)value;
}
void glUniform1f(int at, float value) {
    (void)at, (void)value;
}
void glUniformMatrix4fv(int at, int n, unsigned char t, const float *v) {
    (void)at, (void)n, (void)t, (void)v;
}
void glGenTextures(int n, unsigned *out) {
    while (n-- > 0) {
        out[n] = 1u + (unsigned)n;
    }
}
void glBindTexture(unsigned target, unsigned texture) {
    (void)target, (void)texture;
}
void glTexParameteri(unsigned target, unsigned name, int value) {
    (void)target, (void)name, (void)value;
}
void glTexImage2D(unsigned t, int l, int i, int w, int h, int b, unsigned f, unsigned y,
                  const void *p) {
    (void)t, (void)l, (void)i, (void)w, (void)h, (void)b, (void)f, (void)y, (void)p;
    GLES(TexImage2D);
}
void glTexSubImage2D(unsigned t, int l, int x, int y, int w, int h, unsigned f, unsigned k,
                     const void *p) {
    (void)t, (void)l, (void)x, (void)y, (void)w, (void)h, (void)f, (void)k, (void)p;
    GLES(TexSubImage2D);
}
void glEnableVertexAttribArray(unsigned at) {
    (void)at;
}
void glVertexAttribPointer(unsigned at, int n, unsigned t, unsigned char z, int s, const void *p) {
    (void)at, (void)n, (void)t, (void)z, (void)s, (void)p;
}
void glViewport(int x, int y, int w, int h) {
    say("glViewport %d %d %d %d", x, y, w, h);
}
void glDrawArrays(unsigned mode, int first, int count) {
    (void)mode, (void)first;
    GLES(DrawArrays);
    say("glDrawArrays %d", count);
    hang("draw");
}
