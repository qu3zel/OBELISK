#include "themed_dialogs.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace obk { namespace ui {

namespace {

// ------------------------------------------------------------------ HSV <-> RGB helpers
void RgbToHsv(uint32_t rgb, float& h, float& s, float& v) {
    float r = ((rgb >> 16) & 0xFF) / 255.f;
    float g = ((rgb >> 8) & 0xFF) / 255.f;
    float b = (rgb & 0xFF) / 255.f;
    float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
    float d = mx - mn;
    v = mx;
    s = mx > 1e-5f ? d / mx : 0.f;
    if (d < 1e-5f) { h = 0.f; return; }
    if (mx == r) h = std::fmod((g - b) / d + (g < b ? 6.f : 0.f), 6.f) / 6.f;
    else if (mx == g) h = ((b - r) / d + 2.f) / 6.f;
    else h = ((r - g) / d + 4.f) / 6.f;
}

uint32_t HsvToRgb(float h, float s, float v) {
    h = h - std::floor(h);
    s = std::max(0.f, std::min(1.f, s));
    v = std::max(0.f, std::min(1.f, v));
    float c = v * s;
    float hp = h * 6.f;
    float x = c * (1.f - std::fabs(std::fmod(hp, 2.f) - 1.f));
    float r = 0, g = 0, b = 0;
    if (hp < 1)      { r = c; g = x; }
    else if (hp < 2) { r = x; g = c; }
    else if (hp < 3) { g = c; b = x; }
    else if (hp < 4) { g = x; b = c; }
    else if (hp < 5) { r = x; b = c; }
    else             { r = c; b = x; }
    float m = v - c;
    auto ch = [](float f) -> uint32_t { return (uint32_t)std::max(0, std::min(255, (int)std::lround(f * 255.f))); };
    return (ch(r + m) << 16) | (ch(g + m) << 8) | ch(b + m);
}

// ========================================================================= ThemedMessageDialog
class ThemedMessageDialog : public FramelessWindow {
public:
    ThemedMessageDialog(const ThemeConfig& theme, Lang lang, DialogKind kind,
                        std::wstring title, std::wstring msg, bool yesNo)
        : theme_(theme), pal_(Palette::From(theme.colors)), lang_(lang), kind_(kind),
          title_(std::move(title)), msg_(std::move(msg)), yesNo_(yesNo) {}

