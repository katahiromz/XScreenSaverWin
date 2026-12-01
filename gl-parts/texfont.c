/* texfonts, Copyright (c) 2005-2013 Jamie Zawinski <jwz@jwz.org>
 * Loads X11 fonts into textures for use with OpenGL.
 *
 * Permission to use, copy, modify, distribute, and sell this software and its
 * documentation for any purpose is hereby granted without fee, provided that
 * the above copyright notice appear in all copies and that both that
 * copyright notice and this permission notice appear in supporting
 * documentation.  No representations are made about the suitability of this
 * software for any purpose.  It is provided "as is" without express or 
 * implied warranty.
 */


#if 0
	#ifdef HAVE_CONFIG_H
	# include "config.h"
	#endif
#endif

#include "xws2win.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#if 0
	#ifdef HAVE_COCOA
	# ifdef USE_IPHONE
	#  include "jwzgles.h"
	# else
	#  include <OpenGL/glu.h>
	# endif
	#else
	# include <GL/glx.h>
	# include <GL/glu.h>
	#endif

	#ifdef HAVE_JWZGLES
	# include "jwzgles.h"
	#endif /* HAVE_JWZGLES */

	#include "resources.h"
#endif

#include <GL/gl.h>
#include <GL/glu.h>

#include "texfont.h"

/* These are in xlock-gl.c */
extern void clear_gl_error (void);
extern void check_gl_error (const char *type);

/* screenhack.h */
extern char *progname;

struct texture_font_data {
  Display *dpy;
  XFontStruct *font;
  int cell_width, cell_height;  /* maximal charcell */
  int cell_left, cell_ascent;   /* cell bounds relative to glyph origin */
  int advance[256];
  int tex_width, tex_height;    /* size of each texture */

  int grid_mag;			/* 1,  2,  4, or 8 */
  int ntextures;		/* 1,  4, 16, or 64 (grid_mag ^ 2) */

  GLuint texid[64];		/* must hold ntextures */
};

#define GLYPH_PADDING 4
#define GLYPH_MARGIN 2

/* return the next larger power of 2. */
static int
to_pow2 (int i)
{
  static const unsigned int pow2[] = { 
    1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 
    2048, 4096, 8192, 16384, 32768, 65536 };
  int j;
  for (j = 0; j < sizeof(pow2)/sizeof(*pow2); j++)
    if (pow2[j] >= i) return pow2[j];
  abort();  /* too big! */
  return 0;
}


/* Given a Pixmap (of screen depth), converts it to an OpenGL luminance mipmap.
   RGB are averaged to grayscale, and the resulting value is treated as alpha.
   Pass in the size of the pixmap; the size of the texture is returned
   (it may be larger, since GL like powers of 2.)

   We use a screen-depth pixmap instead of a 1bpp bitmap so that if the fonts
   were drawn with antialiasing, that is preserved.
 */
