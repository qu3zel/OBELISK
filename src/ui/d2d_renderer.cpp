#include "d2d_renderer.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <cmath>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#endif

namespace obk { namespace ui {

// ============================================================ palette / animation
Palette Palette::From(const ThemeColors& c) {
    Palette p;
    p.bg = Rgb(c.background);
    p.surface = Rgb(c.surface);
    p.surface2 = Rgb(c.surface2);
    p.accent = Rgb(c.accent);
    p.text = Rgb(c.text);
    p.text2 = Rgb(c.text2);
    p.border = Rgb(c.border, c.borderOpacity);
    p.dark = Luminance(c.background) < 0.5f;
    p.danger = p.dark ? Rgb(0xE5484D) : Rgb(0xC62828);
    p.success = p.dark ? Rgb(0x46A758) : Rgb(0x2E7D32);
    p.onAccent = Luminance(c.accent) > 0.55f ? Rgb(0x0B0C0F) : Rgb(0xFFFFFF);
    return p;
}

Palette StudioPalette() { return Palette::From(ThemeColors{}); }

bool Anim::Step(float dt, float speed) {
    float d = target - value;
    if (std::fabs(d) < 0.0005f) { value = target; return false; }
    value += d * (1.f - std::exp(-speed * dt));
    return true;
}

// ============================================================ factories
static ID2D1Factory* g_d2d = nullptr;
static IDWriteFactory* g_dw = nullptr;
static IWICImagingFactory* g_wic = nullptr;
static std::wstring g_fontText = L"Segoe UI", g_fontDisplay = L"Segoe UI";

bool Graphics::InitFactories() {
    if (g_d2d) return true;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_dw)))) return false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic)))) return false;
    // Prefer Segoe UI Variable (Windows 11) with graceful fallback to Segoe UI.
    IDWriteFontCollection* fc = nullptr;
    if (SUCCEEDED(g_dw->GetSystemFontCollection(&fc, FALSE)) && fc) {
        UINT32 idx; BOOL exists = FALSE;
        if (SUCCEEDED(fc->FindFamilyName(L"Segoe UI Variable Text", &idx, &exists)) && exists) g_fontText = L"Segoe UI Variable Text";
        exists = FALSE;
        if (SUCCEEDED(fc->FindFamilyName(L"Segoe UI Variable Display", &idx, &exists)) && exists) g_fontDisplay = L"Segoe UI Variable Display";
        fc->Release();
    }
    return true;
}
ID2D1Factory* Graphics::D2D() { return g_d2d; }
IDWriteFactory* Graphics::DWrite() { return g_dw; }
IWICImagingFactory* Graphics::WIC() { return g_wic; }
const wchar_t* Graphics::FontFamily(bool display) { return display ? g_fontDisplay.c_str() : g_fontText.c_str(); }

// ============================================================ images (WIC, from RAM via IWICStream)
bool Image::LoadFromMemory(const uint8_t* data, size_t size) {
    Reset();
    if (!data || !size || !Graphics::WIC()) return false;
    IWICImagingFactory* wic = Graphics::WIC();
    Com<IWICStream> stream;
    Com<IWICBitmapDecoder> dec;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> conv;
    if (FAILED(wic->CreateStream(stream.Put()))) return false;
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), (DWORD)size))) return false;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, dec.Put()))) return false;
    if (FAILED(dec->GetFrame(0, frame.Put()))) return false;
    if (FAILED(wic->CreateFormatConverter(conv.Put()))) return false;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    // Materialise now so the caller's buffer does not need to outlive us.
    if (FAILED(wic->CreateBitmapFromSource(conv.Get(), WICBitmapCacheOnLoad, wic_.Put()))) return false;
    wic_->GetSize(&w_, &h_);
    return true;
}

bool Image::LoadFromFile(const std::wstring& path) {
    std::vector<uint8_t> bytes;
    if (!ReadWholeFile(path, bytes)) { Reset(); return false; }
    return LoadFromMemory(bytes.data(), bytes.size());
}

bool Image::CreateFromBGRA(UINT w, UINT h, const uint8_t* bgra) {
    Reset();
    if (!w || !h || !bgra || !Graphics::WIC()) return false;
    IWICImagingFactory* wic = Graphics::WIC();
    if (FAILED(wic->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppPBGRA, w * 4, w * h * 4, const_cast<BYTE*>(bgra), wic_.Put())))
        return false;
    w_ = w; h_ = h;
    return true;
}

ID2D1Bitmap* Image::Get(ID2D1RenderTarget* rt, uint32_t generation) {
    if (!wic_) return nullptr;
    if (!d2d_ || gen_ != generation) {
        d2d_.Reset();
        if (FAILED(rt->CreateBitmapFromWicBitmap(wic_.Get(), nullptr, d2d_.Put()))) return nullptr;
        gen_ = generation;
    }
    return d2d_.Get();
}

