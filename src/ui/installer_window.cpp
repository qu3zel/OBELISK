#include "installer_window.h"
#include "themed_dialogs.h"
#include "../core/shell_ops.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace obk { namespace ui {

// =====================================================================================
// WizardView
// =====================================================================================
void WizardView::SetConfig(const ProjectConfig& cfg) {
    WizardStep cur = Current();
    bool hadSteps = !state_.steps.empty();
    cfg_ = cfg;
    pal_ = Palette::From(cfg.theme.colors);
    lang_ = ResolveLang(cfg.language);
    state_.steps.clear();
    if (cfg.steps.welcome) state_.steps.push_back(WizardStep::Welcome);
    if (cfg.steps.license) state_.steps.push_back(WizardStep::License);
    if (cfg.steps.directory) state_.steps.push_back(WizardStep::Directory);
    if (cfg.steps.components) state_.steps.push_back(WizardStep::Components);
    state_.steps.push_back(WizardStep::Progress);     // always present: installation must be visible
    if (cfg.steps.finish) state_.steps.push_back(WizardStep::Finish);

    state_.index = 0;
    if (hadSteps)
        for (size_t i = 0; i < state_.steps.size(); ++i)
            if (state_.steps[i] == cur) state_.index = (int)i;
    if (!hadSteps) {
        state_.installDir = cfg.installDir;
        state_.desktop = cfg.options.desktopShortcut;
        state_.startMenu = cfg.options.startMenuShortcut;
        state_.launchAfter = cfg.options.launchAfterInstall;
        pageAnim_.Set(1.f);
    }
}

void WizardView::GoTo(int index) {
    if (index < 0 || index >= (int)state_.steps.size() || index == state_.index) return;
    pageDir_ = index > state_.index ? 1 : -1;
    state_.index = index;
    pageAnim_.value = 0.f;
    pageAnim_.target = 1.f;
    licenseScroll_ = 0;
}
void WizardView::Next() { GoTo(state_.index + 1); }
void WizardView::Back() { GoTo(state_.index - 1); }

bool WizardView::IsLastBeforeInstall() const {
    return state_.index + 1 < (int)state_.steps.size() && state_.steps[state_.index + 1] == WizardStep::Progress;
}

bool WizardView::CanGoNext() const {
    switch (Current()) {
        case WizardStep::License: return state_.licenseAccepted;
        case WizardStep::Directory:
            if (!IsValidInstallTarget(state_.installDir)) return false;
            if (state_.freeKnown && state_.freeBytes < cfg_.totalInstallSize) return false;
            return true;
        case WizardStep::Progress: return state_.done;
        default: return true;
    }
}

std::wstring WizardView::StepTitle(WizardStep s) const {
    switch (s) {
        case WizardStep::Welcome: return T(lang_, L"Hoş Geldiniz", L"Welcome");
        case WizardStep::License: return T(lang_, L"Lisans", L"License");
        case WizardStep::Directory: return T(lang_, L"Konum", L"Location");
        case WizardStep::Components: return T(lang_, L"Seçenekler", L"Options");
        case WizardStep::Progress: return T(lang_, L"Kurulum", L"Install");
        case WizardStep::Finish: return T(lang_, L"Tamamlandı", L"Finish");
    }
    return L"";
}

std::wstring WizardView::NextLabel() const {
    WizardStep s = Current();
    if (s == WizardStep::Finish) return T(lang_, L"Bitir", L"Finish");
    if (s == WizardStep::Progress)
        return state_.done ? (state_.index + 1 < (int)state_.steps.size() ? T(lang_, L"İleri", L"Next") : T(lang_, L"Bitir", L"Finish"))
                           : T(lang_, L"Kuruluyor…", L"Installing…");
    if (IsLastBeforeInstall()) return T(lang_, L"Kur", L"Install");
    return T(lang_, L"İleri", L"Next");
}

bool WizardView::Animate(float dt) {
    bool more = pageAnim_.Step(dt, 11.f);
    for (auto& kv : hover_) more |= kv.second.Step(dt, 16.f);
    for (auto& kv : toggle_) more |= kv.second.Step(dt, 18.f);
    state_.shownProgress.target = state_.progress;
    more |= state_.shownProgress.Step(dt, 7.f);
    if (cfg_.theme.bgEffect == BgEffect::Aurora && cfg_.theme.bgEffectIntensity > 0.01f) {
        effectTime_ += dt;
        more = true;
    }
    return more;
}

// ------------------------------------------------------------------------- input
bool WizardView::MouseMove(float x, float y) {
    int hit = 0;
    for (auto& z : zones_) if (z.enabled && Contains(z.r, x, y)) hit = z.id;
    if (hit == hot_) return false;
    if (hot_) hover_[hot_].target = 0.f;
    hot_ = hit;
    if (hot_) hover_[hot_].target = 1.f;
    return true;
}

void WizardView::MouseDown(float x, float y) {
    pressed_ = 0;
    for (auto& z : zones_) if (z.enabled && Contains(z.r, x, y)) pressed_ = z.id;
}

WizardAction WizardView::MouseUp(float x, float y) {
    int hit = 0;
    for (auto& z : zones_) if (z.enabled && Contains(z.r, x, y)) hit = z.id;
    int p = pressed_;
    pressed_ = 0;
    if (!hit || hit != p) return WizardAction::None;
    switch (hit) {
        case Z_NEXT:
            if (Current() == WizardStep::Finish || (Current() == WizardStep::Progress && state_.done && state_.index + 1 >= (int)state_.steps.size()))
                return WizardAction::Finish;
            return IsLastBeforeInstall() ? WizardAction::Install : WizardAction::Next;
        case Z_BACK: return WizardAction::Back;
        case Z_CANCEL: return WizardAction::Cancel;
        case Z_BROWSE: return WizardAction::Browse;
        case Z_LICENSE: return WizardAction::ToggleLicense;
        case Z_DESKTOP: return WizardAction::ToggleDesktop;
        case Z_STARTMENU: return WizardAction::ToggleStartMenu;
        case Z_LAUNCH: return WizardAction::ToggleLaunch;
        case Z_FINISH: return WizardAction::Finish;
    }
    return WizardAction::None;
}

bool WizardView::MouseWheel(float x, float y, float delta) {
    if (Current() != WizardStep::License || !Contains(licenseRect_, x, y)) return false;
    float before = licenseScroll_;
    licenseScroll_ = std::max(0.f, std::min(licenseMax_, licenseScroll_ - delta * 48.f));
    return before != licenseScroll_;
}

bool WizardView::IsInteractive(float x, float y) const {
    for (auto& z : zones_) if (z.enabled && Contains(z.r, x, y)) return true;
    return false;
}

