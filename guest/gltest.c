/*
 * gltest: GLES2 smoke test for GPU mode. Opens a fullscreen SDL2 GL window, prints the
 * EGL/GL driver strings and draws a spinning triangle for the given number of seconds.
 * Usage (in the guest): /opt/emu/gltest [seconds]
 */
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengles2.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static const char *vertex_src =
    "attribute vec2 pos;\n"
    "attribute vec3 col;\n"
    "uniform float angle;\n"
    "varying vec3 v_col;\n"
    "void main() {\n"
    "    float c = cos(angle), s = sin(angle);\n"
    "    gl_Position = vec4(c * pos.x - s * pos.y, s * pos.x + c * pos.y, 0.0, 1.0);\n"
    "    v_col = col;\n"
    "}\n";

static const char *fragment_src =
    "precision mediump float;\n"
    "varying vec3 v_col;\n"
    "void main() { gl_FragColor = vec4(v_col, 1.0); }\n";

static GLuint compile(GLenum type, const char *src)
{
    GLuint shader = glCreateShader(type);
    GLint ok = 0;

    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "gltest: shader compile failed: %s\n", log);
        exit(1);
    }
    return shader;
}

int main(int argc, char **argv)
{
    static const GLfloat verts[] = {
        0.0f, 0.8f, 1.0f, 0.2f, 0.2f,
        -0.7f, -0.6f, 0.2f, 1.0f, 0.2f,
        0.7f, -0.6f, 0.2f, 0.4f, 1.0f,
    };
    const double seconds = argc > 1 ? atof(argv[1]) : 5.0;
    SDL_Window *window;
    SDL_GLContext context;
    GLuint program, vbo;
    GLint angle_loc;
    Uint64 start, now, frames = 0;
    int w, h;

    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        fprintf(stderr, "gltest: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);

    window = SDL_CreateWindow("gltest", 0, 0, 640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN);
    if (!window) {
        fprintf(stderr, "gltest: SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    context = SDL_GL_CreateContext(window);
    if (!context) {
        fprintf(stderr, "gltest: SDL_GL_CreateContext: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetSwapInterval(1);
    SDL_GL_GetDrawableSize(window, &w, &h);

    printf("video driver: %s\n", SDL_GetCurrentVideoDriver());
    printf("GL_VENDOR:    %s\n", glGetString(GL_VENDOR));
    printf("GL_RENDERER:  %s\n", glGetString(GL_RENDERER));
    printf("GL_VERSION:   %s\n", glGetString(GL_VERSION));
    printf("drawable:     %dx%d\n", w, h);
    fflush(stdout);

    program = glCreateProgram();
    glAttachShader(program, compile(GL_VERTEX_SHADER, vertex_src));
    glAttachShader(program, compile(GL_FRAGMENT_SHADER, fragment_src));
    glBindAttribLocation(program, 0, "pos");
    glBindAttribLocation(program, 1, "col");
    glLinkProgram(program);
    glUseProgram(program);
    angle_loc = glGetUniformLocation(program, "angle");

    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(GLfloat), (void *)0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(GLfloat), (void *)(2 * sizeof(GLfloat)));
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glViewport(0, 0, w, h);

    start = SDL_GetTicks64();
    do {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
        }
        now = SDL_GetTicks64();
        glClearColor(0.1f, 0.1f, 0.15f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUniform1f(angle_loc, (GLfloat)((now - start) / 1000.0));
        glDrawArrays(GL_TRIANGLES, 0, 3);
        SDL_GL_SwapWindow(window);
        ++frames;
    } while (now - start < (Uint64)(seconds * 1000.0));

    printf("frames:       %llu (%.1f fps)\n", (unsigned long long)frames,
           frames * 1000.0 / (double)(now - start ? now - start : 1));
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