// ============================================================ graphics
bool Graphics::Attach(HWND hwnd) {
    hwnd_ = hwnd;
    return InitFactories();
}

void Graphics::SetDpi(float dpi) {
    baseDpi_ = dpi > 0 ? dpi : 96.f;
    float eff = baseDpi_ * uiScale_;
    if (rt_) rt_->SetDpi(eff, eff);
    formats_.clear();
}

void Graphics::SetUiScale(float uiScale) {
    uiScale_ = std::max(0.80f, std::min(1.30f, uiScale));
    float eff = baseDpi_ * uiScale_;
    if (rt_) rt_->SetDpi(eff, eff);
    formats_.clear();
}

void Graphics::CreateTarget() {
    RECT rc; GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(std::max<LONG>(1, rc.right - rc.left), std::max<LONG>(1, rc.bottom - rc.top));
    float eff = baseDpi_ * uiScale_;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), eff, eff);
    if (FAILED(g_d2d->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(hwnd_, sz), rt_.Put()))) return;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), brush_.Put());
    ++generation_;
}

void Graphics::Resize(UINT w, UINT h) {
    if (rt_) rt_->Resize(D2D1::SizeU(std::max<UINT>(1, w), std::max<UINT>(1, h)));
}

bool Graphics::Begin() {
    if (!rt_) CreateTarget();
    if (!rt_) return false;
    rt_->BeginDraw();
    base_ = D2D1::Matrix3x2F::Identity();
    rt_->SetTransform(base_);
    layerDepth_ = 0;
    aaStack_.clear();
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    return true;
}

void Graphics::End() {
    while (layerDepth_ > 0) PopLayer();
    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        rt_.Reset();
        brush_.Reset();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

ID2D1SolidColorBrush* Graphics::Brush(D2D1_COLOR_F c) {
    brush_->SetColor(c);
    return brush_.Get();
}

IDWriteTextFormat* Graphics::Format(const TextStyle& st) {
    uint64_t key = (uint64_t)std::lround(st.size * 16.f) | ((uint64_t)st.weight << 16) | ((uint64_t)st.align << 28) |
                   ((uint64_t)st.valign << 31) | ((uint64_t)st.wrap << 34) | ((uint64_t)st.ellipsis << 35) | ((uint64_t)st.display << 36);
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second.Get();
    Com<IDWriteTextFormat> f;
    g_dw->CreateTextFormat(FontFamily(st.display), nullptr, st.weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                           st.size, L"tr-tr", f.Put());
    if (!f) return nullptr;
    f->SetTextAlignment(st.align == TextAlign::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                        : st.align == TextAlign::Trailing ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(st.valign == ParaAlign::Middle ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                             : st.valign == ParaAlign::Bottom ? DWRITE_PARAGRAPH_ALIGNMENT_FAR : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    f->SetWordWrapping(st.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (st.ellipsis) {
        Com<IDWriteInlineObject> sign;
        g_dw->CreateEllipsisTrimmingSign(f.Get(), sign.Put());
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        f->SetTrimming(&trim, sign.Get());
    }
    formats_[key] = f;
    return f.Get();
}

void Graphics::Clear(D2D1_COLOR_F c) { rt_->Clear(c); }
void Graphics::FillRect(const D2D1_RECT_F& r, D2D1_COLOR_F c) { rt_->FillRectangle(r, Brush(c)); }
void Graphics::StrokeRect(const D2D1_RECT_F& r, D2D1_COLOR_F c, float w) {
    rt_->DrawRectangle(Inset(r, w / 2, w / 2), Brush(c), w);
}
void Graphics::FillRound(const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c) {
    if (rad <= 0.01f) { FillRect(r, c); return; }
    rt_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), Brush(c));
}
void Graphics::StrokeRound(const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c, float w) {
    D2D1_RECT_F ri = Inset(r, w / 2, w / 2);
    if (rad <= 0.01f) { rt_->DrawRectangle(ri, Brush(c), w); return; }
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(ri, rad, rad), Brush(c), w);
}
void Graphics::Line(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float w) {
    rt_->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), Brush(c), w);
}
void Graphics::FillCircle(float cx, float cy, float r, D2D1_COLOR_F c) {
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), Brush(c));
}
void Graphics::StrokeCircle(float cx, float cy, float r, D2D1_COLOR_F c, float w) {
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), Brush(c), w);
}

void Graphics::FillGradient(const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c0, D2D1_COLOR_F c1, bool vertical) {
    D2D1_GRADIENT_STOP stops[2] = {{0.f, c0}, {1.f, c1}};
    Com<ID2D1GradientStopCollection> coll;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, coll.Put()))) return;
    Com<ID2D1LinearGradientBrush> br;
    D2D1_POINT_2F a = D2D1::Point2F(r.left, r.top);
    D2D1_POINT_2F b = vertical ? D2D1::Point2F(r.left, r.bottom) : D2D1::Point2F(r.right, r.top);
    if (FAILED(rt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(a, b), coll.Get(), br.Put()))) return;
    if (rad > 0.01f) rt_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br.Get());
    else rt_->FillRectangle(r, br.Get());
}