// ------------------------------------------------------------------------- widgets
void WizardView::Button(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool primary, bool enabled) {
    zones_.push_back({r, id, enabled});
    float h = enabled ? Hover(id) : 0.f;
    float rad = std::min(cfg_.theme.cornerRadius, RH(r) / 2);
    float a = enabled ? 1.f : 0.38f;
    TextStyle ts; ts.size = 13.f; ts.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; ts.align = TextAlign::Center;
    if (primary) {
        if (enabled && h > 0.01f) g.RadialGlow((r.left + r.right) / 2, r.bottom, RW(r) * 0.7f, RH(r) * 0.9f, WithAlpha(pal_.accent, 0.28f * h));
        D2D1_COLOR_F fill = Mix(pal_.accent, pal_.dark ? Rgb(0xFFFFFF) : Rgb(0x000000), 0.12f * h);
        g.FillRound(r, rad, WithAlpha(fill, a));
        g.Text(label, r, WithAlpha(pal_.onAccent, a), ts);
    } else {
        if (h > 0.01f) g.FillRound(r, rad, WithAlpha(pal_.text, 0.07f * h));
        g.StrokeRound(r, rad, WithAlpha(pal_.border, std::min(1.f, pal_.border.a + 0.25f * h) * a), 1.f);
        g.Text(label, r, WithAlpha(pal_.text, 0.9f * a), ts);
    }
}

void WizardView::Check(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool on, bool toggleStyle) {
    zones_.push_back({r, id, true});
    float h = Hover(id);
    float cy = (r.top + r.bottom) / 2;
    TextStyle ts; ts.size = 13.5f;
    if (toggleStyle) {
        auto it = toggle_.find(id);
        if (it == toggle_.end()) { toggle_[id].Set(on ? 1.f : 0.f); it = toggle_.find(id); }
        else it->second.target = on ? 1.f : 0.f;
        float t = it->second.value;
        D2D1_RECT_F sw = Rect(r.left, cy - 11, 40, 22);
        D2D1_COLOR_F offBg = WithAlpha(pal_.text, 0.12f + 0.06f * h);
        g.FillRound(sw, 11, Mix(offBg, pal_.accent, t));
        if (t < 0.99f) g.StrokeRound(sw, 11, WithAlpha(pal_.border, pal_.border.a * (1.f - t)), 1.f);
        float kx = (sw.left + 11) + (RW(sw) - 22) * t;
        g.FillCircle(kx, cy, 7.5f, Mix(WithAlpha(pal_.text, 0.85f), pal_.onAccent, t));
        g.Text(label, D2D1::RectF(sw.right + 14, r.top, r.right, r.bottom), pal_.text, ts);
    } else {
        D2D1_RECT_F box = Rect(r.left, cy - 9, 18, 18);
        float rad = std::min(cfg_.theme.cornerRadius * 0.4f, 5.f);
        if (on) g.FillRound(box, rad, pal_.accent);
        else {
            g.FillRound(box, rad, WithAlpha(pal_.text, 0.05f + 0.06f * h));
            g.StrokeRound(box, rad, WithAlpha(pal_.text, 0.35f + 0.3f * h), 1.2f);
        }
        if (on) {
            D2D1_POINT_2F pts[3] = {{box.left + 4.5f, cy}, {box.left + 7.8f, cy + 3.5f}, {box.left + 13.5f, cy - 3.5f}};
            g.Polyline(pts, 3, pal_.onAccent, 1.8f);
        }
        g.Text(label, D2D1::RectF(box.right + 12, r.top, r.right, r.bottom), pal_.text, ts);
    }
}

void WizardView::PaintLogoMark(Graphics& g, const D2D1_RECT_F& r) {
    if (logo_.Valid()) { g.DrawImageFit(logo_, r, 1.f); return; }
    DrawObeliskLogo(g, r, pal_, false);
}

void WizardView::PaintBgEffect(Graphics& g, const D2D1_RECT_F& r) {
    float k = std::max(0.f, std::min(1.f, cfg_.theme.bgEffectIntensity));
    if (cfg_.theme.bgEffect == BgEffect::None || k <= 0.005f) return;
    float W = RW(r), H = RH(r);
    g.PushClip(r);
    switch (cfg_.theme.bgEffect) {
        case BgEffect::AmbientGlow: {
            g.RadialGlow(r.left + W * 0.18f, r.top + H * 0.12f, W * 0.65f, H * 0.65f, WithAlpha(pal_.accent, 0.16f * k));
            g.RadialGlow(r.right - W * 0.12f, r.bottom, W * 0.48f, H * 0.48f, WithAlpha(pal_.accent, 0.09f * k));
            break;
        }
        case BgEffect::DotGrid: {
            g.RadialGlow(r.left + W * 0.5f, r.top, W * 0.7f, H * 0.55f, WithAlpha(pal_.accent, 0.11f * k));
            D2D1_COLOR_F dc = WithAlpha(pal_.text, (pal_.dark ? 0.13f : 0.18f) * k);
            const float step = 22.f;
            for (float y = r.top + 11.f; y < r.bottom; y += step)
                for (float x = r.left + 11.f; x < r.right; x += step)
                    g.FillRect(Rect(x, y, 1.4f, 1.4f), dc);
            break;
        }
        case BgEffect::Aurora: {
            float t = effectTime_ * 0.75f;
            float ax = r.left + W * (0.28f + 0.18f * std::sin(t));
            float ay = r.top + H * (0.22f + 0.14f * std::cos(t * 0.8f));
            float bx = r.left + W * (0.74f + 0.16f * std::cos(t * 0.7f));
            float by = r.top + H * (0.72f + 0.16f * std::sin(t * 0.9f));
            D2D1_COLOR_F c1 = WithAlpha(pal_.accent, 0.24f * k);
            D2D1_COLOR_F c2 = WithAlpha(Mix(pal_.accent, pal_.dark ? Rgb(0x4F9CF9) : Rgb(0x9A72D0), 0.48f), 0.19f * k);
            g.RadialGlow(ax, ay, W * 0.52f, H * 0.44f, c1);
            g.RadialGlow(bx, by, W * 0.56f, H * 0.48f, c2);
            break;
        }
        case BgEffect::GeometricMesh: {
            g.RadialGlow(r.left + W * 0.5f, r.top + H * 0.15f, W * 0.65f, H * 0.65f, WithAlpha(pal_.accent, 0.12f * k));
            D2D1_COLOR_F lc = WithAlpha(pal_.accent, (pal_.dark ? 0.14f : 0.18f) * k);
            const float sp = 46.f;
            for (float d = -H; d < W + H; d += sp) {
                g.Line(r.left + d, r.top, r.left + d + H, r.bottom, lc, 0.8f);
                g.Line(r.left + d, r.bottom, r.left + d + H, r.top, lc, 0.8f);
            }
            break;
        }
        default: break;
    }
    g.PopClip();
}