    bool Run(HWND owner, float uiScale) {
        Graphics::InitFactories();
        captionHeight_ = 38.f;
        // Estimate dialog height cleanly using DirectWrite measurement.
        const float dlgW = 460.f;
        float textH = 44.f;
        {
            TextStyle ms; ms.size = 13.f; ms.wrap = true; ms.valign = ParaAlign::Top; ms.ellipsis = false;
            Com<IDWriteTextFormat> fmt;
            if (Graphics::DWrite() && SUCCEEDED(Graphics::DWrite()->CreateTextFormat(
                    Graphics::FontFamily(false), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, ms.size, L"tr-tr", fmt.Put()))) {
                fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                Com<IDWriteTextLayout> lay;
                if (SUCCEEDED(Graphics::DWrite()->CreateTextLayout(msg_.c_str(), (UINT32)msg_.size(), fmt.Get(), dlgW - 106.f, 600.f, lay.Put()))) {
                    DWRITE_TEXT_METRICS tm{};
                    lay->GetMetrics(&tm);
                    textH = std::max(36.f, std::min(320.f, tm.height + 6.f));
                }
            }
        }
        int dlgH = (int)std::lround(146.f + textH);
        HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
        if (!Graphics::D2D() || !Create(title_, (int)dlgW, dlgH, false, icon, owner, true, uiScale)) {
            UINT fl = yesNo_ ? MB_YESNO : MB_OK;
            fl |= (kind_ == DialogKind::Error ? MB_ICONERROR : kind_ == DialogKind::Warning ? MB_ICONWARNING : kind_ == DialogKind::Question ? MB_ICONQUESTION : MB_ICONINFORMATION);
            int r = MessageBoxW(owner, msg_.c_str(), title_.c_str(), fl);
            return yesNo_ ? (r == IDYES) : true;
        }
        ApplyDwmTheme(pal_.dark, theme_.colors.border);
        RunModalLoop(owner);
        return accepted_;
    }

protected:
    void OnPaint(Graphics& g, float w, float h) override {
        zones_.clear();
        float R = std::min(theme_.cornerRadius, 12.f);
        g.Clear(pal_.bg);
        g.RadialGlow(w * 0.25f, 0, w * 0.65f, h * 0.65f, WithAlpha(IconColor(), 0.11f));

        // Top caption strip
        TextStyle cap; cap.size = 11.5f; cap.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(title_, D2D1::RectF(20, 0, w - 56, captionHeight_), pal_.text2, cap);
        g.Line(0, captionHeight_ - 0.5f, w, captionHeight_ - 0.5f, pal_.border, 1.f);

        // Circular vector icon badge
        D2D1_COLOR_F ic = IconColor();
        float cx = 44.f, cy = captionHeight_ + 42.f;
        g.RadialGlow(cx, cy, 30, 30, WithAlpha(ic, 0.22f));
        g.FillCircle(cx, cy, 19.f, WithAlpha(ic, 0.12f));
        g.StrokeCircle(cx, cy, 19.f, WithAlpha(ic, 0.85f), 1.4f);
        DrawIconGlyph(g, cx, cy, ic);

        // Body message
        TextStyle mt; mt.size = 13.f; mt.wrap = true; mt.valign = ParaAlign::Top; mt.ellipsis = false;
        g.Text(msg_, D2D1::RectF(80, captionHeight_ + 22, w - 26, h - 72), pal_.text, mt);

        // Footer bar + buttons
        D2D1_RECT_F foot = D2D1::RectF(0, h - 62, w, h);
        g.FillRect(foot, pal_.surface);
        g.Line(0, foot.top + 0.5f, w, foot.top + 0.5f, pal_.border, 1.f);

        float by = foot.top + 14.f, bh = 34.f;
        if (yesNo_) {
            DrawBtn(g, 1, Rect(w - 22 - 104, by, 104, bh), T(lang_, L"Evet", L"Yes"), true, R);
            DrawBtn(g, 2, Rect(w - 22 - 104 - 10 - 104, by, 104, bh), T(lang_, L"Hayır", L"No"), false, R);
        } else {
            DrawBtn(g, 1, Rect(w - 22 - 110, by, 110, bh), T(lang_, L"Tamam", L"OK"), true, R);
        }

        // Outer hairline border
        g.StrokeRect(D2D1::RectF(0, 0, w, h), pal_.border, 1.f);
        PaintCaptionButtons(g, pal_, w);
    }

    bool OnAnimate(float dt) override {
        bool more = false;
        for (auto& kv : hover_) more |= kv.second.Step(dt, 16.f);
        return more;
    }

