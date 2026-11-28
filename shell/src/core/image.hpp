#pragma once
#include <cairo.h>

#include <cstdint>
#include <string>
#include <vector>

#include "theme.hpp"

// Pictures: decoding (PNG, JPEG, WebP; SVG on request) and reading colours out of them.
//
// The decoders are called directly. A general-purpose image library would bring worker
// threads and megabytes into a process that decodes one wallpaper and then idles.
namespace image {

// Decode a file into a cairo image surface (ARGB32 or RGB24, premultiplied), or nullptr.
// `cover_w` x `cover_h` is the area the picture will fill, in device pixels: a JPEG is then
// decoded at the smallest built-in scale that still covers it (faster, and far less memory
// for a large photo). 0 decodes at full size. SVGs are drawn to fit that box (48 if unset).
cairo_surface_t* load(const std::string& path, int cover_w = 0, int cover_h = 0);
// A player's album art as a file: a file:// address as it is; a web address as the file it is
// (or would be) kept in, ~/.cache/eclipse/art/<hash>. Nothing is fetched here (eclipsed does that).
std::string art_path(const std::string& url);

// Whether load() can read this raster file, judged by its first bytes, not its name.
bool decodable(const std::string& path);

// Paint `img` over the whole w x h area, scaled to fill it and cropped equally on both sides.
void paint_cover(cairo_t* cr, cairo_surface_t* img, double w, double h);

// How a wallpaper fills its screen (eclipse.conf: wallpaper_fill)
enum class Fill {
    cover,  // scaled to fill, cropped equally on both sides
    fit,    // scaled to fit whole, bands of `bg` beside or above it
    center, // at its own size, in the middle; cropped or with `bg` round it
    tile,   // at its own size, repeated from the top-left corner
};
Fill fill_mode(const std::string& setting); // "cover", "fit", "center"/"centre", "tile"; anything else: cover
// Paint `img` over w x h (logical) as `mode` says. `device_scale` is device pixels per logical
// one, so "its own size" means one picture pixel per screen pixel.
void paint_fill(cairo_t* cr, cairo_surface_t* img, double w, double h, Fill mode, double device_scale, const theme::Color& bg);

// A tiny copy of a picture (48 x 30 or so), kept so colours can be read later without the original.
struct Thumb {
    int                   w = 0, h = 0;
    std::vector<uint32_t> px; // xRGB
    bool ok() const { return w > 0 && h > 0; }
};
Thumb thumb(cairo_surface_t* img, int tw = 48, int th = 30);

struct Stats {
    double luminance = 0; // mean, 0 (black) to 1 (white), perceptual weights
    double spread    = 0; // how much it varies: 0 flat, ~0.3 very busy
};
// Part of the picture, as fractions of its width and height (0..1).
Stats region(const Thumb& t, double x0, double y0, double x1, double y1);

// The colour that gives the picture its character: the strongest hue, not the average mud.
theme::Color accent(const Thumb& t);

// A colour for large text over `under`: the accent pushed light or dark until it stands out.
theme::Color readable(const theme::Color& accent, const Stats& under);

} // namespace image
