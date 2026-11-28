#include "image.hpp"

#include "util.hpp"

#include <cstddef>
#include <cstdio>
// jpeglib.h needs FILE and size_t declared before it
#include <dlfcn.h>
#include <jpeglib.h>
#include <strings.h>
#include <webp/decode.h>

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>

namespace image {

namespace {

struct File {
    FILE* f = nullptr;
    explicit File(const std::string& p) : f(fopen(p.c_str(), "rb")) {}
    ~File() { if (f) fclose(f); }
};

// ---------------------------------------------------------------- JPEG
struct JpegError {
    jpeg_error_mgr pub;
    jmp_buf        jump;
};
void jpeg_fail(j_common_ptr c) { longjmp(reinterpret_cast<JpegError*>(c->err)->jump, 1); }
void jpeg_quiet(j_common_ptr, int) {}

// libjpeg is opened for each picture and closed after it (2026-11-28): linked in, its code stayed
// in every process's memory (~0.5 MB) though a wallpaper or a cover is decoded only now and then.
struct Jpeg {
    void* lib = nullptr;
    jpeg_error_mgr* (*std_error)(jpeg_error_mgr*)                  = nullptr;
    void (*create)(j_decompress_ptr, int, size_t)                    = nullptr;
    void (*stdio_src)(j_decompress_ptr, FILE*)                       = nullptr;
    int (*read_header)(j_decompress_ptr, boolean)                    = nullptr;
    boolean (*start)(j_decompress_ptr)                               = nullptr;
    JDIMENSION (*read_scanlines)(j_decompress_ptr, JSAMPARRAY, JDIMENSION) = nullptr;
    boolean (*finish)(j_decompress_ptr)                              = nullptr;
    void (*destroy)(j_decompress_ptr)                                = nullptr;
    Jpeg() {
        lib = dlopen(("libjpeg.so." + std::to_string(JPEG_LIB_VERSION / 10)).c_str(), RTLD_NOW | RTLD_LOCAL); // the ABI the header is for
        if (!lib) return;
        std_error      = (decltype(std_error))dlsym(lib, "jpeg_std_error");
        create         = (decltype(create))dlsym(lib, "jpeg_CreateDecompress");
        stdio_src      = (decltype(stdio_src))dlsym(lib, "jpeg_stdio_src");
        read_header    = (decltype(read_header))dlsym(lib, "jpeg_read_header");
        start          = (decltype(start))dlsym(lib, "jpeg_start_decompress");
        read_scanlines = (decltype(read_scanlines))dlsym(lib, "jpeg_read_scanlines");
        finish         = (decltype(finish))dlsym(lib, "jpeg_finish_decompress");
        destroy        = (decltype(destroy))dlsym(lib, "jpeg_destroy_decompress");
    }
    ~Jpeg() { if (lib) dlclose(lib); }
    bool ok() const { return std_error && create && stdio_src && read_header && start && read_scanlines && finish && destroy; }
};

cairo_surface_t* load_jpeg(FILE* f, int cover_w, int cover_h) {
    const Jpeg j;
    if (!j.ok()) return nullptr;
    jpeg_decompress_struct c;
    JpegError              err;
    cairo_surface_t* volatile out = nullptr;
    c.err                = j.std_error(&err.pub);
    err.pub.error_exit   = jpeg_fail;
    err.pub.emit_message = jpeg_quiet;
    if (setjmp(err.jump)) {
        j.destroy(&c);
        if (out) cairo_surface_destroy(out);
        return nullptr;
    }
    j.create(&c, JPEG_LIB_VERSION, sizeof c);
    j.stdio_src(&c, f);
    j.read_header(&c, TRUE);
    // The decoder can produce 1/8 .. 8/8 of full size for free; take the smallest that covers.
    c.scale_denom = 8;
    c.scale_num   = 8;
    if (cover_w > 0 && cover_h > 0) {
        for (unsigned n = 1; n <= 8; n++) {
            if ((c.image_width * n + 7) / 8 >= (unsigned)cover_w && (c.image_height * n + 7) / 8 >= (unsigned)cover_h) {
                c.scale_num = n;
                break;
            }
        }
    }
    c.out_color_space = JCS_EXT_BGRA; // byte order of cairo's xRGB on little-endian, written in place
    j.start(&c);
    out = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)c.output_width, (int)c.output_height);
    if (cairo_surface_status(out) != CAIRO_STATUS_SUCCESS) longjmp(err.jump, 1);
    unsigned char* data   = cairo_image_surface_get_data(out);
    const int      stride = cairo_image_surface_get_stride(out);
    while (c.output_scanline < c.output_height) {
        JSAMPROW row = data + (size_t)c.output_scanline * stride;
        j.read_scanlines(&c, &row, 1);
    }
    j.finish(&c);
    j.destroy(&c);
    cairo_surface_mark_dirty(out);
    return out;
}