void Graphics::RadialGlow(float cx, float cy, float rx, float ry, D2D1_COLOR_F c) {
    D2D1_GRADIENT_STOP stops[2] = {{0.f, c}, {1.f, WithAlpha(c, 0.f)}};
    Com<ID2D1GradientStopCollection> coll;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 2, coll.Put()))) return;
    Com<ID2D1RadialGradientBrush> br;
    if (FAILED(rt_->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry), coll.Get(), br.Put()))) return;
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), br.Get());
}

void Graphics::Vignette(const D2D1_RECT_F& r, D2D1_COLOR_F edgeColor, float strength) {
    if (strength <= 0.005f) return;
    D2D1_GRADIENT_STOP stops[3] = {
        {0.0f, WithAlpha(edgeColor, strength * 0.25f)},
        {0.55f, WithAlpha(edgeColor, strength * 0.55f)},
        {1.0f, WithAlpha(edgeColor, std::min(1.f, strength * 0.95f))}};
    Com<ID2D1GradientStopCollection> coll;
    if (FAILED(rt_->CreateGradientStopCollection(stops, 3, coll.Put()))) return;
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    float rx = RW(r) * 0.68f, ry = RH(r) * 0.68f;
    Com<ID2D1RadialGradientBrush> br;
    if (FAILED(rt_->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry), coll.Get(), br.Put()))) return;
    rt_->FillRectangle(r, br.Get());
}

void Graphics::Shadow(const D2D1_RECT_F& r, float rad, float spread, float strength) {
    const int layers = 8;
    for (int i = layers; i >= 1; --i) {
        float t = (float)i / layers;
        float grow = spread * t;
        D2D1_RECT_F rr = D2D1::RectF(r.left - grow, r.top - grow + spread * 0.25f, r.right + grow, r.bottom + grow + spread * 0.35f);
        FillRound(rr, rad + grow, D2D1::ColorF(0, 0, 0, strength * (1.f - t) * 0.22f));
    }
}

void Graphics::Polyline(const D2D1_POINT_2F* pts, int count, D2D1_COLOR_F c, float width) {
    if (count < 2) return;
    Com<ID2D1PathGeometry> geo;
    if (FAILED(g_d2d->CreatePathGeometry(geo.Put()))) return;
    Com<ID2D1GeometrySink> sink;
    geo->Open(sink.Put());
    sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
    for (int i = 1; i < count; ++i) sink->AddLine(pts[i]);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    Com<ID2D1StrokeStyle> style;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    g_d2d->CreateStrokeStyle(sp, nullptr, 0, style.Put());
    rt_->DrawGeometry(geo.Get(), Brush(c), width, style.Get());
}

void Graphics::FillPolygon(const D2D1_POINT_2F* pts, int count, D2D1_COLOR_F c) {
    if (count < 3) return;
    Com<ID2D1PathGeometry> geo;
    if (FAILED(g_d2d->CreatePathGeometry(geo.Put()))) return;
    Com<ID2D1GeometrySink> sink;
    geo->Open(sink.Put());
    sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i < count; ++i) sink->AddLine(pts[i]);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    rt_->FillGeometry(geo.Get(), Brush(c));
}

void Graphics::SpotlightScrim(const D2D1_RECT_F& fullRect, const D2D1_RECT_F& holeRect, float holeRadius, D2D1_COLOR_F scrimColor) {
    Com<ID2D1RectangleGeometry> outer;
    Com<ID2D1RoundedRectangleGeometry> hole;
    Com<ID2D1PathGeometry> combined;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(g_d2d->CreateRectangleGeometry(fullRect, outer.Put()))) return;
    if (FAILED(g_d2d->CreateRoundedRectangleGeometry(D2D1::RoundedRect(holeRect, holeRadius, holeRadius), hole.Put()))) return;
    if (FAILED(g_d2d->CreatePathGeometry(combined.Put()))) return;
    if (FAILED(combined->Open(sink.Put()))) return;
    if (SUCCEEDED(outer->CombineWithGeometry(hole.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.Get()))) {
        sink->Close();
        rt_->FillGeometry(combined.Get(), Brush(scrimColor));
    }
}

