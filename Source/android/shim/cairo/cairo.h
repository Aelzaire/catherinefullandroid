/* Android stub for the small cairo surface the PC port uses (window icon, dev overlay text, Linux setup window).
   None of these are needed on Android: every surface reports an error, so callers skip drawing. */
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct _cairo cairo_t;
typedef struct _cairo_surface cairo_surface_t;
typedef enum { CAIRO_STATUS_SUCCESS = 0, CAIRO_STATUS_NO_MEMORY = 1, CAIRO_STATUS_READ_ERROR = 10 } cairo_status_t;
typedef enum { CAIRO_FORMAT_A8 = 2, CAIRO_FORMAT_RGB24 = 1 } cairo_format_t;
typedef enum { CAIRO_FONT_SLANT_NORMAL } cairo_font_slant_t;
typedef enum { CAIRO_FONT_WEIGHT_NORMAL, CAIRO_FONT_WEIGHT_BOLD } cairo_font_weight_t;
typedef struct { double x_bearing, y_bearing, width, height, x_advance, y_advance; } cairo_text_extents_t;
typedef struct { double ascent, descent, height, max_x_advance, max_y_advance; } cairo_font_extents_t;
typedef cairo_status_t (*cairo_read_func_t)(void *, unsigned char *, unsigned int);
static inline cairo_surface_t *cairo_image_surface_create(cairo_format_t f, int w, int h) { (void)f; (void)w; (void)h; return NULL; }
static inline cairo_surface_t *cairo_image_surface_create_from_png_stream(cairo_read_func_t r, void *c) { (void)r; (void)c; return NULL; }
static inline unsigned char *cairo_image_surface_get_data(cairo_surface_t *s) { (void)s; return NULL; }
static inline int cairo_image_surface_get_width(cairo_surface_t *s) { (void)s; return 0; }
static inline int cairo_image_surface_get_height(cairo_surface_t *s) { (void)s; return 0; }
static inline int cairo_image_surface_get_stride(cairo_surface_t *s) { (void)s; return 0; }
static inline cairo_status_t cairo_surface_status(cairo_surface_t *s) { (void)s; return CAIRO_STATUS_NO_MEMORY; }
static inline void cairo_surface_flush(cairo_surface_t *s) { (void)s; }
static inline void cairo_surface_destroy(cairo_surface_t *s) { (void)s; }
static inline cairo_t *cairo_create(cairo_surface_t *s) { (void)s; return NULL; }
static inline void cairo_destroy(cairo_t *c) { (void)c; }
static inline cairo_status_t cairo_status(cairo_t *c) { (void)c; return CAIRO_STATUS_NO_MEMORY; }
static inline void cairo_save(cairo_t *c) { (void)c; }
static inline void cairo_restore(cairo_t *c) { (void)c; }
static inline void cairo_clip(cairo_t *c) { (void)c; }
static inline void cairo_fill(cairo_t *c) { (void)c; }
static inline void cairo_paint(cairo_t *c) { (void)c; }
static inline void cairo_move_to(cairo_t *c, double x, double y) { (void)c; (void)x; (void)y; }
static inline void cairo_translate(cairo_t *c, double x, double y) { (void)c; (void)x; (void)y; }
static inline void cairo_scale(cairo_t *c, double x, double y) { (void)c; (void)x; (void)y; }
static inline void cairo_rectangle(cairo_t *c, double x, double y, double w, double h) { (void)c; (void)x; (void)y; (void)w; (void)h; }
static inline void cairo_set_source_rgb(cairo_t *c, double r, double g, double b) { (void)c; (void)r; (void)g; (void)b; }
static inline void cairo_set_source_rgba(cairo_t *c, double r, double g, double b, double a) { (void)c; (void)r; (void)g; (void)b; (void)a; }
static inline void cairo_set_source_surface(cairo_t *c, cairo_surface_t *s, double x, double y) { (void)c; (void)s; (void)x; (void)y; }
static inline void cairo_select_font_face(cairo_t *c, const char *f, cairo_font_slant_t s, cairo_font_weight_t w) { (void)c; (void)f; (void)s; (void)w; }
static inline void cairo_set_font_size(cairo_t *c, double s) { (void)c; (void)s; }
static inline void cairo_text_extents(cairo_t *c, const char *t, cairo_text_extents_t *e) { (void)c; (void)t; *e = (cairo_text_extents_t){0}; }
static inline void cairo_font_extents(cairo_t *c, cairo_font_extents_t *e) { (void)c; *e = (cairo_font_extents_t){0}; }
static inline void cairo_show_text(cairo_t *c, const char *t) { (void)c; (void)t; }
#ifdef __cplusplus
}
#endif
