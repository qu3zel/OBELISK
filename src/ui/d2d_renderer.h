// OBELISK — Direct2D / DirectWrite / WIC rendering engine, theme palette, animation helpers
// and the frameless DWM window base shared by Studio and Installer.
#pragma once
#include "../core/common.h"
#include "../core/manifest.h"
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wincodec.h>
#include <shellapi.h>
#include <map>
#include <functional>

namespace obk { namespace ui {

template <class T> inline void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// Minimal intrusive COM pointer.
template <class T> class Com {
public:
    Com() = default;
    ~Com() { SafeRelease(p_); }
    Com(const Com& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    Com& operator=(const Com& o) { if (this != &o) { SafeRelease(p_); p_ = o.p_; if (p_) p_->AddRef(); } return *this; }
    T* operator->() const { return p_; }
    T* Get() const { return p_; }
    T** Put() { SafeRelease(p_); return &p_; }
    explicit operator bool() const { return p_ != nullptr; }
    void Reset() { SafeRelease(p_); }
private:
    T* p_ = nullptr;
};

inline D2D1_COLOR_F Rgb(uint32_t rgb, float a = 1.f) {
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
}
inline D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) { c.a = a; return c; }
inline D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}
inline float Luminance(uint32_t rgb) {
    return (0.299f * ((rgb >> 16) & 0xFF) + 0.587f * ((rgb >> 8) & 0xFF) + 0.114f * (rgb & 0xFF)) / 255.f;
}

inline D2D1_RECT_F Rect(float x, float y, float w, float h) { return D2D1::RectF(x, y, x + w, y + h); }
inline D2D1_RECT_F Inset(D2D1_RECT_F r, float dx, float dy) { return D2D1::RectF(r.left + dx, r.top + dy, r.right - dx, r.bottom - dy); }
inline float RW(const D2D1_RECT_F& r) { return r.right - r.left; }
inline float RH(const D2D1_RECT_F& r) { return r.bottom - r.top; }
inline bool Contains(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

// Palette resolved from a ThemeConfig (D2D colors).
struct Palette {
    D2D1_COLOR_F bg, surface, surface2, accent, text, text2, border, danger, success, onAccent;
    bool dark = true;
    static Palette From(const ThemeColors& c);
};
Palette StudioPalette();   // Noir Atelier

// Critically damped-ish exponential animation value.
struct Anim {
    float value = 0, target = 0;
    void Set(float v) { value = target = v; }
    // returns true while still moving
    bool Step(float dt, float speed = 14.f);
};

enum class TextAlign { Leading, Center, Trailing };
enum class ParaAlign { Top, Middle, Bottom };

struct TextStyle {
    float size = 13.f;
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
    TextAlign align = TextAlign::Leading;
    ParaAlign valign = ParaAlign::Middle;
    bool wrap = false;
    bool ellipsis = true;
    bool display = false;   // use the "Display" optical family for large titles
};

// Decoded image kept device-independent (IWICBitmap) and lazily uploaded per render target.
class Image {
public:
    bool LoadFromMemory(const uint8_t* data, size_t size);
    bool LoadFromFile(const std::wstring& path);
    bool CreateFromBGRA(UINT w, UINT h, const uint8_t* bgra);
    bool Valid() const { return (bool)wic_; }
    void Reset() { wic_.Reset(); d2d_.Reset(); gen_ = 0; }
    UINT Width() const { return w_; }
    UINT Height() const { return h_; }
    ID2D1Bitmap* Get(ID2D1RenderTarget* rt, uint32_t generation);
private:
    Com<IWICBitmap> wic_;
    Com<ID2D1Bitmap> d2d_;
    uint32_t gen_ = 0;
    UINT w_ = 0, h_ = 0;
};

class Graphics {
public:
    static bool InitFactories();
    static ID2D1Factory* D2D();
    static IDWriteFactory* DWrite();
    static IWICImagingFactory* WIC();
    static const wchar_t* FontFamily(bool display);

    bool Attach(HWND hwnd);
    void Resize(UINT pxW, UINT pxH);
    void SetDpi(float dpi);
    void SetUiScale(float uiScale);
    float UiScale() const { return uiScale_; }
    float Scale() const { return (baseDpi_ * uiScale_) / 96.f; }
    bool Begin();
    void End();
    ID2D1HwndRenderTarget* RT() const { return rt_.Get(); }
    uint32_t Generation() const { return generation_; }

    // primitives (all coordinates in DIPs)
    void Clear(D2D1_COLOR_F c);
    void FillRect(const D2D1_RECT_F& r, D2D1_COLOR_F c);
    void FillRound(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c);
    void StrokeRound(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c, float width = 1.f);
    void StrokeRect(const D2D1_RECT_F& r, D2D1_COLOR_F c, float width = 1.f);
    void Line(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float width = 1.f);
    void FillCircle(float cx, float cy, float r, D2D1_COLOR_F c);
    void StrokeCircle(float cx, float cy, float r, D2D1_COLOR_F c, float width = 1.f);
    void FillGradient(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c0, D2D1_COLOR_F c1, bool vertical);
    void RadialGlow(float cx, float cy, float rx, float ry, D2D1_COLOR_F c);
    void Vignette(const D2D1_RECT_F& r, D2D1_COLOR_F edgeColor, float strength);
    void Shadow(const D2D1_RECT_F& r, float radius, float spread, float strength);
    void Polyline(const D2D1_POINT_2F* pts, int count, D2D1_COLOR_F c, float width);
    void FillPolygon(const D2D1_POINT_2F* pts, int count, D2D1_COLOR_F c);
    void SpotlightScrim(const D2D1_RECT_F& fullRect, const D2D1_RECT_F& holeRect, float holeRadius, D2D1_COLOR_F scrimColor);
    void DashedArrow(D2D1_POINT_2F start, D2D1_POINT_2F ctrl, D2D1_POINT_2F tip, D2D1_COLOR_F c, float width, float dashOffset);
    void Text(const std::wstring& s, const D2D1_RECT_F& r, D2D1_COLOR_F c, const TextStyle& st);
    D2D1_SIZE_F Measure(const std::wstring& s, const TextStyle& st, float maxWidth = 10000.f);
    void DrawImageCover(Image& img, const D2D1_RECT_F& r, float opacity, float radius = 0);
    void DrawImageStretch(Image& img, const D2D1_RECT_F& r, float opacity, float radius = 0);
    void DrawImageFit(Image& img, const D2D1_RECT_F& r, float opacity);

    void PushClip(const D2D1_RECT_F& r);
    void PopClip();
    void PushLayer(const D2D1_RECT_F& bounds, float opacity, float radius = 0);
    void PopLayer();
    void SetTransform(const D2D1_MATRIX_3X2_F& m) { rt_->SetTransform(m * base_); }
    // Base transform composed under every SetTransform (used to scale the Studio live preview).
    void SetBaseTransform(const D2D1_MATRIX_3X2_F& m) { base_ = m; rt_->SetTransform(m); }

    ID2D1SolidColorBrush* Brush(D2D1_COLOR_F c);
    IDWriteTextFormat* Format(const TextStyle& st);

private:
    void CreateTarget();
    HWND hwnd_ = nullptr;
    float baseDpi_ = 96.f;
    float uiScale_ = 1.f;
    Com<ID2D1HwndRenderTarget> rt_;
    Com<ID2D1SolidColorBrush> brush_;
    std::map<uint64_t, Com<IDWriteTextFormat>> formats_;
    uint32_t generation_ = 1;
    int layerDepth_ = 0;
    std::vector<D2D1_TEXT_ANTIALIAS_MODE> aaStack_;
    D2D1_MATRIX_3X2_F base_ = D2D1::Matrix3x2F::Identity();
};

// Draws the faceted OBELISK monolith emblem (matching res/obelisk.ico).
void DrawObeliskLogo(Graphics& g, const D2D1_RECT_F& r, const Palette& pal, bool framed = false);

// ---------------------------------------------------------------------------------------------
// Frameless window base: WS_POPUP | WS_THICKFRAME + WM_NCCALCSIZE, DWM rounded corners & dark mode,
// custom caption buttons, D2D painting, animation timer and DPI handling.
class FramelessWindow {
public:
    virtual ~FramelessWindow();
    bool Create(const std::wstring& title, int dipW, int dipH, bool resizable, HICON icon, HWND owner = nullptr, bool modal = false, float uiScale = 1.f);
    HWND Hwnd() const { return hwnd_; }
    int RunMessageLoop();
    void RunModalLoop(HWND owner);

    void Invalidate() { if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE); }
    void RequestAnimation();               // starts the ~60 FPS animation timer
    float Scale() const { return gfx_.Scale(); }
    float UiScale() const { return gfx_.UiScale(); }
    void SetUiScale(float uiScale);
    D2D1_SIZE_F ClientDip() const;
    void ApplyDwmTheme(bool dark, uint32_t borderRgb);

protected:
    virtual void OnPaint(Graphics& g, float w, float h) = 0;
    virtual void OnAfterPaint() {}
    virtual bool OnAnimate(float /*dt*/) { return false; }        // return true to keep animating
    virtual void OnMouseMove(float, float) {}
    virtual void OnMouseDown(float, float) {}
    virtual void OnMouseUp(float, float) {}
    virtual void OnMouseWheel(float, float, float /*delta*/) {}
    virtual void OnMouseLeave() {}
    virtual void OnCaptureLost() {}
    virtual void OnResize(float, float) {}
    virtual void OnDpiChanged(float /*scale*/) {}
    virtual void OnDropFiles(HDROP /*hDrop*/, float /*x*/, float /*y*/) {}
    virtual bool IsHandCursor(float /*x*/, float /*y*/) const { return false; }
    virtual bool OnCloseRequest() { return true; }
    virtual LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool& handled) { (void)msg; (void)wp; (void)lp; handled = false; return 0; }
    // Returns true when (x, y) lies on a draggable caption area (not on interactive content).
    virtual bool IsCaptionArea(float x, float y);

    // Caption buttons (drawn by derived classes via PaintCaptionButtons).
    void PaintCaptionButtons(Graphics& g, const Palette& pal, float w);
    float captionHeight_ = 40.f;
    bool resizable_ = false;
    bool showMinimize_ = true;
    bool showMaximize_ = false;
    bool isModal_ = false;
    bool modalDone_ = false;
    HWND modalOwner_ = nullptr;
    D2D1_SIZE_F minSize_ = D2D1::SizeF(640.f, 420.f);

    HWND hwnd_ = nullptr;
    Graphics gfx_;

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    int CaptionButtonAt(float x, float y) const;   // 0 none, 1 min, 2 max, 3 close
    D2D1_RECT_F CaptionButtonRect(int idx, float w) const;

    bool animating_ = false;
    LARGE_INTEGER lastTick_{};
    int hoverBtn_ = 0, pressBtn_ = 0;
    Anim btnAnim_[4];
    bool tracking_ = false;
    bool releasingCapture_ = false;
};

}} // namespace obk::ui