void Graphics::DashedArrow(D2D1_POINT_2F start, D2D1_POINT_2F ctrl, D2D1_POINT_2F tip, D2D1_COLOR_F c, float width, float dashOffset) {
    float tx = tip.x - ctrl.x, ty = tip.y - ctrl.y;
    float len = std::hypot(tx, ty);
    if (len < 1.f) { tx = tip.x - start.x; ty = tip.y - start.y; len = std::max(1.f, std::hypot(tx, ty)); }
    tx /= len; ty /= len;
    // Stop shaft slightly behind the arrowhead base so dashes don't poke past the tip.
    D2D1_POINT_2F shaftEnd = D2D1::Point2F(tip.x - tx * 10.f, tip.y - ty * 10.f);

    Com<ID2D1PathGeometry> geo;
    Com<ID2D1GeometrySink> sink;
    if (SUCCEEDED(g_d2d->CreatePathGeometry(geo.Put())) && SUCCEEDED(geo->Open(sink.Put()))) {
        sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(ctrl, shaftEnd));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();

        const float dashes[2] = {4.2f, 3.2f};
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_CUSTOM, dashOffset);
        Com<ID2D1StrokeStyle> style;
        if (SUCCEEDED(g_d2d->CreateStrokeStyle(sp, dashes, 2, style.Put())))
            rt_->DrawGeometry(geo.Get(), Brush(c), width, style.Get());
    }

    // Crisp filled arrowhead aligned to the tangent at `tip`
    float px = -ty, py = tx;
    const float headLen = 11.5f, headHalf = 5.2f;
    D2D1_POINT_2F head[3] = {
        tip,
        D2D1::Point2F(tip.x - tx * headLen + px * headHalf, tip.y - ty * headLen + py * headHalf),
        D2D1::Point2F(tip.x - tx * headLen - px * headHalf, tip.y - ty * headLen - py * headHalf)
    };
    FillPolygon(head, 3, c);
}

void DrawObeliskLogo(Graphics& g, const D2D1_RECT_F& r, const Palette& pal, bool framed) {
    float side = std::min(RW(r), RH(r));
    float cx = (r.left + r.right) * 0.5f, cy = (r.top + r.bottom) * 0.5f;
    float half = side * 0.5f;
    if (framed) {
        D2D1_RECT_F sq = Rect(cx - half, cy - half, side, side);
        float rad = side * 0.24f;
        g.FillGradient(sq, rad, Mix(pal.surface2, pal.bg, 0.2f), pal.bg, true);
        g.RadialGlow(cx, cy - side * 0.06f, side * 0.42f, side * 0.42f, WithAlpha(pal.accent, 0.22f));
        g.StrokeRound(Inset(sq, side * 0.07f, side * 0.07f), rad * 0.72f, WithAlpha(pal.accent, 0.58f), std::max(0.8f, side * 0.028f));
        g.StrokeRound(sq, rad, WithAlpha(pal.accent, 0.26f), 0.9f);
    }
    auto pt = [&](float nx, float ny) { return D2D1::Point2F(cx + nx * half, cy + ny * half); };
    float sc = framed ? 0.96f : 1.12f;
    auto p = [&](float nx, float ny) { return pt(nx * sc, ny * sc); };

    D2D1_COLOR_F lightCap = Mix(pal.accent, Rgb(0xFFFFFF), pal.dark ? 0.52f : 0.25f);
    D2D1_COLOR_F litFacet = Mix(pal.accent, Rgb(0xFFFFFF), pal.dark ? 0.16f : 0.05f);
    D2D1_COLOR_F midFacet = Mix(pal.accent, Rgb(0x000000), pal.dark ? 0.28f : 0.18f);
    D2D1_COLOR_F darkFacet = Mix(pal.accent, Rgb(0x000000), pal.dark ? 0.46f : 0.34f);

    D2D1_POINT_2F lCap[3] = {p(0.f, -0.68f), p(-0.17f, -0.42f), p(0.f, -0.36f)};
    D2D1_POINT_2F rCap[3] = {p(0.f, -0.68f), p(0.f, -0.36f), p(0.17f, -0.42f)};
    D2D1_POINT_2F lSh[4]  = {p(-0.17f, -0.42f), p(0.f, -0.36f), p(0.f, 0.56f), p(-0.24f, 0.56f)};
    D2D1_POINT_2F rSh[4]  = {p(0.f, -0.36f), p(0.17f, -0.42f), p(0.24f, 0.56f), p(0.f, 0.56f)};

    g.FillPolygon(lSh, 4, litFacet);
    g.FillPolygon(rSh, 4, darkFacet);
    g.FillPolygon(lCap, 3, lightCap);
    g.FillPolygon(rCap, 3, midFacet);

    // Center highlight ridge & stepped plinth
    float lw = std::max(0.8f, side * 0.025f);
    g.Line(p(0.f, -0.68f).x, p(0.f, -0.68f).y, p(0.f, 0.56f).x, p(0.f, 0.56f).y, WithAlpha(lightCap, 0.7f), lw);
    D2D1_RECT_F pl1 = D2D1::RectF(p(-0.34f, 0.58f).x, p(-0.34f, 0.58f).y, p(0.34f, 0.65f).x, p(0.34f, 0.65f).y);
    g.FillRound(pl1, std::max(1.f, side * 0.02f), litFacet);
    D2D1_RECT_F pl2 = D2D1::RectF(p(-0.46f, 0.67f).x, p(-0.46f, 0.67f).y, p(0.46f, 0.72f).x, p(0.46f, 0.72f).y);
    g.FillRound(pl2, std::max(1.f, side * 0.015f), WithAlpha(pal.accent, 0.72f));

    // Apex subtle gleam
    D2D1_POINT_2F apex = p(0.f, -0.68f);
    g.RadialGlow(apex.x, apex.y, side * 0.16f, side * 0.16f, WithAlpha(lightCap, 0.65f));
}