void WizardView::PaintStepList(Graphics& g, const D2D1_RECT_F& r, bool vertical) {
    int n = (int)state_.steps.size();
    if (vertical) {
        float y = r.top;
        const float rowH = 38.f;
        for (int i = 0; i < n; ++i) {
            bool cur = i == state_.index, past = i < state_.index;
            float cy = y + rowH / 2;
            if (i + 1 < n) g.Line(r.left + 6, cy + 8, r.left + 6, cy + rowH - 8, past ? WithAlpha(pal_.accent, 0.6f) : WithAlpha(pal_.text2, 0.25f), 1.f);
            if (cur) {
                g.RadialGlow(r.left + 6, cy, 14, 14, WithAlpha(pal_.accent, 0.35f));
                g.FillCircle(r.left + 6, cy, 4.5f, pal_.accent);
            } else if (past) {
                g.FillCircle(r.left + 6, cy, 3.5f, WithAlpha(pal_.accent, 0.8f));
            } else {
                g.StrokeCircle(r.left + 6, cy, 3.5f, WithAlpha(pal_.text2, 0.6f), 1.f);
            }
            TextStyle ts; ts.size = 13.f; ts.weight = cur ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
            g.Text(StepTitle(state_.steps[i]), D2D1::RectF(r.left + 22, y, r.right, y + rowH), cur ? pal_.text : (past ? WithAlpha(pal_.text, 0.75f) : pal_.text2), ts);
            y += rowH;
        }
    } else {
        float gap = 6.f;
        float segW = (RW(r) - gap * (n - 1)) / std::max(1, n);
        for (int i = 0; i < n; ++i) {
            D2D1_RECT_F s = Rect(r.left + i * (segW + gap), (r.top + r.bottom) / 2 - 1.5f, segW, 3.f);
            D2D1_COLOR_F c = i < state_.index ? WithAlpha(pal_.accent, 0.7f) : (i == state_.index ? pal_.accent : WithAlpha(pal_.text2, 0.25f));
            g.FillRound(s, 1.5f, c);
        }
    }
}

void WizardView::PaintProgressBar(Graphics& g, const D2D1_RECT_F& r, float v) {
    v = std::max(0.f, std::min(1.f, v));
    float rad = std::min(cfg_.theme.cornerRadius, RH(r) / 2);
    switch (cfg_.theme.progress) {
        case ProgressStyle::Line: {
            float cy = (r.top + r.bottom) / 2;
            g.FillRect(D2D1::RectF(r.left, cy - 1, r.right, cy + 1), WithAlpha(pal_.text2, 0.22f));
            g.FillRect(D2D1::RectF(r.left, cy - 1, r.left + RW(r) * v, cy + 1), pal_.accent);
            if (v > 0.001f) g.FillCircle(r.left + RW(r) * v, cy, 3.f, pal_.accent);
            break;
        }
        case ProgressStyle::Glow: {
            g.FillRound(r, rad, pal_.surface2);
            g.StrokeRound(r, rad, pal_.border, 1.f);
            if (v > 0.001f) {
                D2D1_RECT_F f = D2D1::RectF(r.left, r.top, r.left + std::max(RH(r), RW(r) * v), r.bottom);
                g.FillGradient(f, rad, Mix(pal_.accent, pal_.bg, 0.35f), Mix(pal_.accent, Rgb(0xFFFFFF), 0.25f), false);
                g.RadialGlow(f.right - RH(r) / 2, (r.top + r.bottom) / 2, RH(r) * 2.4f, RH(r) * 1.6f, WithAlpha(pal_.accent, 0.45f));
            }
            break;
        }
        case ProgressStyle::Segmented: {
            const int segs = 28;
            float gap = 3.f, w = (RW(r) - gap * (segs - 1)) / segs;
            float filled = v * segs;
            for (int i = 0; i < segs; ++i) {
                D2D1_RECT_F s = Rect(r.left + i * (w + gap), r.top, w, RH(r));
                float t = std::max(0.f, std::min(1.f, filled - i));
                g.FillRound(s, std::min(rad, 2.f), WithAlpha(pal_.text2, 0.18f));
                if (t > 0) g.FillRound(s, std::min(rad, 2.f), WithAlpha(pal_.accent, t));
            }
            break;
        }
    }
}