static void
bitmap_to_texture (Display *dpy, Pixmap p, Visual *visual, int *wP, int *hP)
{
  Bool mipmap_p = True;
  int ow = *wP;
  int oh = *hP;
  int w2 = to_pow2 (ow);
  int h2 = to_pow2 (oh);
  int x, y;
  //XImage *image = XGetImage (dpy, p, 0, 0, ow, oh, ~0L, ZPixmap);
  XImage *image = XGetImage (dpy, p, 0, 0, ow, oh, ~0L, RGBAPixmap_);
  unsigned char *data = (unsigned char *) calloc (w2 * 2, (h2 + 1));
  unsigned char *out = data;

  /* OpenGLES doesn't support GL_INTENSITY, so instead of using a
     texture with 1 byte per pixel, the intensity value, we have
     to use 2 bytes per pixel: solid white, and an alpha value.
   */
# ifdef HAVE_JWZGLES
#  undef GL_INTENSITY
# endif

# ifdef GL_INTENSITY
  GLuint iformat = GL_INTENSITY;
  GLuint format  = GL_LUMINANCE;
# else
  GLuint iformat = GL_LUMINANCE_ALPHA;
  GLuint format  = GL_LUMINANCE_ALPHA;
# endif
  GLuint type    = GL_UNSIGNED_BYTE;

# ifdef HAVE_JWZGLES
  /* This would work, but it's wasteful for no benefit. */
  mipmap_p = False;
# endif

  for (y = 0; y < h2; y++)
    for (x = 0; x < w2; x++) {
      unsigned long pixel = (x >= ow || y >= oh ? 0 : XGetPixel (image, x, y));
      /* instead of averaging all three channels, let's just use red,
         and assume it was already grayscale. */
      //unsigned long r = pixel & visual->red_mask;
      unsigned long r = pixel & 0xFF;
      /* This goofy trick is to make any of RGBA/ABGR/ARGB work. */
      //pixel = ((r >> 24) | (r >> 16) | (r >> 8) | r) & 0xFF;
      pixel = ((r >> 24) | (r >> 16) | (r >> 8) | r);
# ifndef GL_INTENSITY
      *out++ = 0xFF;  /* 2 bytes per pixel */
# endif
      *out++ = pixel;
    }
  XDestroyImage (image);
  image = 0;

  if (mipmap_p)
    gluBuild2DMipmaps (GL_TEXTURE_2D, iformat, w2, h2, format, type, data);
  else
    glTexImage2D (GL_TEXTURE_2D, 0, iformat, w2, h2, 0, format, type, data);

  {
    char msg[100];
    sprintf (msg, "texture font %s (%d x %d)",
             mipmap_p ? "gluBuild2DMipmaps" : "glTexImage2D",
             w2, h2);
    check_gl_error (msg);
  }


  glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                   mipmap_p ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);

  glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

  free (data);

  *wP = w2;
  *hP = h2;
}