void Graphics::Text(const std::wstring& s, const D2D1_RECT_F& r, D2D1_COLOR_F c, const TextStyle& st) {
    if (s.empty()) return;
    IDWriteTextFormat* f = Format(st);
    if (!f) return;
    rt_->DrawText(s.c_str(), (UINT32)s.size(), f, r, Brush(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

D2D1_SIZE_F Graphics::Measure(const std::wstring& s, const TextStyle& st, float maxWidth) {
    TextStyle m = st;
    m.ellipsis = false;
    IDWriteTextFormat* f = Format(m);
    Com<IDWriteTextLayout> layout;
    if (!f || FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, maxWidth, 10000.f, layout.Put())))
        return D2D1::SizeF(0, 0);
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    return D2D1::SizeF(tm.widthIncludingTrailingWhitespace, tm.height);
}

void Graphics::DrawImageCover(Image& img, const D2D1_RECT_F& r, float opacity, float radius) {
    ID2D1Bitmap* bmp = img.Get(rt_.Get(), generation_);
    if (!bmp) return;
    float iw = (float)img.Width(), ih = (float)img.Height();
    float rw = RW(r), rh = RH(r);
    if (iw <= 0 || ih <= 0 || rw <= 0 || rh <= 0) return;
    float s = std::max(rw / iw, rh / ih);
    float sw = rw / s, sh = rh / s;
    D2D1_RECT_F src = D2D1::RectF((iw - sw) / 2, (ih - sh) / 2, (iw + sw) / 2, (ih + sh) / 2);
    if (radius > 0.01f) PushLayer(r, 1.f, radius);
    rt_->DrawBitmap(bmp, r, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
    if (radius > 0.01f) PopLayer();
}

void Graphics::DrawImageStretch(Image& img, const D2D1_RECT_F& r, float opacity, float radius) {
    ID2D1Bitmap* bmp = img.Get(rt_.Get(), generation_);
    if (!bmp) return;
    if (radius > 0.01f) PushLayer(r, 1.f, radius);
    rt_->DrawBitmap(bmp, r, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    if (radius > 0.01f) PopLayer();
}

void Graphics::DrawImageFit(Image& img, const D2D1_RECT_F& r, float opacity) {
    ID2D1Bitmap* bmp = img.Get(rt_.Get(), generation_);
    if (!bmp) return;
    float iw = (float)img.Width(), ih = (float)img.Height();
    if (iw <= 0 || ih <= 0) return;
    float s = std::min(RW(r) / iw, RH(r) / ih);
    float w = iw * s, h = ih * s;
    float x = r.left + (RW(r) - w) / 2, y = r.top + (RH(r) - h) / 2;
    rt_->DrawBitmap(bmp, D2D1::RectF(x, y, x + w, y + h), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Graphics::PushClip(const D2D1_RECT_F& r) { rt_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
void Graphics::PopClip() { rt_->PopAxisAlignedClip(); }

void Graphics::PushLayer(const D2D1_RECT_F& bounds, float opacity, float radius) {
    Com<ID2D1RoundedRectangleGeometry> geo;
    if (radius > 0.01f) g_d2d->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds, radius, radius), geo.Put());
    // ClearType on a transparent D2D layer corrupts dark text on light backgrounds unless initialized
    // from the underlying target (for opaque layers) or rendered with Grayscale AA (for fade layers).
    aaStack_.push_back(rt_->GetTextAntialiasMode());
    D2D1_LAYER_OPTIONS opts = D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE;
    if (opacity < 0.999f) {
        opts = D2D1_LAYER_OPTIONS_NONE;
        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(bounds, geo.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                     D2D1::IdentityMatrix(), opacity, nullptr, opts);
    rt_->PushLayer(lp, nullptr);
    ++layerDepth_;
}

void Graphics::PopLayer() {
    if (layerDepth_ <= 0) return;
    rt_->PopLayer();
    --layerDepth_;
    if (!aaStack_.empty()) {
        rt_->SetTextAntialiasMode(aaStack_.back());
        aaStack_.pop_back();
    }
}

// ============================================================ frameless window
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
static const DWORD kDwmWindowCornerPreference = 33;
static const DWORD kDwmBorderColor = 34;
static const DWORD kDwmCornerRound = 2;
static const UINT_PTR kAnimTimer = 0x0B1;

typedef UINT(WINAPI* PfnGetDpiForWindow)(HWND);
static UINT WindowDpi(HWND h) {
    static PfnGetDpiForWindow fn = reinterpret_cast<PfnGetDpiForWindow>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (fn) return fn(h);
    HDC dc = GetDC(h);
    UINT d = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(h, dc);
    return d ? d : 96;
}

FramelessWindow::~FramelessWindow() {
    if (hwnd_) { SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0); DestroyWindow(hwnd_); }
}

bool FramelessWindow::Create(const std::wstring& title, int dipW, int dipH, bool resizable, HICON icon, HWND owner, bool modal, float uiScale) {
    resizable_ = resizable;
    isModal_ = modal;
    modalDone_ = false;
    if (modal) { showMinimize_ = false; showMaximize_ = false; }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = &FramelessWindow::WndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"ObeliskFramelessWindow";
        wc.hIcon = icon;
        wc.hIconSm = icon;
        if (!RegisterClassExW(&wc)) return false;
        registered = true;
    }
    DWORD style = WS_POPUP | WS_THICKFRAME | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    if (!modal) style |= WS_MINIMIZEBOX;
    if (resizable) style |= WS_MAXIMIZEBOX;
    DWORD exStyle = modal ? WS_EX_DLGMODALFRAME : WS_EX_APPWINDOW;
    hwnd_ = CreateWindowExW(exStyle, L"ObeliskFramelessWindow", title.c_str(), style,
                            CW_USEDEFAULT, CW_USEDEFAULT, dipW, dipH, owner, nullptr, inst, this);
    if (!hwnd_) return false;
    if (icon) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, (LPARAM)icon);
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, (LPARAM)icon);
    }
    gfx_.Attach(hwnd_);
    float dpi = (float)WindowDpi(hwnd_);
    gfx_.SetDpi(dpi);
    gfx_.SetUiScale(uiScale);

    // Size in DIPs (clamped to monitor work area), centred over owner or monitor work area.
    float effScale = modal ? gfx_.Scale() : (dpi / 96.f);
    HMONITOR mon = MonitorFromWindow(owner ? owner : hwnd_, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    int workW = mi.rcWork.right - mi.rcWork.left, workH = mi.rcWork.bottom - mi.rcWork.top;
    int pw = std::min<int>(workW - 16, (int)std::lround(dipW * effScale));
    int ph = std::min<int>(workH - 16, (int)std::lround(dipH * effScale));
    int x = mi.rcWork.left + (workW - pw) / 2;
    int y = mi.rcWork.top + (workH - ph) / 2;
    if (owner && IsWindow(owner) && IsWindowVisible(owner)) {
        RECT orc{}; GetWindowRect(owner, &orc);
        x = (orc.left + orc.right - pw) / 2;
        y = (orc.top + orc.bottom - ph) / 2;
        x = std::max<int>(mi.rcWork.left + 8, std::min<int>(mi.rcWork.right - pw - 8, x));
        y = std::max<int>(mi.rcWork.top + 8, std::min<int>(mi.rcWork.bottom - ph - 8, y));
    }
    SetWindowPos(hwnd_, nullptr, x, y, pw, ph, SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);

    MARGINS m{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd_, &m);
    DWORD corner = kDwmCornerRound;
    DwmSetWindowAttribute(hwnd_, kDwmWindowCornerPreference, &corner, sizeof corner);
    return true;
}

void FramelessWindow::SetUiScale(float uiScale) {
    gfx_.SetUiScale(uiScale);
    OnDpiChanged(gfx_.Scale());
    Invalidate();
}

void FramelessWindow::RunModalLoop(HWND owner) {
    modalOwner_ = owner;
    if (owner && IsWindow(owner)) EnableWindow(owner, FALSE);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    SetForegroundWindow(hwnd_);
    MSG msg;
    while (!modalDone_) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) {
            if (r == 0) PostQuitMessage((int)msg.wParam);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd != hwnd_) {
            PostMessageW(hwnd_, WM_KEYDOWN, VK_RETURN, msg.lParam);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (owner && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
    modalOwner_ = nullptr;
}

void FramelessWindow::ApplyDwmTheme(bool dark, uint32_t borderRgb) {
    BOOL d = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &d, sizeof d);
    COLORREF c = RGB((borderRgb >> 16) & 0xFF, (borderRgb >> 8) & 0xFF, borderRgb & 0xFF);
    DwmSetWindowAttribute(hwnd_, kDwmBorderColor, &c, sizeof c);
}

int FramelessWindow::RunMessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB) {
            // allow Tab navigation between native child edits
            if (IsDialogMessageW(hwnd_, &msg)) continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}