// ------------------------------------------------------------------------- paint
void WizardView::Paint(Graphics& g, const D2D1_RECT_F& b) {
    bounds_ = b;
    zones_.clear();
    dirEditRect_ = D2D1::RectF(0, 0, 0, 0);
    pal_ = Palette::From(cfg_.theme.colors);
    float R = cfg_.theme.cornerRadius;
    float dim = std::max(0.f, std::min(1.f, cfg_.theme.backgroundDim));
    float W = RW(b), H = RH(b);
    g.PushClip(b);
    g.FillRect(b, pal_.bg);

    TextStyle nameStyle; nameStyle.size = 17.f; nameStyle.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; nameStyle.display = true;
    TextStyle smallStyle; smallStyle.size = 11.5f;

    D2D1_RECT_F content{}, nav{};
    switch (cfg_.theme.layout) {
        case LayoutKind::SplitSidebar: {
            float sw = std::min(250.f, W * 0.33f);
            D2D1_RECT_F side = D2D1::RectF(b.left, b.top, b.left + sw, b.bottom);
            D2D1_RECT_F mainArea = D2D1::RectF(side.right, b.top, b.right, b.bottom);
            PaintBgEffect(g, mainArea);
            if (bg_.Valid()) {
                g.DrawImageCover(bg_, side, 1.f);
                g.FillGradient(side, 0, WithAlpha(pal_.surface, dim * 0.55f), WithAlpha(pal_.surface, std::min(1.f, dim + 0.28f)), true);
                g.Vignette(side, pal_.bg, dim * 0.65f);
            } else {
                g.FillGradient(side, 0, pal_.surface2, pal_.surface, true);
                PaintBgEffect(g, side);
            }
            g.Line(side.right - 0.5f, side.top, side.right - 0.5f, side.bottom, pal_.border, 1.f);
            PaintLogoMark(g, Rect(side.left + 26, side.top + 32, 44, 44));
            g.Text(cfg_.appName, D2D1::RectF(side.left + 26, side.top + 86, side.right - 16, side.top + 112), pal_.text, nameStyle);
            g.Text(std::wstring(T(lang_, L"Sürüm ", L"Version ")) + cfg_.version, D2D1::RectF(side.left + 26, side.top + 112, side.right - 16, side.top + 130), pal_.text2, smallStyle);
            PaintStepList(g, D2D1::RectF(side.left + 26, side.top + 160, side.right - 12, side.bottom - 50), true);
            g.Text(cfg_.publisher, D2D1::RectF(side.left + 26, side.bottom - 40, side.right - 16, side.bottom - 18), WithAlpha(pal_.text2, 0.8f), smallStyle);
            content = D2D1::RectF(side.right + 40, b.top + 54, b.right - 40, b.bottom - 84);
            nav = D2D1::RectF(side.right, b.bottom - 68, b.right, b.bottom);
            g.Line(nav.left, nav.top + 0.5f, nav.right, nav.top + 0.5f, pal_.border, 1.f);
            break;
        }
        case LayoutKind::HeroBanner: {
            float bh = std::min(160.f, H * 0.34f);
            D2D1_RECT_F ban = D2D1::RectF(b.left, b.top, b.right, b.top + bh);
            D2D1_RECT_F bodyArea = D2D1::RectF(b.left, ban.bottom, b.right, b.bottom);
            PaintBgEffect(g, bodyArea);
            if (bg_.Valid()) {
                g.DrawImageCover(bg_, ban, 1.f);
                g.FillGradient(ban, 0, WithAlpha(pal_.bg, dim * 0.45f), WithAlpha(pal_.bg, std::min(1.f, dim + 0.30f)), true);
                g.Vignette(ban, pal_.bg, dim * 0.6f);
            } else {
                g.FillGradient(ban, 0, pal_.surface2, pal_.bg, true);
                PaintBgEffect(g, ban);
            }
            g.Line(ban.left, ban.bottom - 0.5f, ban.right, ban.bottom - 0.5f, pal_.border, 1.f);
            PaintLogoMark(g, Rect(ban.left + 36, ban.bottom - 82, 48, 48));
            TextStyle big = nameStyle; big.size = 24.f;
            g.Text(cfg_.appName, D2D1::RectF(ban.left + 98, ban.bottom - 86, ban.right - 40, ban.bottom - 54), pal_.text, big);
            g.Text(std::wstring(T(lang_, L"Sürüm ", L"Version ")) + cfg_.version + L"  ·  " + cfg_.publisher, D2D1::RectF(ban.left + 98, ban.bottom - 54, ban.right - 40, ban.bottom - 32), pal_.text2, smallStyle);
            PaintStepList(g, D2D1::RectF(ban.left + 40, ban.bottom + 18, ban.right - 40, ban.bottom + 24), false);
            content = D2D1::RectF(b.left + 40, ban.bottom + 42, b.right - 40, b.bottom - 80);
            nav = D2D1::RectF(b.left, b.bottom - 68, b.right, b.bottom);
            break;
        }
        case LayoutKind::MinimalCard: {
            if (bg_.Valid()) {
                g.DrawImageCover(bg_, b, 1.f);
                g.FillRect(b, WithAlpha(pal_.bg, dim * 0.6f));
                g.Vignette(b, pal_.bg, dim * 0.85f);
            }
            PaintBgEffect(g, b);
            float cw = std::min(580.f, W - 80), ch = H - 96;
            D2D1_RECT_F card = Rect(b.left + (W - cw) / 2, b.top + 52, cw, ch);
            g.Shadow(card, R, 18.f, pal_.dark ? 1.f : 0.5f);
            g.FillRound(card, R, pal_.surface);
            g.StrokeRound(card, R, pal_.border, 1.f);
            PaintLogoMark(g, Rect(card.left + 26, card.top + 22, 28, 28));
            TextStyle hdr = nameStyle; hdr.size = 14.f;
            g.Text(cfg_.appName, D2D1::RectF(card.left + 62, card.top + 22, card.right - 160, card.top + 50), pal_.text, hdr);
            PaintStepList(g, D2D1::RectF(card.right - 26 - 120, card.top + 34, card.right - 26, card.top + 38), false);
            g.Line(card.left + 26, card.top + 66.5f, card.right - 26, card.top + 66.5f, pal_.border, 1.f);
            content = D2D1::RectF(card.left + 34, card.top + 86, card.right - 34, card.bottom - 76);
            nav = D2D1::RectF(card.left, card.bottom - 66, card.right, card.bottom);
            break;
        }
    }

    // Page transition: slight horizontal slide + opacity fade (skip layer at rest for crisp ClearType).
    float a = pageAnim_.value;
    float ease = 1.f - (1.f - a) * (1.f - a);
    float dx = (1.f - ease) * 26.f * (float)pageDir_;
    size_t zoneStart = zones_.size();
    if (ease < 0.995f) {
        D2D1_RECT_F layerR = D2D1::RectF(content.left - 30, content.top - 10, content.right + 30, content.bottom + 10);
        g.PushLayer(layerR, std::max(0.02f, ease));
        g.SetTransform(D2D1::Matrix3x2F::Translation(dx, 0));
        PaintContent(g, content);
        g.SetTransform(D2D1::Matrix3x2F::Identity());
        g.PopLayer();
        for (size_t i = zoneStart; i < zones_.size(); ++i) { zones_[i].r.left += dx; zones_[i].r.right += dx; }
        if (dirEditRect_.right > dirEditRect_.left) { dirEditRect_.left += dx; dirEditRect_.right += dx; }
    } else {
        PaintContent(g, content);
    }

    PaintNav(g, nav);
    g.PopClip();
}

void WizardView::PaintNav(Graphics& g, const D2D1_RECT_F& r) {
    float y = (r.top + r.bottom) / 2 - 18, h = 36;
    WizardStep s = Current();
    bool installingNow = s == WizardStep::Progress && !state_.done;
    bool finishing = s == WizardStep::Finish || (s == WizardStep::Progress && state_.done);
    D2D1_RECT_F next = Rect(r.right - 28 - 128, y, 128, h);
    Button(g, Z_NEXT, next, NextLabel(), true, CanGoNext() && !installingNow);
    if (!finishing) {
        bool canBack = state_.index > 0 && s != WizardStep::Progress;
        if (canBack) Button(g, Z_BACK, Rect(next.left - 12 - 100, y, 100, h), T(lang_, L"Geri", L"Back"), false, true);
        Button(g, Z_CANCEL, Rect(r.left + 28, y, 96, h), T(lang_, L"İptal", L"Cancel"), false, true);
    }
}