// ---------------------------------------------------------------- WebP
cairo_surface_t* load_webp(FILE* f) {
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > (256L << 20)) return nullptr;
    std::vector<uint8_t> buf((size_t)size);
    if (fread(buf.data(), 1, buf.size(), f) != buf.size()) return nullptr;
    int w = 0, h = 0;
    if (!WebPGetInfo(buf.data(), buf.size(), &w, &h) || w <= 0 || h <= 0) return nullptr;
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(out) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(out); return nullptr; }
    WebPDecoderConfig cfg;
    WebPInitDecoderConfig(&cfg);
    cfg.output.colorspace         = MODE_bgrA; // premultiplied, cairo's layout
    cfg.output.is_external_memory = 1;
    cfg.output.u.RGBA.rgba        = cairo_image_surface_get_data(out);
    cfg.output.u.RGBA.stride      = cairo_image_surface_get_stride(out);
    cfg.output.u.RGBA.size        = (size_t)cfg.output.u.RGBA.stride * h;
    if (WebPDecode(buf.data(), buf.size(), &cfg) != VP8_STATUS_OK) { cairo_surface_destroy(out); return nullptr; }
    cairo_surface_mark_dirty(out);
    return out;
}

// ---------------------------------------------------------------- SVG
// librsvg is large, and only an icon that has never been seen before needs it, so it
// is loaded on first use instead of being linked into every process.
struct Rsvg {
    void* lib = nullptr;
    void* (*new_from_file)(const char*, void**)                         = nullptr;
    int (*render_document)(void*, cairo_t*, const double*, void**)      = nullptr; // viewport: {x, y, w, h}
    void (*unref)(void*)                                                = nullptr;
    void (*error_free)(void*)                                           = nullptr;
    bool ok() const { return new_from_file && render_document && unref; }
};
const Rsvg& rsvg() {
    static Rsvg r = [] {
        Rsvg x;
        x.lib = dlopen("librsvg-2.so.2", RTLD_NOW | RTLD_LOCAL);
        if (!x.lib) return x;
        x.new_from_file   = (decltype(x.new_from_file))dlsym(x.lib, "rsvg_handle_new_from_file");
        x.render_document = (decltype(x.render_document))dlsym(x.lib, "rsvg_handle_render_document");
        x.unref           = (decltype(x.unref))dlsym(x.lib, "g_object_unref");
        x.error_free      = (decltype(x.error_free))dlsym(x.lib, "g_error_free");
        return x;
    }();
    return r;
}

cairo_surface_t* load_svg(const std::string& path, int w, int h) {
    const Rsvg& r = rsvg();
    if (!r.ok()) return nullptr;
    if (w <= 0 || h <= 0) w = h = 48;
    void* err    = nullptr;
    void* handle = r.new_from_file(path.c_str(), &err);
    if (!handle) {
        if (err && r.error_free) r.error_free(err);
        return nullptr;
    }
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t*         cr  = cairo_create(out);
    const double     vp[4] = {0, 0, (double)w, (double)h};
    err                    = nullptr;
    int ok                 = r.render_document(handle, cr, vp, &err);
    cairo_destroy(cr);
    r.unref(handle);
    if (!ok) {
        if (err && r.error_free) r.error_free(err);
        cairo_surface_destroy(out);
        return nullptr;
    }
    cairo_surface_flush(out);
    return out;
}

bool ends_with(const std::string& s, const char* suffix) {
    size_t n = strlen(suffix);
    return s.size() >= n && strcasecmp(s.c_str() + s.size() - n, suffix) == 0;
}

double lum(double r, double g, double b) { return 0.2126 * r + 0.7152 * g + 0.0722 * b; }

enum class Kind { none, jpeg, webp, png };

// What the file really is, from its first bytes (a name's extension can lie: an AVIF saved as .jpg).
Kind sniff(FILE* f) {
    unsigned char magic[12] = {};
    size_t        n         = fread(magic, 1, sizeof magic, f);
    fseek(f, 0, SEEK_SET);
    if (n >= 3 && magic[0] == 0xFF && magic[1] == 0xD8) return Kind::jpeg;
    if (n >= 12 && !memcmp(magic, "RIFF", 4) && !memcmp(magic + 8, "WEBP", 4)) return Kind::webp;
    if (n >= 8 && !memcmp(magic, "\x89PNG\r\n\x1a\n", 8)) return Kind::png;
    return Kind::none;
}

} // namespace