D2D1_SIZE_F FramelessWindow::ClientDip() const {
    RECT rc; GetClientRect(hwnd_, &rc);
    float s = gfx_.Scale();
    return D2D1::SizeF((rc.right - rc.left) / s, (rc.bottom - rc.top) / s);
}

void FramelessWindow::RequestAnimation() {
    if (animating_ || !hwnd_) return;
    animating_ = true;
    QueryPerformanceCounter(&lastTick_);
    SetTimer(hwnd_, kAnimTimer, 15, nullptr);
}

bool FramelessWindow::IsCaptionArea(float, float y) { return y < captionHeight_; }

D2D1_RECT_F FramelessWindow::CaptionButtonRect(int idx, float w) const {
    // idx: 3 close (rightmost), 2 maximize, 1 minimize
    const float bw = 46.f, bh = 32.f;
    int slot = (idx == 3) ? 0 : (idx == 2 ? 1 : (showMaximize_ ? 2 : 1));
    return Rect(w - bw * (slot + 1), 0, bw, bh);
}

int FramelessWindow::CaptionButtonAt(float x, float y) const {
    float w = ClientDip().width;
    for (int i = 1; i <= 3; ++i) {
        if (i == 1 && !showMinimize_) continue;
        if (i == 2 && !showMaximize_) continue;
        if (Contains(CaptionButtonRect(i, w), x, y)) return i;
    }
    return 0;
}