void WizardView::PaintContent(Graphics& g, const D2D1_RECT_F& r) {
    TextStyle eyebrow; eyebrow.size = 11.f; eyebrow.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    TextStyle title; title.size = 25.f; title.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; title.display = true; title.wrap = true; title.valign = ParaAlign::Top; title.ellipsis = false;
    TextStyle body; body.size = 13.5f; body.wrap = true; body.valign = ParaAlign::Top; body.ellipsis = false;
    TextStyle small; small.size = 12.f;
    float W = RW(r);
    auto header = [&](const std::wstring& eb, const std::wstring& t) -> float {
        g.Text(eb, D2D1::RectF(r.left, r.top, r.right, r.top + 16), pal_.accent, eyebrow);
        D2D1_SIZE_F ts = g.Measure(t, title, W);
        g.Text(t, D2D1::RectF(r.left, r.top + 22, r.right, r.top + 22 + ts.height + 4), pal_.text, title);
        return r.top + 22 + ts.height + 14;
    };

    std::wstring stepEb = std::wstring(T(lang_, L"ADIM ", L"STEP ")) + std::to_wstring(state_.index + 1);

    switch (Current()) {
        case WizardStep::Welcome: {
            std::wstring wt = lang_ == Lang::Tr ? (cfg_.appName + L" kurulumuna hoş geldiniz") : (L"Welcome to " + cfg_.appName + L" Setup");
            float y = header(T(lang_, L"KURULUM SİHİRBAZI", L"SETUP WIZARD"), wt);
            std::wstring t = lang_ == Lang::Tr
                ? (L"Bu sihirbaz " + cfg_.appName + L" " + cfg_.version + L" sürümünü bilgisayarınıza kuracak. Devam etmeden önce diğer uygulamaları kapatmanız önerilir.")
                : (L"This wizard will install " + cfg_.appName + L" " + cfg_.version + L" on your computer. It is recommended to close other applications before continuing.");
            D2D1_SIZE_F bs = g.Measure(t, body, W);
            g.Text(t, D2D1::RectF(r.left, y, r.right, y + bs.height + 4), pal_.text2, body);
            y += bs.height + 26;
            const std::wstring labels[3] = {T(lang_, L"YAYINCI", L"PUBLISHER"), T(lang_, L"SÜRÜM", L"VERSION"), T(lang_, L"BOYUT", L"SIZE")};
            const std::wstring values[3] = {cfg_.publisher, cfg_.version, FormatBytes(cfg_.totalInstallSize)};
            float cw = (W - 24) / 3;
            for (int i = 0; i < 3; ++i) {
                D2D1_RECT_F c = Rect(r.left + i * (cw + 12), y, cw, 58);
                g.FillRound(c, cfg_.theme.cornerRadius, pal_.surface2);
                g.StrokeRound(c, cfg_.theme.cornerRadius, pal_.border, 1.f);
                TextStyle l; l.size = 10.f; l.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
                g.Text(labels[i], D2D1::RectF(c.left + 14, c.top + 10, c.right - 10, c.top + 26), pal_.text2, l);
                TextStyle v; v.size = 14.f; v.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
                g.Text(values[i], D2D1::RectF(c.left + 14, c.top + 28, c.right - 10, c.top + 50), pal_.text, v);
            }
            break;
        }
        case WizardStep::License: {
            float y = header(stepEb, T(lang_, L"Lisans sözleşmesi", L"License agreement"));
            D2D1_RECT_F box = D2D1::RectF(r.left, y, r.right, r.bottom - 40);
            licenseRect_ = box;
            g.FillRound(box, cfg_.theme.cornerRadius, pal_.surface2);
            g.StrokeRound(box, cfg_.theme.cornerRadius, pal_.border, 1.f);
            D2D1_RECT_F inner = Inset(box, 16, 12);
            TextStyle lt = body; lt.size = 12.5f;
            D2D1_SIZE_F ls = g.Measure(cfg_.licenseText, lt, RW(inner) - 8);
            licenseMax_ = std::max(0.f, ls.height - RH(inner));
            licenseScroll_ = std::min(licenseScroll_, licenseMax_);
            g.PushClip(inner);
            g.Text(cfg_.licenseText, D2D1::RectF(inner.left, inner.top - licenseScroll_, inner.right - 8, inner.top - licenseScroll_ + ls.height + 4), pal_.text2, lt);
            g.PopClip();
            if (licenseMax_ > 0) {
                float th = RH(inner) * RH(inner) / (RH(inner) + licenseMax_);
                float ty = inner.top + (RH(inner) - th) * (licenseScroll_ / licenseMax_);
                g.FillRound(Rect(box.right - 7, ty, 3, th), 1.5f, WithAlpha(pal_.accent, 0.5f));
            }
            Check(g, Z_LICENSE, D2D1::RectF(r.left, r.bottom - 30, r.left + 380, r.bottom),
                  T(lang_, L"Lisans sözleşmesini kabul ediyorum", L"I accept the license agreement"), state_.licenseAccepted, false);
            break;
        }
        case WizardStep::Directory: {
            float y = header(stepEb, T(lang_, L"Kurulum konumu", L"Install location"));
            std::wstring d = lang_ == Lang::Tr
                ? (cfg_.appName + L" aşağıdaki klasöre kurulacak. Farklı bir klasör seçmek için Gözat'a tıklayın.")
                : (cfg_.appName + L" will be installed into the folder below. Click Browse to select a different folder.");
            D2D1_SIZE_F ds = g.Measure(d, body, W);
            g.Text(d, D2D1::RectF(r.left, y, r.right, y + ds.height + 4), pal_.text2, body);
            y += ds.height + 22;
            float rad = std::min(cfg_.theme.cornerRadius, 10.f);
            D2D1_RECT_F field = D2D1::RectF(r.left, y, r.right - 122, y + 38);
            g.FillRound(field, rad, pal_.surface2);
            g.StrokeRound(field, rad, editFocused ? WithAlpha(pal_.accent, 0.9f) : pal_.border, editFocused ? 1.4f : 1.f);
            if (editFocused) g.StrokeRound(Inset(field, -3, -3), rad + 3, WithAlpha(pal_.accent, 0.18f), 2.f);
            dirEditRect_ = Inset(field, 12, 9);
            if (previewMode) {
                TextStyle ft; ft.size = 13.f;
                g.Text(state_.installDir, dirEditRect_, pal_.text, ft);
            }
            Button(g, Z_BROWSE, D2D1::RectF(r.right - 110, y, r.right, y + 38), T(lang_, L"Gözat…", L"Browse…"), false, true);
            y += 54;
            std::wstring need = std::wstring(T(lang_, L"Gerekli alan: ", L"Required space: ")) + FormatBytes(cfg_.totalInstallSize);
            if (state_.freeKnown) need += std::wstring(T(lang_, L"     Kullanılabilir: ", L"     Available: ")) + FormatBytes(state_.freeBytes);
            bool insufficient = state_.freeKnown && state_.freeBytes < cfg_.totalInstallSize;
            g.Text(need, D2D1::RectF(r.left, y, r.right, y + 20), insufficient ? pal_.danger : pal_.text2, small);
            if (insufficient) g.Text(T(lang_, L"Seçilen sürücüde yeterli boş alan yok.", L"Not enough free space on the selected drive."),
                                     D2D1::RectF(r.left, y + 22, r.right, y + 42), pal_.danger, small);
            break;
        }
        case WizardStep::Components: {
            float y = header(stepEb, T(lang_, L"Ek seçenekler", L"Additional options"));
            const float rowH = 52;
            struct Row { int id; const wchar_t* label; const wchar_t* hint; bool on; };
            Row rows[2] = {
                {Z_DESKTOP, T(lang_, L"Masaüstü kısayolu oluştur", L"Create desktop shortcut"),
                 T(lang_, L"Uygulamaya masaüstünden hızlı erişim", L"Quick access from your desktop"), state_.desktop},
                {Z_STARTMENU, T(lang_, L"Başlat menüsü kısayolu oluştur", L"Create Start Menu shortcut"),
                 T(lang_, L"Başlat menüsünde uygulama klasörü", L"Application folder in the Start Menu"), state_.startMenu}};
            for (auto& row : rows) {
                D2D1_RECT_F card = D2D1::RectF(r.left, y, r.right, y + rowH);
                g.FillRound(card, cfg_.theme.cornerRadius, pal_.surface2);
                g.StrokeRound(card, cfg_.theme.cornerRadius, pal_.border, 1.f);
                Check(g, row.id, D2D1::RectF(card.left + 16, card.top, card.right - 16, card.top + rowH * 0.62f), row.label, row.on, true);
                TextStyle h; h.size = 11.f;
                g.Text(row.hint, D2D1::RectF(card.left + 70, card.top + rowH * 0.52f, card.right - 16, card.bottom - 4), pal_.text2, h);
                y += rowH + 10;
            }
            if (cfg_.options.registerUninstall)
                g.Text(T(lang_, L"Program Ekle/Kaldır kaydı ve kaldırıcı otomatik oluşturulacak.",
                                L"Add/Remove Programs entry and uninstaller will be created automatically."),
                       D2D1::RectF(r.left, y + 4, r.right, y + 24), pal_.text2, small);
            break;
        }
        case WizardStep::Progress: {
            std::wstring t = state_.done
                ? (state_.failed ? T(lang_, L"Kurulum başarısız", L"Installation failed") : T(lang_, L"Kurulum tamamlandı", L"Installation complete"))
                : T(lang_, L"Kuruluyor", L"Installing");
            float y = header(state_.phase.empty() ? T(lang_, L"LÜTFEN BEKLEYİN", L"PLEASE WAIT") : state_.phase, t);
            float v = state_.shownProgress.value;
            TextStyle pct; pct.size = 40.f; pct.weight = DWRITE_FONT_WEIGHT_LIGHT; pct.display = true;
            wchar_t buf[16]; swprintf(buf, 16, L"%d%%", (int)std::round(v * 100));
            g.Text(buf, D2D1::RectF(r.left, y, r.right, y + 54), pal_.text, pct);
            y += 66;
            float barH = cfg_.theme.progress == ProgressStyle::Line ? 8.f : 10.f;
            PaintProgressBar(g, D2D1::RectF(r.left, y, r.right, y + barH), v);
            y += barH + 16;
            g.Text(state_.failed ? state_.error : state_.currentFile, D2D1::RectF(r.left, y, r.right - 110, y + 20), state_.failed ? pal_.danger : pal_.text2, small);
            TextStyle sp = small; sp.align = TextAlign::Trailing;
            g.Text(state_.speedText, D2D1::RectF(r.right - 110, y, r.right, y + 20), pal_.text2, sp);
            break;
        }
        case WizardStep::Finish: {
            bool ok = !state_.failed;
            float cy = r.top + 34, cx = r.left + 30;
            g.RadialGlow(cx, cy, 46, 46, WithAlpha(ok ? pal_.accent : pal_.danger, 0.25f));
            g.StrokeCircle(cx, cy, 24, ok ? pal_.accent : pal_.danger, 1.5f);
            if (ok) {
                D2D1_POINT_2F pts[3] = {{cx - 10, cy}, {cx - 3, cy + 7}, {cx + 11, cy - 8}};
                g.Polyline(pts, 3, pal_.accent, 2.2f);
            } else {
                g.Line(cx - 8, cy - 8, cx + 8, cy + 8, pal_.danger, 2.f);
                g.Line(cx + 8, cy - 8, cx - 8, cy + 8, pal_.danger, 2.f);
            }
            float y = r.top + 82;
            TextStyle tt = title;
            std::wstring t = ok ? (cfg_.appName + T(lang_, L" hazır", L" is ready")) : T(lang_, L"Kurulum tamamlanamadı", L"Installation did not complete");
            D2D1_SIZE_F ts = g.Measure(t, tt, W);
            g.Text(t, D2D1::RectF(r.left, y, r.right, y + ts.height + 4), pal_.text, tt);
            y += ts.height + 10;
            std::wstring d = ok ? T(lang_, L"Kurulum başarıyla tamamlandı. Sihirbazı kapatmak için Bitir'e tıklayın.",
                                           L"Installation completed successfully. Click Finish to close this wizard.")
                                : state_.error;
            D2D1_SIZE_F ds = g.Measure(d, body, W);
            g.Text(d, D2D1::RectF(r.left, y, r.right, y + ds.height + 4), ok ? pal_.text2 : pal_.danger, body);
            y += ds.height + 24;
            if (ok && !cfg_.mainExe.empty())
                Check(g, Z_LAUNCH, D2D1::RectF(r.left, y, r.left + 360, y + 30),
                      lang_ == Lang::Tr ? (cfg_.appName + L" uygulamasını başlat") : (L"Launch " + cfg_.appName), state_.launchAfter, false);
            break;
        }
    }
}