    void OnMouseMove(float x, float y) override {
        int hit = HitAt(x, y);
        if (hit != hot_) {
            if (hot_) hover_[hot_].target = 0;
            hot_ = hit;
            if (hot_) hover_[hot_].target = 1;
            RequestAnimation();
        }
    }
    void OnMouseLeave() override {
        if (hot_) { hover_[hot_].target = 0; hot_ = 0; RequestAnimation(); }
    }
    void OnCaptureLost() override { pressed_ = 0; }
    void OnMouseDown(float x, float y) override { pressed_ = HitAt(x, y); }
    void OnMouseUp(float x, float y) override {
        int h = HitAt(x, y);
        if (h && h == pressed_) {
            accepted_ = (h == 1);
            DestroyWindow(hwnd_);
        }
        pressed_ = 0;
    }
    bool IsHandCursor(float x, float y) const override { return HitAt(x, y) != 0; }

    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM, bool& handled) override {
        if (msg == WM_KEYDOWN) {
            if (wp == VK_RETURN) { accepted_ = true; DestroyWindow(hwnd_); handled = true; return 0; }
            if (wp == VK_ESCAPE) { accepted_ = false; DestroyWindow(hwnd_); handled = true; return 0; }
        }
        handled = false;
        return 0;
    }

private:
    D2D1_COLOR_F IconColor() const {
        switch (kind_) {
            case DialogKind::Success: return pal_.success;
            case DialogKind::Error: return pal_.danger;
            case DialogKind::Warning: return Rgb(0xE8A838);
            default: return pal_.accent;
        }
    }
    void DrawIconGlyph(Graphics& g, float cx, float cy, D2D1_COLOR_F c) {
        switch (kind_) {
            case DialogKind::Success: {
                D2D1_POINT_2F pts[3] = {{cx - 7, cy}, {cx - 2, cy + 5}, {cx + 8, cy - 6}};
                g.Polyline(pts, 3, c, 2.2f);
                break;
            }
            case DialogKind::Error:
                g.Line(cx - 6, cy - 6, cx + 6, cy + 6, c, 2.f);
                g.Line(cx + 6, cy - 6, cx - 6, cy + 6, c, 2.f);
                break;
            case DialogKind::Warning:
                g.Line(cx, cy - 7, cx, cy + 2, c, 2.2f);
                g.FillCircle(cx, cy + 6.5f, 1.6f, c);
                break;
            case DialogKind::Question: {
                TextStyle s; s.size = 18.f; s.weight = DWRITE_FONT_WEIGHT_BOLD; s.align = TextAlign::Center;
                g.Text(L"?", Rect(cx - 12, cy - 12, 24, 24), c, s);
                break;
            }
            default:
                g.FillCircle(cx, cy - 6.5f, 1.6f, c);
                g.Line(cx, cy - 2.f, cx, cy + 7.f, c, 2.2f);
                break;
        }
    }
    void DrawBtn(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool primary, float rad) {
        zones_.push_back({r, id});
        float h = hover_[id].value;
        float br = std::min(rad, RH(r) * 0.5f);
        TextStyle ts; ts.size = 12.5f; ts.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; ts.align = TextAlign::Center;
        if (primary) {
            if (h > 0.01f) g.RadialGlow((r.left + r.right) / 2, r.bottom, RW(r) * 0.65f, RH(r), WithAlpha(pal_.accent, 0.28f * h));
            g.FillRound(r, br, Mix(pal_.accent, pal_.dark ? Rgb(0xFFFFFF) : Rgb(0x000000), 0.12f * h));
            g.Text(label, r, pal_.onAccent, ts);
        } else {
            g.FillRound(r, br, WithAlpha(pal_.text, 0.04f + 0.06f * h));
            g.StrokeRound(r, br, WithAlpha(pal_.border, std::min(1.f, pal_.border.a + 0.28f * h)), 1.f);
            g.Text(label, r, pal_.text, ts);
        }
    }
    int HitAt(float x, float y) const {
        for (auto& z : zones_) if (Contains(z.first, x, y)) return z.second;
        return 0;
    }

    ThemeConfig theme_;
    Palette pal_;
    Lang lang_;
    DialogKind kind_;
    std::wstring title_, msg_;
    bool yesNo_;
    bool accepted_ = false;
    std::vector<std::pair<D2D1_RECT_F, int>> zones_;
    std::map<int, Anim> hover_;
    int hot_ = 0, pressed_ = 0;
};

// ========================================================================= ThemedColorDialog (HSV)
static const uint32_t kPickerSwatches[12] = {
    0x0B0C0F, 0x13151A, 0xD4B475, 0xF0EEE9, 0xC8323C, 0x061C17,
    0x3B82F6, 0x10B981, 0xF59E0B, 0xA855F7, 0x06B6D4, 0xFFFFFF
};