void FramelessWindow::PaintCaptionButtons(Graphics& g, const Palette& pal, float w) {
    for (int i = 1; i <= 3; ++i) {
        if (i == 1 && !showMinimize_) continue;
        if (i == 2 && !showMaximize_) continue;
        D2D1_RECT_F r = CaptionButtonRect(i, w);
        float h = btnAnim_[i].value;
        if (h > 0.01f) {
            D2D1_COLOR_F bg = (i == 3) ? Rgb(0xC42B1C, h) : WithAlpha(pal.text, 0.08f * h);
            g.FillRect(r, bg);
        }
        D2D1_COLOR_F fg = (i == 3 && h > 0.5f) ? Rgb(0xFFFFFF) : WithAlpha(pal.text, 0.75f + 0.25f * h);
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        if (i == 1) g.Line(cx - 5, cy, cx + 5, cy, fg, 1.f);
        else if (i == 2) {
            if (IsZoomed(hwnd_)) { g.StrokeRect(Rect(cx - 3, cy - 5, 8, 8), fg, 1.f); g.FillRect(Rect(cx - 5, cy - 3, 8, 8), WithAlpha(pal.bg, 1)); g.StrokeRect(Rect(cx - 5, cy - 3, 8, 8), fg, 1.f); }
            else g.StrokeRect(Rect(cx - 5, cy - 5, 10, 10), fg, 1.f);
        } else {
            g.Line(cx - 5, cy - 5, cx + 5, cy + 5, fg, 1.f);
            g.Line(cx + 5, cy - 5, cx - 5, cy + 5, fg, 1.f);
        }
    }
}

LRESULT CALLBACK FramelessWindow::WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    FramelessWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<FramelessWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        self->hwnd_ = h;
    } else {
        self = reinterpret_cast<FramelessWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(h, msg, wp, lp);
    return self->Handle(msg, wp, lp);
}