// =====================================================================================
// InstallerWindow
// =====================================================================================
static const UINT_PTR kEditId = 101;
static const UINT kMsgAutoFinish = WM_APP + 1;

InstallerWindow::InstallerWindow(std::unique_ptr<LoadedSetup> setup) : setup_(std::move(setup)) {}

InstallerWindow::~InstallerWindow() {
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
    if (editFont_) DeleteObject(editFont_);
    if (editBrush_) DeleteObject(editBrush_);
}

bool InstallerWindow::Init(const InstallerLaunchArgs& launch) {
    const ProjectConfig& cfg = setup_->config;
    lang_ = ResolveLang(cfg.language);
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    if (!Create(cfg.appName + T(lang_, L" Kurulum", L" Setup"), 800, 520, false, icon)) return false;
    ApplyDwmTheme(Luminance(cfg.theme.colors.background) < 0.5f, cfg.theme.colors.border);
    view_.SetConfig(cfg);
    if (const uint8_t* p = setup_->AssetData(cfg.logoAsset)) view_.SetLogo(p, (size_t)cfg.logoAsset.size);
    if (const uint8_t* p = setup_->AssetData(cfg.backgroundAsset)) view_.SetBackground(p, (size_t)cfg.backgroundAsset.size);

    std::wstring initDir = launch.overrideDir.empty() ? ResolveInstallDir(cfg.installDir) : ResolveInstallDir(launch.overrideDir);
    float s = Scale();
    editFont_ = CreateFontW(-(int)std::lround(13.f * s), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    editBrush_ = CreateSolidBrush(RGB((cfg.theme.colors.surface2 >> 16) & 0xFF, (cfg.theme.colors.surface2 >> 8) & 0xFF, cfg.theme.colors.surface2 & 0xFF));
    edit_ = CreateWindowExW(0, L"EDIT", initDir.c_str(), WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                            0, 0, 10, 10, hwnd_, (HMENU)kEditId, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit_, WM_SETFONT, (WPARAM)editFont_, TRUE);
    SendMessageW(edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    WizardState& st = view_.State();
    st.installDir = initDir;
    if (launch.desktop >= 0) st.desktop = (launch.desktop != 0);
    if (launch.startMenu >= 0) st.startMenu = (launch.startMenu != 0);
    if (launch.launchAfter >= 0) st.launchAfter = (launch.launchAfter != 0);
    RefreshFreeSpace();

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    SyncEdit();
    if (cfg.theme.bgEffect == BgEffect::Aurora) RequestAnimation();
    if (launch.autoInstall) {
        for (size_t i = 0; i < st.steps.size(); ++i) {
            if (st.steps[i] == WizardStep::Progress) {
                view_.GoTo((int)i);
                StartInstall();
                break;
            }
        }
    }
    return true;
}

void InstallerWindow::OnDpiChanged(float scale) {
    if (editFont_) DeleteObject(editFont_);
    editFont_ = CreateFontW(-(int)std::lround(13.f * scale), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (edit_) {
        SendMessageW(edit_, WM_SETFONT, (WPARAM)editFont_, TRUE);
        SendMessageW(edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    }
    lastEditPx_ = {0, 0, 0, 0};
    SyncEdit();
}

void InstallerWindow::RefreshFreeSpace() {
    uint64_t fb = 0;
    WizardState& st = view_.State();
    st.freeKnown = GetFreeDiskSpace(st.installDir, fb);
    st.freeBytes = fb;
}

void InstallerWindow::SyncEdit() {
    if (!edit_) return;
    bool show = view_.Current() == WizardStep::Directory && view_.PageSettled();
    D2D1_RECT_F r = view_.DirEditRect();
    if (show && RW(r) > 10) {
        float s = Scale();
        int fontPx = (int)std::lround(17.f * s);
        int x = (int)std::lround(r.left * s), w = (int)std::lround(RW(r) * s);
        int cy = (int)std::lround((r.top + r.bottom) / 2 * s);
        RECT px{x, cy - fontPx / 2, x + w, cy - fontPx / 2 + fontPx};
        if (!lastEditVis_ || memcmp(&px, &lastEditPx_, sizeof px) != 0) {
            SetWindowPos(edit_, nullptr, px.left, px.top, px.right - px.left, px.bottom - px.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOCOPYBITS);
            lastEditPx_ = px;
            lastEditVis_ = true;
            RedrawWindow(edit_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
    } else if (lastEditVis_) {
        ShowWindow(edit_, SW_HIDE);
        lastEditVis_ = false;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void InstallerWindow::OnPaint(Graphics& g, float w, float h) {
    view_.Paint(g, D2D1::RectF(0, 0, w, h));
    PaintCaptionButtons(g, Palette::From(setup_->config.theme.colors), w);
}

bool InstallerWindow::OnAnimate(float dt) {
    WizardState& st = view_.State();
    if (st.installing) {
        uint64_t total = prog_.total.load(), done = prog_.done.load();
        st.progress = total ? (float)((double)done / (double)total) : 0.f;
        st.currentFile = prog_.File();
        st.phase = prog_.Phase();
        LARGE_INTEGER now, f; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&f);
        double secs = (double)(now.QuadPart - startTick_.QuadPart) / (double)f.QuadPart;
        if (secs > 0.2) {
            wchar_t buf[48]; swprintf(buf, 48, L"%.1f MB/s", done / (1024.0 * 1024.0) / secs);
            st.speedText = buf;
        }
        if (!closingPrompt_ && prog_.finished) {
            if (worker_.joinable()) worker_.join();
            st.installing = false;
            st.done = true;
            st.failed = !prog_.success;
            { std::lock_guard<std::mutex> l(prog_.mtx); st.error = prog_.error; }
            st.progress = st.failed ? st.progress : 1.f;
            st.phase = st.failed ? T(lang_, L"HATA", L"ERROR") : T(lang_, L"TAMAMLANDI", L"COMPLETE");
            if (!st.failed) st.currentFile = FormatBytes(prog_.total.load()) + T(lang_, L" kuruldu", L" installed");
            if (view_.State().index + 1 < (int)st.steps.size()) view_.Next();
            else if (!st.failed) PostMessageW(hwnd_, kMsgAutoFinish, 0, 0);
        }
    }
    bool more = view_.Animate(dt) || st.installing;
    SyncEdit();
    return more;
}

void InstallerWindow::OnMouseMove(float x, float y) { if (view_.MouseMove(x, y)) RequestAnimation(); }
void InstallerWindow::OnMouseLeave() { if (view_.MouseMove(-1000, -1000)) RequestAnimation(); }
void InstallerWindow::OnCaptureLost() { view_.CancelPress(); }
void InstallerWindow::OnMouseDown(float x, float y) {
    if (view_.Current() == WizardStep::Directory && lastEditVis_ && edit_ &&
        Contains(Inset(view_.DirEditRect(), -12.f, -9.f), x, y)) {
        ReleaseCapture();
        SetFocus(edit_);
        return;
    }
    view_.MouseDown(x, y);
}
void InstallerWindow::OnMouseUp(float x, float y) { HandleAction(view_.MouseUp(x, y)); }
void InstallerWindow::OnMouseWheel(float x, float y, float d) { if (view_.MouseWheel(x, y, d)) Invalidate(); }

bool InstallerWindow::IsCaptionArea(float x, float y) { return y < captionHeight_ && !view_.IsInteractive(x, y); }

void InstallerWindow::HandleAction(WizardAction a) {
    WizardState& st = view_.State();
    switch (a) {
        case WizardAction::None: return;
        case WizardAction::Next: if (view_.CanGoNext()) view_.Next(); break;
        case WizardAction::Back: view_.Back(); break;
        case WizardAction::Cancel: PostMessageW(hwnd_, WM_CLOSE, 0, 0); return;
        case WizardAction::Browse: {
            std::wstring dir;
            if (PickFolder(hwnd_, st.installDir, dir, T(lang_, L"Kurulum klasörünü seçin", L"Select installation folder"))) {
                std::wstring app = SanitizeName(setup_->config.appName);
                if (_wcsicmp(PathFileName(dir).c_str(), app.c_str()) != 0) dir = PathJoin(dir, app);
                SetWindowTextW(edit_, dir.c_str());
                st.installDir = dir;
                RefreshFreeSpace();
            }
            break;
        }
        case WizardAction::Install:
            if (!view_.CanGoNext()) return;
            if (!IsProcessElevated() && (setup_->config.options.requireAdmin || DirectoryNeedsElevation(st.installDir))) {
                std::wstring args = L"--auto-install --dir=\"" + ResolveInstallDir(st.installDir) + L"\""
                                  + L" --desktop=" + (st.desktop ? L"1" : L"0")
                                  + L" --startmenu=" + (st.startMenu ? L"1" : L"0")
                                  + L" --launch=" + (st.launchAfter ? L"1" : L"0");
                if (RelaunchElevated(GetSelfPath(), args)) {
                    st.done = true;
                    DestroyWindow(hwnd_);
                    return;
                }
                ShowThemedMessage(hwnd_, setup_->config.theme, lang_, DialogKind::Warning, setup_->config.appName,
                                  T(lang_, L"Seçilen klasöre kurulum için yönetici izni gerekiyor. Farklı bir klasör seçebilir veya yeniden deneyebilirsiniz.",
                                           L"Administrator privileges are required to install to the selected folder. You can choose another folder or try again."));
                return;
            }
            view_.Next();
            StartInstall();
            break;
        case WizardAction::Finish: {
            std::wstring exe = InstalledMainExe(*setup_, ResolveInstallDir(st.installDir));
            if (st.done && !st.failed && st.launchAfter && !exe.empty() && FileExists(exe)) LaunchFile(exe, PathParent(exe));
            st.done = true;
            DestroyWindow(hwnd_);
            return;
        }
        case WizardAction::ToggleLicense: st.licenseAccepted = !st.licenseAccepted; break;
        case WizardAction::ToggleDesktop: st.desktop = !st.desktop; break;
        case WizardAction::ToggleStartMenu: st.startMenu = !st.startMenu; break;
        case WizardAction::ToggleLaunch: st.launchAfter = !st.launchAfter; break;
    }
    RequestAnimation();
    Invalidate();
}

void InstallerWindow::StartInstall() {
    if (worker_.joinable()) worker_.join();
    WizardState& st = view_.State();
    st.installing = true;
    st.done = st.failed = false;
    st.progress = 0;
    st.shownProgress.Set(0);
    cancel_ = false;
    prog_.finished = false;
    prog_.success = false;
    QueryPerformanceCounter(&startTick_);
    InstallOptions opt;
    opt.targetDir = st.installDir;
    opt.desktopShortcut = st.desktop;
    opt.startMenuShortcut = st.startMenu;
    opt.registerUninstall = setup_->config.options.registerUninstall;
    worker_ = std::thread([this, opt]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::wstring err;
        RunInstall(*setup_, opt, &prog_, &cancel_, log_, err);
        CoUninitialize();
    });
    RequestAnimation();
}

bool InstallerWindow::OnCloseRequest() {
    WizardState& st = view_.State();
    if (st.installing) {
        closingPrompt_ = true;
        bool yes = ShowThemedMessage(hwnd_, setup_->config.theme, lang_, DialogKind::Warning,
                                     setup_->config.appName,
                                     T(lang_, L"Kurulum devam ediyor. İptal edilsin mi? Yapılan değişiklikler geri alınacak.",
                                              L"Installation is in progress. Cancel now? All changes will be rolled back."),
                                     true);
        closingPrompt_ = false;
        if (!yes) {
            if (prog_.finished) RequestAnimation();
            return false;
        }
        cancel_ = true;
        if (worker_.joinable()) worker_.join();
        return true;
    }
    if (st.done) return true;
    return ShowThemedMessage(hwnd_, setup_->config.theme, lang_, DialogKind::Question,
                             setup_->config.appName,
                             T(lang_, L"Kurulum sihirbazından çıkmak istiyor musunuz?",
                                      L"Are you sure you want to exit Setup?"),
                             true);
}

LRESULT InstallerWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    if (msg == kMsgAutoFinish) {
        HandleAction(WizardAction::Finish);
        handled = true;
        return 0;
    }
    if (msg == WM_CTLCOLOREDIT && (HWND)lp == edit_) {
        const ThemeColors& c = setup_->config.theme.colors;
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB((c.text >> 16) & 0xFF, (c.text >> 8) & 0xFF, c.text & 0xFF));
        SetBkColor(dc, RGB((c.surface2 >> 16) & 0xFF, (c.surface2 >> 8) & 0xFF, c.surface2 & 0xFF));
        handled = true;
        return (LRESULT)editBrush_;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == kEditId) {
        WORD code = HIWORD(wp);
        if (code == EN_CHANGE) {
            int n = GetWindowTextLengthW(edit_);
            std::wstring t(n + 1, L'\0');
            GetWindowTextW(edit_, &t[0], n + 1);
            t.resize(n);
            view_.State().installDir = t;
            RefreshFreeSpace();
            Invalidate();
        } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
            view_.editFocused = code == EN_SETFOCUS;
            Invalidate();
        }
        handled = true;
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        if (view_.CanGoNext()) {
            WizardStep cur = view_.Current();
            bool isFinish = cur == WizardStep::Finish ||
                            (cur == WizardStep::Progress && view_.State().done && view_.State().index + 1 >= (int)view_.State().steps.size());
            HandleAction(isFinish ? WizardAction::Finish : (view_.IsLastBeforeInstall() ? WizardAction::Install : WizardAction::Next));
        }
        handled = true;
        return 0;
    }
    handled = false;
    return 0;
}

}} // namespace obk::ui