/* Loads the named font and returns a texture-font object. */
texture_font_data *
load_texture_font (Display *dpy, const char *res)
{
  Screen *screen = DefaultScreenOfDisplay (dpy);
  Window root = RootWindowOfScreen (screen);
  XWindowAttributes xgwa;

  texture_font_data *data = 0;
  //char *font = get_string_resource (dpy, res, "Font");
  //const char *def1 = "-*-helvetica-medium-r-normal-*-240-*";
  //const char *def2 = "-*-helvetica-medium-r-normal-*-180-*";
  //const char *def3 = "fixed";
  char *font = _strdup(res);
  const char *def1 = "System 30";
  const char *def2 = "System 20";
  const char *def3 = "fixed";
  XFontStruct *f;
  int which;
  GLint old_texture = 0;

  glGetIntegerv (GL_TEXTURE_BINDING_2D, &old_texture);

  //if (!strcmp (res, "fpsFont"))
  //  def1 = "-*-courier-bold-r-normal-*-180-*";  /* Kludge. Sue me. */

  XGetWindowAttributes (dpy, root, &xgwa);

  if (!res || !*res) abort();
  if (!font) font = _strdup(def1);

  f = XLoadQueryFont(dpy, font);
  if (!f && !!strcmp (font, def1))
    {
      fprintf (stderr, "%s: unable to load font \"%s\", using \"%s\"\n",
               progname, font, def1);
      free (font);
      font = _strdup (def1);
      f = XLoadQueryFont(dpy, font);
    }

  if (!f && !!strcmp (font, def2))
    {
      fprintf (stderr, "%s: unable to load font \"%s\", using \"%s\"\n",
               progname, font, def2);
      free (font);
      font = _strdup (def2);
      f = XLoadQueryFont(dpy, font);
    }

  if (!f && !!strcmp (font, def3))
    {
      fprintf (stderr, "%s: unable to load font \"%s\", using \"%s\"\n",
               progname, font, def3);
      free (font);
      font = _strdup (def3);
      f = XLoadQueryFont(dpy, font);
    }

  if (!f)
    {
      fprintf (stderr, "%s: unable to load fallback font \"%s\" either!\n",
               progname, font);
      exit (1);
    }

  free (font);
  font = 0;

  data = (texture_font_data *) calloc (1, sizeof(*data));
  if (!data)
    {
      OutputDebugStringA ("texfont: unable to allocate font data\n");
      exit (1);
    }
  data->dpy = dpy;
  data->font = f;

  {
    HDC hdc = CreateCompatibleDC (NULL);
    HGDIOBJ old_font;
    int left = 0, right = 0;
    int ascent = f->ascent, descent = f->descent;
    int i;

    if (!hdc || !(old_font = SelectObject (hdc, f->fid)) ||
        old_font == HGDI_ERROR)
      {
        OutputDebugStringA ("texfont: unable to select font for measurement\n");
        exit (1);
      }

    for (i = 0; i < 256; i++)
      {
        const XCharStruct *glyph = &f->per_char[i];
        char c = (char) i;
        SIZE size;
        if (GetTextExtentPoint32A (hdc, &c, 1, &size))
          data->advance[i] = size.cx;
        else
          {
            OutputDebugStringA ("texfont: using fallback character width\n");
            data->advance[i] = glyph->width;
          }
        if (glyph->lbearing < left) left = glyph->lbearing;
        if (glyph->rbearing > right) right = glyph->rbearing;
        if (data->advance[i] > right) right = data->advance[i];
        if (glyph->ascent > ascent) ascent = glyph->ascent;
        if (glyph->descent > descent) descent = glyph->descent;
      }
    SelectObject (hdc, old_font);
    DeleteDC (hdc);

    data->cell_left = left - GLYPH_PADDING;
    data->cell_ascent = ascent + GLYPH_PADDING;
    data->cell_width = right - left + 2 * GLYPH_PADDING;
    data->cell_height = ascent + descent + 2 * GLYPH_PADDING;
  }

  /* Figure out how many textures to use.
     E.g., if we need 1024x1024 bits, use four 512x512 textures,
     to be gentle to machines with low texture size limits.
   */
  {
    int w = to_pow2 (16 * data->cell_width);
    int h = to_pow2 (16 * data->cell_height);
    int i = (w > h ? w : h);

    if      (i <= 512)  data->grid_mag = 1;  /*  1 tex of 16x16 chars */
    else if (i <= 1024) data->grid_mag = 2;  /*  4 tex of 8x8 chars */
    else if (i <= 2048) data->grid_mag = 4;  /* 16 tex of 4x4 chars */
    else                data->grid_mag = 8;  /* 32 tex of 2x2 chars */

    data->ntextures = data->grid_mag * data->grid_mag;

# if 0
    fprintf (stderr,
             "%s: %dx%d grid of %d textures of %dx%d chars (%dx%d bits)\n",
             progname,
             data->grid_mag, data->grid_mag,
             data->ntextures,
             16 / data->grid_mag, 16 / data->grid_mag,
             i, i);
# endif
  }

  for (which = 0; which < data->ntextures; which++)
    {
      /* Create a pixmap big enough to fit every character in the font.
         (modulo the "ntextures" scaling.)
         Make it square-ish, since GL likes dimensions to be powers of 2.
       */
      XGCValues gcv;
      GC gc;
      Pixmap p;
      int cw = data->cell_width;
      int ch = data->cell_height;
      int grid_size = (16 / data->grid_mag);
      int w = cw * grid_size;
      int h = ch * grid_size;
      int i;

      p = XCreatePixmap (dpy, root, w, h, xgwa.depth);
      gcv.font = f->fid;
      gcv.foreground = BlackPixelOfScreen (xgwa.screen);
      gcv.background = BlackPixelOfScreen (xgwa.screen);
      gc = XCreateGC (dpy, p, (GCFont|GCForeground|GCBackground), &gcv);
      XFillRectangle (dpy, p, gc, 0, 0, w, h);
      XSetForeground (dpy, gc, WhitePixelOfScreen (xgwa.screen));
      for (i = 0; i < 256 / data->ntextures; i++)
        {
          int ii = (i + (which * 256 / data->ntextures));
          char c = (char) ii;
          int x = (i % grid_size) * cw;
          int y = (i / grid_size) * ch;

          if (data->advance[ii] == 0) continue;
          XDrawString (dpy, p, gc, x - data->cell_left,
                       y + data->cell_ascent, &c, 1);
        }
      XFreeGC (dpy, gc);

      glGenTextures (1, &data->texid[which]);
      glBindTexture (GL_TEXTURE_2D, data->texid[which]);
      check_gl_error ("texture font load");
      data->tex_width  = w;
      data->tex_height = h;

#if 0  /* debugging: splat the bitmap onto the desktop root window */
      {
        Window win = RootWindow (dpy, 0);
        GC gc2 = XCreateGC (dpy, win, 0, &gcv);
        XSetForeground (dpy, gc2, BlackPixel (dpy, 0));
        XSetBackground (dpy, gc2, WhitePixel (dpy, 0));
        XCopyArea (dpy, p, win, gc2, 0, 0, w, h, 0, 0);
        XFreeGC (dpy, gc2);
        XSync(dpy, False);
        usleep (100000);
      }
#endif

#if 0  /* debugging: write the bitmap to a pgm file */
      {
        char file[255];
        XImage *image;
        int x, y;
        FILE *f;
        //sprintf (file, "/tmp/%02d.pgm", which);
        sprintf (file, "%02d.pgm", which);
        //image = XGetImage (dpy, p, 0, 0, w, h, ~0L, ZPixmap);
        image = XGetImage (dpy, p, 0, 0, w, h, ~0L, RGBAPixmap_);
        f = fopen (file, "w");
        fprintf (f, "P5\n%d %d\n255\n", w, h);
        for (y = 0; y < h; y++)
          for (x = 0; x < w; x++) {
            unsigned long pix = XGetPixel (image, x, y);
            //unsigned long r = (pix & xgwa.visual->red_mask);
            unsigned long r = pix & 0xFF;
            r = ((r >> 24) | (r >> 16) | (r >> 8) | r);
            fprintf (f, "%c", (char) r);
          }
        fclose (f);
        XDestroyImage (image);
        fprintf (stderr, "%s: wrote %s\n", progname, file);
      }
#endif
      bitmap_to_texture (dpy, p, xgwa.visual, 
                         &data->tex_width, &data->tex_height);
      XFreePixmap (dpy, p);
    }

  /* Reset to the caller's default */
  glBindTexture (GL_TEXTURE_2D, old_texture);

  return data;
}