LRESULT FramelessWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    bool handled = false;
    LRESULT r = OnMessage(msg, wp, lp, handled);
    if (handled) return r;
    float s = gfx_.Scale();

    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp) {
                if (IsZoomed(hwnd_)) {
                    // When maximised the window extends past the monitor by the frame size: compensate.
                    NCCALCSIZE_PARAMS* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                    int f = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                    p->rgrc[0].left += f; p->rgrc[0].right -= f;
                    p->rgrc[0].top += f; p->rgrc[0].bottom -= f;
                }
                return 0;
            }
            break;
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            RECT rc; GetClientRect(hwnd_, &rc);
            if (resizable_ && !IsZoomed(hwnd_)) {
                int b = (int)(6 * s);
                bool L = pt.x < b, R = pt.x >= rc.right - b, T = pt.y < b, B = pt.y >= rc.bottom - b;
                if (T && L) return HTTOPLEFT;
                if (T && R) return HTTOPRIGHT;
                if (B && L) return HTBOTTOMLEFT;
                if (B && R) return HTBOTTOMRIGHT;
                if (L) return HTLEFT;
                if (R) return HTRIGHT;
                if (T) return HTTOP;
                if (B) return HTBOTTOM;
            }
            float x = pt.x / s, y = pt.y / s;
            if (CaptionButtonAt(x, y)) return HTCLIENT;
            if (IsCaptionArea(x, y)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_GETMINMAXINFO: {
            if (resizable_) {
                MINMAXINFO* mm = reinterpret_cast<MINMAXINFO*>(lp);
                MONITORINFO mi{sizeof mi};
                GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi);
                LONG maxMinW = (LONG)((mi.rcWork.right - mi.rcWork.left) * 0.85f);
                LONG maxMinH = (LONG)((mi.rcWork.bottom - mi.rcWork.top) * 0.85f);
                mm->ptMinTrackSize.x = std::min<LONG>(maxMinW, (LONG)(minSize_.width * s));
                mm->ptMinTrackSize.y = std::min<LONG>(maxMinH, (LONG)(minSize_.height * s));
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            if (gfx_.Begin()) {
                D2D1_SIZE_F sz = ClientDip();
                OnPaint(gfx_, sz.width, sz.height);
                gfx_.End();
            }
            EndPaint(hwnd_, &ps);
            OnAfterPaint();
            return 0;
        }
        case WM_SIZE: {
            if (wp != SIZE_MINIMIZED) {
                gfx_.Resize(LOWORD(lp), HIWORD(lp));
                D2D1_SIZE_F sz = ClientDip();
                OnResize(sz.width, sz.height);
                Invalidate();
            }
            return 0;
        }
        case WM_DPICHANGED: {
            gfx_.SetDpi((float)HIWORD(wp));
            OnDpiChanged(gfx_.Scale());
            RECT* nr = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, nr->left, nr->top, nr->right - nr->left, nr->bottom - nr->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd_, &pt);
                float x = pt.x / s, y = pt.y / s;
                bool hand = !CaptionButtonAt(x, y) && IsHandCursor(x, y);
                SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_TIMER:
            if (wp == kAnimTimer) {
                LARGE_INTEGER now, freq;
                QueryPerformanceCounter(&now);
                QueryPerformanceFrequency(&freq);
                float dt = (float)(now.QuadPart - lastTick_.QuadPart) / (float)freq.QuadPart;
                lastTick_ = now;
                if (dt > 0.05f) dt = 0.05f;
                bool more = false;
                for (int i = 1; i <= 3; ++i) more |= btnAnim_[i].Step(dt, 18.f);
                more |= OnAnimate(dt);
                if (!hwnd_) return 0;
                Invalidate();
                if (!more) { KillTimer(hwnd_, kAnimTimer); animating_ = false; }
                return 0;
            }
            break;
        case WM_MOUSEMOVE: {
            if (!tracking_) {
                TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                tracking_ = true;
            }
            float x = GET_X_LPARAM(lp) / s, y = GET_Y_LPARAM(lp) / s;
            int hb = CaptionButtonAt(x, y);
            if (hb != hoverBtn_) {
                hoverBtn_ = hb;
                for (int i = 1; i <= 3; ++i) btnAnim_[i].target = (i == hb) ? 1.f : 0.f;
                RequestAnimation();
            }
            OnMouseMove(x, y);
            return 0;
        }
        case WM_MOUSELEAVE:
            tracking_ = false;
            hoverBtn_ = 0;
            for (int i = 1; i <= 3; ++i) btnAnim_[i].target = 0;
            RequestAnimation();
            OnMouseLeave();
            return 0;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            SetFocus(hwnd_);
            SetCapture(hwnd_);
            float x = GET_X_LPARAM(lp) / s, y = GET_Y_LPARAM(lp) / s;
            pressBtn_ = CaptionButtonAt(x, y);
            if (!pressBtn_) OnMouseDown(x, y);
            return 0;
        }
        case WM_LBUTTONUP: {
            releasingCapture_ = true;
            ReleaseCapture();
            releasingCapture_ = false;
            float x = GET_X_LPARAM(lp) / s, y = GET_Y_LPARAM(lp) / s;
            int b = CaptionButtonAt(x, y);
            if (pressBtn_ && b == pressBtn_) {
                pressBtn_ = 0;
                if (b == 1) ShowWindow(hwnd_, SW_MINIMIZE);
                else if (b == 2) ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
                else if (b == 3) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                return 0;
            }
            pressBtn_ = 0;
            OnMouseUp(x, y);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (!releasingCapture_) {
                pressBtn_ = 0;
                OnCaptureLost();
            }
            return 0;
        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            OnMouseWheel(pt.x / s, pt.y / s, (float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA);
            return 0;
        }
        case WM_DROPFILES: {
            HDROP hd = reinterpret_cast<HDROP>(wp);
            POINT pt{};
            DragQueryPoint(hd, &pt);
            OnDropFiles(hd, pt.x / s, pt.y / s);
            DragFinish(hd);
            return 0;
        }
        case WM_CLOSE:
            if (OnCloseRequest()) DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, kAnimTimer);
            if (isModal_) {
                if (modalOwner_ && IsWindow(modalOwner_)) EnableWindow(modalOwner_, TRUE);
                modalDone_ = true;
            } else {
                PostQuitMessage(0);
            }
            return 0;
        case WM_NCDESTROY: {
            HWND h = hwnd_;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            return DefWindowProcW(h, msg, wp, lp);
        }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}} // namespace obk::ui