bool decodable(const std::string& path) {
    File file(path);
    return file.f && sniff(file.f) != Kind::none;
}

cairo_surface_t* load(const std::string& path, int cover_w, int cover_h) {
    if (ends_with(path, ".svg") || ends_with(path, ".svgz")) return load_svg(path, cover_w, cover_h);
    File file(path);
    if (!file.f) return nullptr;
    const Kind kind = sniff(file.f);
    if (kind == Kind::jpeg) return load_jpeg(file.f, cover_w, cover_h);
    if (kind == Kind::webp) return load_webp(file.f);
    if (kind == Kind::png) {
        cairo_surface_t* s = cairo_image_surface_create_from_png(path.c_str());
        if (cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) return s;
        cairo_surface_destroy(s);
    }
    return nullptr;
}

void paint_cover(cairo_t* cr, cairo_surface_t* img, double w, double h) {
    const double iw = cairo_image_surface_get_width(img), ih = cairo_image_surface_get_height(img);
    if (iw <= 0 || ih <= 0) return;
    const double s = std::max(w / iw, h / ih);
    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_clip(cr);
    cairo_translate(cr, (w - iw * s) / 2, (h - ih * s) / 2);
    cairo_scale(cr, s, s);
    cairo_set_source_surface(cr, img, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);
    cairo_restore(cr);
}

Fill fill_mode(const std::string& s) {
    if (s == "fit") return Fill::fit;
    if (s == "center" || s == "centre") return Fill::center;
    if (s == "tile") return Fill::tile;
    return Fill::cover;
}

void paint_fill(cairo_t* cr, cairo_surface_t* img, double w, double h, Fill mode, double device_scale, const theme::Color& bg) {
    if (mode == Fill::cover) return paint_cover(cr, img, w, h);
    const double iw = cairo_image_surface_get_width(img), ih = cairo_image_surface_get_height(img);
    if (iw <= 0 || ih <= 0) return;
    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_clip(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, bg.r, bg.g, bg.b, 1);
    cairo_paint(cr);
    const double s = mode == Fill::fit ? std::min(w / iw, h / ih) : 1.0 / std::max(1.0, device_scale);
    if (mode == Fill::tile) {
        cairo_scale(cr, s, s);
        cairo_set_source_surface(cr, img, 0, 0);
        cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_REPEAT);
    } else {
        // whole device pixels, so a picture at its own size stays sharp
        cairo_translate(cr, std::round((w - iw * s) / 2 * device_scale) / device_scale, std::round((h - ih * s) / 2 * device_scale) / device_scale);
        cairo_scale(cr, s, s);
        cairo_set_source_surface(cr, img, 0, 0);
        cairo_rectangle(cr, 0, 0, iw, ih);
        cairo_clip(cr);
    }
    cairo_pattern_set_filter(cairo_get_source(cr), mode == Fill::fit ? CAIRO_FILTER_GOOD : CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
}

Thumb thumb(cairo_surface_t* img, int tw, int th) {
    Thumb t;
    if (!img || cairo_surface_get_type(img) != CAIRO_SURFACE_TYPE_IMAGE) return t;
    cairo_surface_flush(img);
    const int w = cairo_image_surface_get_width(img), h = cairo_image_surface_get_height(img);
    const int stride          = cairo_image_surface_get_stride(img);
    const unsigned char* data = cairo_image_surface_get_data(img);
    if (w <= 0 || h <= 0 || !data) return t;
    tw = std::min(tw, w), th = std::min(th, h);
    std::vector<uint64_t> sum((size_t)tw * th * 3, 0);
    std::vector<uint32_t> count((size_t)tw * th, 0);
    // every pixel of every 2nd row and column is plenty for an average
    const int step = w > 512 ? 2 : 1;
    for (int y = 0; y < h; y += step) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + (size_t)y * stride);
        const int   ty  = y * th / h;
        for (int x = 0; x < w; x += step) {
            const uint32_t p = row[x];
            const size_t   i = (size_t)ty * tw + x * tw / w;
            sum[i * 3] += (p >> 16) & 0xff;
            sum[i * 3 + 1] += (p >> 8) & 0xff;
            sum[i * 3 + 2] += p & 0xff;
            count[i]++;
        }
    }
    t.w = tw, t.h = th;
    t.px.resize((size_t)tw * th);
    for (size_t i = 0; i < t.px.size(); i++) {
        const uint32_t c = std::max<uint32_t>(1, count[i]);
        t.px[i] = (uint32_t)(sum[i * 3] / c) << 16 | (uint32_t)(sum[i * 3 + 1] / c) << 8 | (uint32_t)(sum[i * 3 + 2] / c);
    }
    return t;
}