/* Width of the string in pixels.
 */
int
texture_string_width (texture_font_data *data, const char *c,
                      int *height_ret)
{
    HDC hdc;
    HGDIOBJ hFontOld;
    SIZE siz;
    XFontStruct *f;

    hdc = CreateCompatibleDC(NULL);
    f = data->font;
    hFontOld = SelectObject(hdc, f->fid);
    GetTextExtentPoint32A(hdc, c, lstrlenA(c), &siz);
    SelectObject(hdc, hFontOld);
    DeleteDC(hdc);

    if (height_ret)
        *height_ret = siz.cy;

    return siz.cx;
}

/* Draws the string in the scene at the current point.
   Newlines, tab stops and subscripts are honored.
 */
void
print_texture_string (texture_font_data *data, const char *string)
{
  XFontStruct *f = data->font;
  GLfloat line_height = f->ascent + f->descent;
# ifdef DO_SUBSCRIPTS
  GLfloat sub_shift = (line_height * 0.3);
  Bool sub_p = False;
# endif /* DO_SUBSCRIPTS */
  int cw = texture_string_width (data, "m", 0);
  int tabs = cw * 7;
  int x, y;
  unsigned int i;
  GLint old_texture = 0;
  GLfloat omatrix[16];
  int ofront;

  glGetIntegerv (GL_TEXTURE_BINDING_2D, &old_texture);
  glGetIntegerv (GL_FRONT_FACE, &ofront);
  glGetFloatv (GL_TEXTURE_MATRIX, omatrix);

  clear_gl_error ();

  glPushMatrix();

  glNormal3f (0, 0, 1);
  glFrontFace (GL_CW);

  glMatrixMode (GL_TEXTURE);
  glLoadIdentity ();
  glMatrixMode (GL_MODELVIEW);

  x = 0;
  y = 0;
  for (i = 0; i < strlen(string); i++)
    {
      unsigned char c = string[i];
      if (c == '\n')
        {
          y -= line_height;
          x = 0;
        }
      else if (c == '\t')
        {
          if (tabs)
            x = ((x + tabs) / tabs) * tabs;  /* tab to tab stop */
        }
# ifdef DO_SUBSCRIPTS
      else if (c == '[' && (isdigit (string[i+1])))
        {
          sub_p = True;
          y -= sub_shift;
        }
      else if (c == ']' && sub_p)
        {
          sub_p = False;
          y += sub_shift;
        }
# endif /* DO_SUBSCRIPTS */
      else
        {
          int cwidth = data->advance[c];
          const XCharStruct *glyph = &f->per_char[c];
          unsigned char cc = c % (256 / data->ntextures);
          int gs = (16 / data->grid_mag);		  /* grid size */
          int ax = ((int) cc % gs) * data->cell_width - data->cell_left
                   + glyph->lbearing - GLYPH_MARGIN;
          int ay = ((int) cc / gs) * data->cell_height + data->cell_ascent
                   - glyph->ascent - GLYPH_MARGIN;
          int cx = ax + glyph->rbearing - glyph->lbearing + 2 * GLYPH_MARGIN;
          int cy = ay + glyph->ascent + glyph->descent + 2 * GLYPH_MARGIN;
          GLfloat tax = (GLfloat) ax / data->tex_width;
          GLfloat tay = (GLfloat) ay / data->tex_height;
          GLfloat tcx = (GLfloat) cx / data->tex_width;
          GLfloat tcy = (GLfloat) cy / data->tex_height;
          GLfloat qx0 = x + glyph->lbearing - GLYPH_MARGIN;
          GLfloat qy0 = y + glyph->ascent + GLYPH_MARGIN;
          GLfloat qx1 = x + glyph->rbearing + GLYPH_MARGIN;
          GLfloat qy1 = y - glyph->descent - GLYPH_MARGIN;

          if (glyph->rbearing > glyph->lbearing &&
              glyph->ascent + glyph->descent > 0 && c != ' ')
            {
              int which = c / (256 / data->ntextures);
              if (which >= data->ntextures) abort();
              glBindTexture (GL_TEXTURE_2D, data->texid[which]);

              glBegin (GL_QUADS);
              glTexCoord2f (tax, tay); glVertex3f (qx0, qy0, 0);
              glTexCoord2f (tcx, tay); glVertex3f (qx1, qy0, 0);
              glTexCoord2f (tcx, tcy); glVertex3f (qx1, qy1, 0);
              glTexCoord2f (tax, tcy); glVertex3f (qx0, qy1, 0);
              glEnd();
#if 0
              glDisable(GL_TEXTURE_2D);
              glBegin (GL_LINE_LOOP);
              glTexCoord2f (tax, tay); glVertex3f (qx0, qy0, 0);
              glTexCoord2f (tcx, tay); glVertex3f (qx1, qy0, 0);
              glTexCoord2f (tcx, tcy); glVertex3f (qx1, qy1, 0);
              glTexCoord2f (tax, tcy); glVertex3f (qx0, qy1, 0);
              glEnd();
              glEnable(GL_TEXTURE_2D);
#endif
            }

          x += cwidth;
        }
      }
  glPopMatrix();

  /* Reset to the caller's default */
  glBindTexture (GL_TEXTURE_2D, old_texture);
  glFrontFace (ofront);
  
  glMatrixMode (GL_TEXTURE);
  glMultMatrixf (omatrix);
  glMatrixMode (GL_MODELVIEW);

  check_gl_error ("texture font print");
}

/* Releases the font and texture.
 */
void
free_texture_font (texture_font_data *data)
{
  int i;
  if (data->font)
    XFreeFont (data->dpy, data->font);
  for (i = 0; i < data->ntextures; i++)
    if (data->texid[i])
      glDeleteTextures (1, &data->texid[i]);
  free (data);
}
