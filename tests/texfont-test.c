#include "xws2win.h"
#include "texfont.h"
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef fprintf

#define WIDTH 512
#define HEIGHT 256
#define ORIGIN_X 64
#define BASELINE_Y 160

char *progname = "texfont-test";

Status XGetWindowAttributes(Display *dpy, Window window, XWindowAttributes *attr)
{
    memset(attr, 0, sizeof(*attr));
    attr->depth = 32;
    return 0;
}

void clear_gl_error(void) {}
void check_gl_error(const char *where)
{
    GLenum error = glGetError();
    if (error != GL_NO_ERROR)
    {
        fprintf(stderr, "%s: OpenGL error %u\n", where, error);
        exit(1);
    }
}

typedef struct {
    int left, top, right, bottom, pixels;
} bounds;

static bounds
image_bounds(const unsigned char *pixels, int gl_image)
{
    bounds b = {WIDTH, HEIGHT, -1, -1, 0};
    int x, y;
    for (y = 0; y < HEIGHT; y++)
        for (x = 0; x < WIDTH; x++)
        {
            int row = gl_image ? HEIGHT - 1 - y : y;
            const unsigned char *p = pixels + (row * WIDTH + x) * 4;
            if (p[0] <= 16 && p[1] <= 16 && p[2] <= 16)
                continue;
            if (x < b.left) b.left = x;
            if (x > b.right) b.right = x;
            if (y < b.top) b.top = y;
            if (y > b.bottom) b.bottom = y;
            b.pixels++;
        }
    return b;
}

static int
check_glyph(HDC dc, const char *name, const char *text)
{
    BITMAPINFO info = {0};
    unsigned char *gdi_pixels, *gl_pixels;
    HDC memory;
    HBITMAP bitmap;
    HGDIOBJ old_bitmap, old_font;
    XFontStruct *font;
    texture_font_data *texture;
    bounds expected, actual;
    int ok;

    printf("Checking %s / %s\n", name, text);
    fflush(stdout);
    font = XLoadQueryFont(dc, name);
    if (!font)
    {
        fprintf(stderr, "Unable to load font %s\n", name);
        return 0;
    }
    texture = load_texture_font(dc, name);
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = WIDTH;
    info.bmiHeader.biHeight = -HEIGHT;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS,
                              (void **) &gdi_pixels, NULL, 0);
    memory = CreateCompatibleDC(dc);
    if (!bitmap || !memory) return 0;
    old_bitmap = SelectObject(memory, bitmap);
    old_font = SelectObject(memory, font->fid);
    PatBlt(memory, 0, 0, WIDTH, HEIGHT, BLACKNESS);
    SetTextColor(memory, RGB(255, 255, 255));
    SetBkMode(memory, TRANSPARENT);
    TextOutA(memory, ORIGIN_X, BASELINE_Y - font->ascent, text, lstrlenA(text));
    GdiFlush();
    expected = image_bounds(gdi_pixels, 0);

    glClear(GL_COLOR_BUFFER_BIT);
    glLoadIdentity();
    glTranslatef(ORIGIN_X, HEIGHT - BASELINE_Y, 0);
    print_texture_string(texture, text);
    glFinish();
    gl_pixels = malloc(WIDTH * HEIGHT * 4);
    if (!gl_pixels) return 0;
    glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, gl_pixels);
    actual = image_bounds(gl_pixels, 1);
    free(gl_pixels);

    ok = expected.pixels > 0 && actual.pixels > 0 &&
         abs(expected.left - actual.left) <= 2 &&
         abs(expected.right - actual.right) <= 2 &&
         abs(expected.top - actual.top) <= 2 &&
         abs(expected.bottom - actual.bottom) <= 2;
    if (!ok)
        fprintf(stderr, "%s / %s: GDI (%d,%d)-(%d,%d), GL (%d,%d)-(%d,%d)\n",
                name, text, expected.left, expected.top, expected.right,
                expected.bottom, actual.left, actual.top, actual.right, actual.bottom);
    SelectObject(memory, old_font);
    SelectObject(memory, old_bitmap);
    DeleteDC(memory);
    DeleteObject(bitmap);
    free_texture_font(texture);
    XFreeFont(dc, font);
    return ok;
}

int main(void)
{
    WNDCLASSA wc = {0};
    PIXELFORMATDESCRIPTOR pfd = {0};
    HWND window;
    HDC dc;
    HGLRC context;
    int format, ok;

    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = "TexfontTest";
    if (!RegisterClassA(&wc)) return 1;
    window = CreateWindowA(wc.lpszClassName, "", WS_POPUP,
                           0, 0, WIDTH, HEIGHT, NULL, NULL, wc.hInstance, NULL);
    if (!window) return 1;
    dc = GetDC(window);
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;
    format = ChoosePixelFormat(dc, &pfd);
    if (!format || !SetPixelFormat(dc, format, &pfd)) return 1;
    context = wglCreateContext(dc);
    if (!context || !wglMakeCurrent(dc, context)) return 1;

    glViewport(0, 0, WIDTH, HEIGHT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, WIDTH, 0, HEIGHT, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glDisable(GL_DITHER);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor3f(1, 1, 1);
    glClearColor(0, 0, 0, 0);

    ok = check_glyph(dc, "Arial Bold 72", "W");
    ok &= check_glyph(dc, "Arial Italic 72", "j");
    ok &= check_glyph(dc, "Arial Italic 72", "f");
    ok &= check_glyph(dc, "Arial Italic 72", "W j");
    if (ok) puts("Texture font glyph bounds match GDI.");
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(context);
    ReleaseDC(window, dc);
    DestroyWindow(window);
    return ok ? 0 : 1;
}