class ThemedColorDialog : public FramelessWindow {
public:
    ThemedColorDialog(const ThemeConfig& theme, Lang lang, std::wstring title, uint32_t initialRgb)
        : theme_(theme), pal_(Palette::From(theme.colors)), lang_(lang), title_(std::move(title)),
          oldRgb_(initialRgb & 0xFFFFFF), curRgb_(initialRgb & 0xFFFFFF) {
        RgbToHsv(curRgb_, h_, s_, v_);
    }
    ~ThemedColorDialog() override {
        if (editFont_) DeleteObject(editFont_);
        if (editBrush_) DeleteObject(editBrush_);
    }

    bool Run(HWND owner, uint32_t& outRgb, float uiScale) {
        Graphics::InitFactories();
        captionHeight_ = 38.f;
        HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
        if (!Create(title_, 446, 392, false, icon, owner, true, uiScale)) return false;
        ApplyDwmTheme(pal_.dark, theme_.colors.border);

        BuildHueImage();
        BuildSvImage();

        float sc = Scale();
        editFont_ = CreateFontW(-(int)std::lround(12.5f * sc), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        uint32_t bgc = pal_.dark ? 0x14161B : theme_.colors.surface2;
        editBrush_ = CreateSolidBrush(RGB((bgc >> 16) & 0xFF, (bgc >> 8) & 0xFF, bgc & 0xFF));
        hexEdit_ = CreateWindowExW(0, L"EDIT", FromUtf8(ColorToHex(curRgb_)).c_str(),
                                   WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                   0, 0, 100, 20, hwnd_, (HMENU)701, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hexEdit_, WM_SETFONT, (WPARAM)editFont_, TRUE);
        SendMessageW(hexEdit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        SendMessageW(hexEdit_, EM_SETLIMITTEXT, 7, 0);

        RunModalLoop(owner);
        if (accepted_) outRgb = curRgb_;
        return accepted_;
    }

protected:
    void OnPaint(Graphics& g, float w, float h) override {
        zones_.clear();
        float R = std::min(theme_.cornerRadius, 10.f);
        g.Clear(pal_.bg);
        g.RadialGlow(w * 0.8f, 0, w * 0.5f, h * 0.4f, WithAlpha(pal_.accent, 0.08f));

        // Header
        TextStyle cap; cap.size = 11.5f; cap.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(title_, D2D1::RectF(20, 0, w - 56, captionHeight_), pal_.accent, cap);
        g.Line(0, captionHeight_ - 0.5f, w, captionHeight_ - 0.5f, pal_.border, 1.f);

        float top = captionHeight_ + 18.f;
        svRect_ = Rect(20, top, 250, 196);
        hueRect_ = Rect(svRect_.right + 14, top, 22, 196);
        float rx = hueRect_.right + 16, rw = w - 20 - rx;

        // SV square
        g.DrawImageStretch(svImg_, svRect_, 1.f, 6.f);
        g.StrokeRound(svRect_, 6.f, pal_.border, 1.f);
        zones_.push_back({svRect_, Z_SV});
        float sx = svRect_.left + s_ * RW(svRect_);
        float sy = svRect_.top + (1.f - v_) * RH(svRect_);
        g.StrokeCircle(sx, sy, 6.5f, Rgb(0x000000, 0.75f), 2.5f);
        g.StrokeCircle(sx, sy, 6.5f, Rgb(0xFFFFFF, 0.98f), 1.6f);

        // Hue spectrum bar
        g.DrawImageStretch(hueImg_, hueRect_, 1.f, 6.f);
        g.StrokeRound(hueRect_, 6.f, pal_.border, 1.f);
        zones_.push_back({hueRect_, Z_HUE});
        float hy = hueRect_.top + h_ * RH(hueRect_);
        D2D1_RECT_F hInd = Rect(hueRect_.left - 3, hy - 3.5f, RW(hueRect_) + 6, 7.f);
        g.FillRound(hInd, 3.5f, Rgb(0xFFFFFF));
        g.StrokeRound(hInd, 3.5f, Rgb(0x0B0C0F, 0.9f), 1.3f);

        // Right column: New / Old comparison box
        D2D1_RECT_F newBox = Rect(rx, top, rw, 44);
        D2D1_RECT_F oldBox = Rect(rx, top + 44, rw, 30);
        g.FillRound(newBox, 6, Rgb(curRgb_));
        g.FillRound(oldBox, 6, Rgb(oldRgb_));
        g.FillRect(D2D1::RectF(rx, top + 38, rx + rw, top + 50), Rgb(curRgb_));
        g.FillRect(D2D1::RectF(rx, top + 44, rx + rw, top + 50), Rgb(oldRgb_));
        g.StrokeRound(Rect(rx, top, rw, 74), 6, pal_.border, 1.f);
        zones_.push_back({oldBox, Z_REVERT});
        TextStyle tiny; tiny.size = 10.f; tiny.align = TextAlign::Center; tiny.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(T(lang_, L"YENİ", L"NEW"), newBox, Luminance(curRgb_) > 0.55f ? Rgb(0x0B0C0F, 0.85f) : Rgb(0xFFFFFF, 0.9f), tiny);
        g.Text(T(lang_, L"ESKİ", L"OLD"), oldBox, Luminance(oldRgb_) > 0.55f ? Rgb(0x0B0C0F, 0.85f) : Rgb(0xFFFFFF, 0.85f), tiny);

        // Hex input box
        TextStyle lbl; lbl.size = 10.5f;
        g.Text(L"HEX", D2D1::RectF(rx, top + 84, rx + rw, top + 98), pal_.text2, lbl);
        hexBox_ = Rect(rx, top + 100, rw, 30);
        g.FillRound(hexBox_, 6, pal_.dark ? Rgb(0x14161B) : pal_.surface2);
        g.StrokeRound(hexBox_, 6, editFocused_ ? WithAlpha(pal_.accent, 0.95f) : pal_.border, editFocused_ ? 1.4f : 1.f);
        if (editFocused_) g.StrokeRound(Inset(hexBox_, -2.5f, -2.5f), 8.5f, WithAlpha(pal_.accent, 0.16f), 2.f);

        // RGB numeric breakdown
        int cr = (curRgb_ >> 16) & 0xFF, cg = (curRgb_ >> 8) & 0xFF, cb = curRgb_ & 0xFF;
        const wchar_t* chs[3] = {L"R", L"G", L"B"};
        int vals[3] = {cr, cg, cb};
        float ry = top + 140;
        TextStyle rv; rv.size = 11.5f; rv.align = TextAlign::Trailing; rv.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        for (int i = 0; i < 3; ++i) {
            g.Text(chs[i], D2D1::RectF(rx + 2, ry, rx + 26, ry + 18), pal_.text2, lbl);
            g.Text(std::to_wstring(vals[i]), D2D1::RectF(rx + 26, ry, rx + rw - 2, ry + 18), pal_.text, rv);
            ry += 18.f;
        }

        // Quick swatch strip
        float sy2 = svRect_.bottom + 18.f;
        TextStyle sl; sl.size = 10.5f; sl.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(T(lang_, L"HIZLI PALET", L"QUICK SWATCHES"), D2D1::RectF(20, sy2, w - 20, sy2 + 16), pal_.accent, sl);
        float gap = 6.f, swW = (w - 40 - gap * 11) / 12.f;
        for (int i = 0; i < 12; ++i) {
            D2D1_RECT_F sr = Rect(20 + i * (swW + gap), sy2 + 20, swW, 24);
            zones_.push_back({sr, Z_SWATCH0 + i});
            bool eq = (kPickerSwatches[i] == curRgb_);
            g.FillRound(sr, 5, Rgb(kPickerSwatches[i]));
            g.StrokeRound(sr, 5, eq ? pal_.accent : WithAlpha(pal_.text, 0.25f), eq ? 1.8f : 1.f);
        }

        // Bottom bar
        D2D1_RECT_F foot = D2D1::RectF(0, h - 62, w, h);
        g.FillRect(foot, pal_.surface);
        g.Line(0, foot.top + 0.5f, w, foot.top + 0.5f, pal_.border, 1.f);
        float by = foot.top + 14.f, bh = 34.f;
        DrawBtn(g, Z_OK, Rect(w - 20 - 110, by, 110, bh), T(lang_, L"Uygula", L"Apply"), true, R);
        DrawBtn(g, Z_CANCEL, Rect(w - 20 - 110 - 10 - 100, by, 100, bh), T(lang_, L"İptal", L"Cancel"), false, R);

        g.StrokeRect(D2D1::RectF(0, 0, w, h), pal_.border, 1.f);
        PaintCaptionButtons(g, pal_, w);
    }

    void OnAfterPaint() override {
        if (!hexEdit_ || RW(hexBox_) < 8) return;
        float sc = Scale();
        int lh = (int)std::lround(17.f * sc);
        int cy = (int)std::lround((hexBox_.top + hexBox_.bottom) * 0.5f * sc);
        RECT px{(LONG)std::lround((hexBox_.left + 9) * sc), cy - lh / 2,
                (LONG)std::lround((hexBox_.right - 9) * sc), cy - lh / 2 + lh};
        if (memcmp(&px, &lastHexPx_, sizeof px) != 0) {
            SetWindowPos(hexEdit_, nullptr, px.left, px.top, px.right - px.left, px.bottom - px.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOCOPYBITS);
            lastHexPx_ = px;
            RedrawWindow(hexEdit_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
    }

    void OnDpiChanged(float scale) override {
        if (editFont_) DeleteObject(editFont_);
        editFont_ = CreateFontW(-(int)std::lround(12.5f * scale), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (hexEdit_) {
            SendMessageW(hexEdit_, WM_SETFONT, (WPARAM)editFont_, TRUE);
            SendMessageW(hexEdit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        }
        lastHexPx_ = {0, 0, 0, 0};
        Invalidate();
    }

    void OnMouseLeave() override {
        if (hot_) { hover_[hot_].target = 0; hot_ = 0; RequestAnimation(); }
    }
    void OnCaptureLost() override { drag_ = 0; pressed_ = 0; }

    bool OnAnimate(float dt) override {
        bool more = false;
        for (auto& kv : hover_) more |= kv.second.Step(dt, 16.f);
        return more;
    }

    void OnMouseMove(float x, float y) override {
        if (drag_ == Z_SV) { UpdateSv(x, y); return; }
        if (drag_ == Z_HUE) { UpdateHue(y); return; }
        int hit = HitAt(x, y);
        if (hit != hot_) {
            if (hot_) hover_[hot_].target = 0;
            hot_ = hit;
            if (hot_) hover_[hot_].target = 1;
            RequestAnimation();
        }
    }

    void OnMouseDown(float x, float y) override {
        if (Contains(hexBox_, x, y) && hexEdit_) {
            ReleaseCapture();
            SetFocus(hexEdit_);
            return;
        }
        int hit = HitAt(x, y);
        pressed_ = hit;
        if (hit == Z_SV) { drag_ = Z_SV; UpdateSv(x, y); }
        else if (hit == Z_HUE) { drag_ = Z_HUE; UpdateHue(y); }
    }

    void OnMouseUp(float x, float y) override {
        if (drag_) { drag_ = 0; return; }
        int hit = HitAt(x, y);
        if (hit && hit == pressed_) {
            if (hit == Z_OK) { accepted_ = true; DestroyWindow(hwnd_); }
            else if (hit == Z_CANCEL) { accepted_ = false; DestroyWindow(hwnd_); }
            else if (hit == Z_REVERT) SetColor(oldRgb_, true);
            else if (hit >= Z_SWATCH0 && hit < Z_SWATCH0 + 12) SetColor(kPickerSwatches[hit - Z_SWATCH0], true);
        }
        pressed_ = 0;
    }

    bool IsHandCursor(float x, float y) const override { return HitAt(x, y) != 0; }

    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override {
        if (msg == WM_CTLCOLOREDIT && (HWND)lp == hexEdit_) {
            HDC dc = (HDC)wp;
            uint32_t bgc = pal_.dark ? 0x14161B : theme_.colors.surface2;
            uint32_t tc = theme_.colors.text;
            SetTextColor(dc, RGB((tc >> 16) & 0xFF, (tc >> 8) & 0xFF, tc & 0xFF));
            SetBkColor(dc, RGB((bgc >> 16) & 0xFF, (bgc >> 8) & 0xFF, bgc & 0xFF));
            handled = true;
            return (LRESULT)editBrush_;
        }
        if (msg == WM_COMMAND && LOWORD(wp) == 701) {
            WORD code = HIWORD(wp);
            if (code == EN_CHANGE && !syncingHex_) {
                int n = GetWindowTextLengthW(hexEdit_);
                std::wstring t(n + 1, L'\0');
                GetWindowTextW(hexEdit_, &t[0], n + 1);
                t.resize(n);
                uint32_t rgb = 0;
                if (HexToColor(ToUtf8(t), rgb)) SetColor(rgb, false);
            } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
                editFocused_ = (code == EN_SETFOCUS);
                if (!editFocused_) SyncHexEdit();
                Invalidate();
            }
            handled = true;
            return 0;
        }
        if (msg == WM_KEYDOWN) {
            if (wp == VK_RETURN) { accepted_ = true; DestroyWindow(hwnd_); handled = true; return 0; }
            if (wp == VK_ESCAPE) { accepted_ = false; DestroyWindow(hwnd_); handled = true; return 0; }
        }
        handled = false;
        return 0;
    }

private:
    enum Zones { Z_SV = 1, Z_HUE, Z_REVERT, Z_OK, Z_CANCEL, Z_SWATCH0 = 20 };

    void BuildHueImage() {
        const UINT W = 1, H = 256;
        std::vector<uint8_t> px(W * H * 4);
        for (UINT y = 0; y < H; ++y) {
            uint32_t c = HsvToRgb((float)y / (H - 1), 1.f, 1.f);
            px[y * 4 + 0] = (uint8_t)(c & 0xFF);
            px[y * 4 + 1] = (uint8_t)((c >> 8) & 0xFF);
            px[y * 4 + 2] = (uint8_t)((c >> 16) & 0xFF);
            px[y * 4 + 3] = 255;
        }
        hueImg_.CreateFromBGRA(W, H, px.data());
    }

    void BuildSvImage() {
        const UINT W = 128, H = 128;
        std::vector<uint8_t> px(W * H * 4);
        for (UINT y = 0; y < H; ++y) {
            float v = 1.f - (float)y / (H - 1);
            for (UINT x = 0; x < W; ++x) {
                float s = (float)x / (W - 1);
                uint32_t c = HsvToRgb(h_, s, v);
                uint8_t* p = &px[(y * W + x) * 4];
                p[0] = (uint8_t)(c & 0xFF);
                p[1] = (uint8_t)((c >> 8) & 0xFF);
                p[2] = (uint8_t)((c >> 16) & 0xFF);
                p[3] = 255;
            }
        }
        svImg_.CreateFromBGRA(W, H, px.data());
    }

    void SyncHexEdit() {
        if (!hexEdit_) return;
        syncingHex_ = true;
        SetWindowTextW(hexEdit_, FromUtf8(ColorToHex(curRgb_)).c_str());
        syncingHex_ = false;
    }

    void SetColor(uint32_t rgb, bool updateEdit) {
        curRgb_ = rgb & 0xFFFFFF;
        float oh = h_;
        RgbToHsv(curRgb_, h_, s_, v_);
        if (s_ < 0.001f) h_ = oh;   // preserve hue on grayscale
        BuildSvImage();
        if (updateEdit) SyncHexEdit();
        Invalidate();
    }

    void UpdateSv(float x, float y) {
        s_ = std::max(0.f, std::min(1.f, (x - svRect_.left) / std::max(1.f, RW(svRect_))));
        v_ = 1.f - std::max(0.f, std::min(1.f, (y - svRect_.top) / std::max(1.f, RH(svRect_))));
        curRgb_ = HsvToRgb(h_, s_, v_);
        SyncHexEdit();
        Invalidate();
    }

    void UpdateHue(float y) {
        h_ = std::max(0.f, std::min(0.9999f, (y - hueRect_.top) / std::max(1.f, RH(hueRect_))));
        curRgb_ = HsvToRgb(h_, s_, v_);
        BuildSvImage();
        SyncHexEdit();
        Invalidate();
    }

    void DrawBtn(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool primary, float rad) {
        zones_.push_back({r, id});
        float h = hover_[id].value;
        float br = std::min(rad, RH(r) * 0.5f);
        TextStyle ts; ts.size = 12.5f; ts.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; ts.align = TextAlign::Center;
        if (primary) {
            if (h > 0.01f) g.RadialGlow((r.left + r.right) / 2, r.bottom, RW(r) * 0.65f, RH(r), WithAlpha(pal_.accent, 0.28f * h));
            g.FillRound(r, br, Mix(pal_.accent, pal_.dark ? Rgb(0xFFFFFF) : Rgb(0x000000), 0.12f * h));
            g.Text(label, r, pal_.onAccent, ts);
        } else {
            g.FillRound(r, br, WithAlpha(pal_.text, 0.04f + 0.06f * h));
            g.StrokeRound(r, br, WithAlpha(pal_.border, std::min(1.f, pal_.border.a + 0.28f * h)), 1.f);
            g.Text(label, r, pal_.text, ts);
        }
    }

    int HitAt(float x, float y) const {
        for (auto& z : zones_) if (Contains(z.first, x, y)) return z.second;
        return 0;
    }

    ThemeConfig theme_;
    Palette pal_;
    Lang lang_;
    std::wstring title_;
    uint32_t oldRgb_, curRgb_;
    float h_ = 0, s_ = 0, v_ = 0;
    Image svImg_, hueImg_;
    D2D1_RECT_F svRect_{}, hueRect_{}, hexBox_{};
    RECT lastHexPx_{};
    HWND hexEdit_ = nullptr;
    HFONT editFont_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    bool editFocused_ = false, syncingHex_ = false, accepted_ = false;
    std::vector<std::pair<D2D1_RECT_F, int>> zones_;
    std::map<int, Anim> hover_;
    int hot_ = 0, pressed_ = 0, drag_ = 0;
};

} // namespace

bool ShowThemedMessage(HWND owner, const ThemeConfig& theme, Lang lang, DialogKind kind,
                       const std::wstring& title, const std::wstring& message, bool yesNo, float uiScale) {
    ThemedMessageDialog dlg(theme, lang, kind, title, message, yesNo);
    return dlg.Run(owner, uiScale);
}

bool ShowThemedColorPicker(HWND owner, const ThemeConfig& theme, Lang lang,
                           const std::wstring& title, uint32_t initialRgb, uint32_t& outRgb, float uiScale) {
    ThemedColorDialog dlg(theme, lang, title, initialRgb);
    return dlg.Run(owner, outRgb, uiScale);
}

}} // namespace obk::ui