Stats region(const Thumb& t, double x0, double y0, double x1, double y1) {
    Stats s;
    if (!t.ok()) return s;
    int ax = std::clamp((int)std::floor(x0 * t.w), 0, t.w - 1), bx = std::clamp((int)std::ceil(x1 * t.w), ax + 1, t.w);
    int ay = std::clamp((int)std::floor(y0 * t.h), 0, t.h - 1), by = std::clamp((int)std::ceil(y1 * t.h), ay + 1, t.h);
    double sum = 0, sq = 0;
    int    n   = 0;
    for (int y = ay; y < by; y++)
        for (int x = ax; x < bx; x++) {
            const uint32_t p = t.px[(size_t)y * t.w + x];
            const double   l = lum(((p >> 16) & 0xff) / 255.0, ((p >> 8) & 0xff) / 255.0, (p & 0xff) / 255.0);
            sum += l, sq += l * l, n++;
        }
    s.luminance = sum / n;
    s.spread    = std::sqrt(std::max(0.0, sq / n - s.luminance * s.luminance));
    return s;
}

theme::Color accent(const Thumb& t) {
    if (!t.ok()) return theme::lavender;
    // Vote by hue, in 24 slices. A pixel's vote counts for more the more colourful it is,
    // so a small bright sign beats a large grey sky.
    constexpr int BINS = 24;
    double weight[BINS] = {}, r[BINS] = {}, g[BINS] = {}, b[BINS] = {};
    for (uint32_t p : t.px) {
        const double pr = ((p >> 16) & 0xff) / 255.0, pg = ((p >> 8) & 0xff) / 255.0, pb = (p & 0xff) / 255.0;
        const double mx = std::max({pr, pg, pb}), mn = std::min({pr, pg, pb}), d = mx - mn;
        if (d < 0.08 || mx < 0.12) continue; // grey or nearly black: no hue worth naming
        double hue = mx == pr ? std::fmod((pg - pb) / d + 6, 6) : mx == pg ? (pb - pr) / d + 2 : (pr - pg) / d + 4;
        const int    bin = std::min(BINS - 1, (int)(hue / 6 * BINS));
        const double wgt = (d / mx) * d * (0.4 + mx);
        weight[bin] += wgt, r[bin] += pr * wgt, g[bin] += pg * wgt, b[bin] += pb * wgt;
    }
    int best = -1;
    for (int i = 0; i < BINS; i++)
        if (weight[i] > 0 && (best < 0 || weight[i] > weight[best])) best = i;
    if (best < 0) return theme::hex(0xcdd6f4); // a black-and-white picture: stay neutral
    return {r[best] / weight[best], g[best] / weight[best], b[best] / weight[best], 1.0};
}

theme::Color readable(const theme::Color& a, const Stats& under) {
    // Mostly white (or black) with a little of the wallpaper's own colour in it, pushed
    // far enough from the background's brightness that large text always reads clearly.
    const bool   light_text = under.luminance < 0.62;
    const double tint       = 0.22;
    const double base       = light_text ? 1.0 : 0.0;
    theme::Color c{base + (a.r - base) * tint, base + (a.g - base) * tint, base + (a.b - base) * tint, 1.0};
    const double want = light_text ? std::max(0.86, under.luminance + 0.45) : std::min(0.10, under.luminance - 0.45);
    for (int i = 0; i < 24; i++) {
        const double l = lum(c.r, c.g, c.b);
        if (light_text ? l >= std::min(want, 0.97) : l <= std::max(want, 0.03)) break;
        const double k = light_text ? 1.0 : 0.0;
        c.r += (k - c.r) * 0.2, c.g += (k - c.g) * 0.2, c.b += (k - c.b) * 0.2;
    }
    return c;
}

std::string art_path(const std::string& url) {
    if (url.rfind("file://", 0) == 0) return url.substr(7);
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return "";
    uint64_t h = 1469598103934665603ull; // FNV-1a: the name the file is kept under
    for (unsigned char c : url) h = (h ^ c) * 1099511628211ull;
    char name[32];
    snprintf(name, sizeof name, "/%016llx", (unsigned long long)h);
    return util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/art" + name;
}

} // namespace image
