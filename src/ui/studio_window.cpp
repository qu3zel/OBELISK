#include "studio_window.h"
#include "themed_dialogs.h"
#include "../core/shell_ops.h"
#include <shellapi.h>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace obk { namespace ui {

static const float kPreviewW = 800.f, kPreviewH = 520.f;
static const float kSidebarW = 432.f;
static const UINT_PTR kEditBaseId = 2000;
static const int kFocusZoneBase = 10000;
static const UINT kMsgBuildFinished = WM_APP + 1;
static const UINT kMsgFirstRunPrompt = WM_APP + 2;
static const int kTourSteps = 6;

namespace {

std::wstring ToCrLf(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size() + 32);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n' && (i == 0 || s[i - 1] != L'\r')) o.push_back(L'\r');
        o.push_back(s[i]);
    }
    return o;
}

std::wstring StripCr(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size());
    for (wchar_t c : s) if (c != L'\r') o.push_back(c);
    return o;
}

uint32_t MixRgb(uint32_t a, uint32_t b, float t) {
    auto ch = [&](int sh) -> uint32_t {
        float va = (float)((a >> sh) & 0xFF), vb = (float)((b >> sh) & 0xFF);
        int v = (int)std::lround(va + (vb - va) * t);
        return (uint32_t)std::max(0, std::min(255, v));
    };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

const uint32_t kSwatches[4][12] = {
    {0x0B0C0F, 0x111113, 0x061C17, 0x0A1020, 0x160D1A, 0x181410,
     0x000000, 0x1C1E26, 0xEEF1F5, 0xF7F5F0, 0xEAECEF, 0xFFFFFF},
    {0x13151A, 0x1A1A1E, 0x0B2A22, 0x111B33, 0x221528, 0x241E18,
     0x0A0A0A, 0x252834, 0xFFFFFF, 0xEFECE4, 0xDCE1E8, 0xF4F6FA},
    {0xD4B475, 0xC8A96A, 0xC8323C, 0xE9DFC4, 0xFFFFFF, 0x6E7B90,
     0x3B82F6, 0x10B981, 0xF59E0B, 0xA855F7, 0x06B6D4, 0xEC4899},
    {0xF0EEE9, 0xFFFFFF, 0xF2EFEF, 0xF3EEDF, 0xE2E8F0, 0xD4D4D8,
     0x1B1F27, 0x0F172A, 0x18181B, 0x27272A, 0x334155, 0x000000},
};

void SectionTitle(Graphics& g, const Palette& pal, const std::wstring& t, float x, float y, float w) {
    TextStyle s; s.size = 10.5f; s.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    g.Text(t, D2D1::RectF(x, y, x + w, y + 16), pal.accent, s);
}

D2D1_RECT_F IntersectRectF(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
    return D2D1::RectF(std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom));
}

const wchar_t* BgEffectLabel(BgEffect e, Lang l) {
    switch (e) {
        case BgEffect::None: return T(l, L"Yok", L"None");
        case BgEffect::AmbientGlow: return T(l, L"Parıltı", L"Glow");
        case BgEffect::DotGrid: return T(l, L"Nokta", L"Dot Grid");
        case BgEffect::Aurora: return L"Aurora";
        case BgEffect::GeometricMesh: return T(l, L"Geometrik", L"Mesh");
    }
    return L"";
}

} // namespace

// ========================================================================= lifecycle
StudioWindow::StudioWindow() : settings_(LoadStudioSettings()) {
    lang_ = ResolveLang(settings_.language);
    cfg_.licenseText = DefaultLicenseText(lang_);
}

StudioWindow::~StudioWindow() {
    buildCancel_ = true;
    if (buildThread_.joinable()) buildThread_.join();
    if (editFont_) DeleteObject(editFont_);
    if (editBrush_) DeleteObject(editBrush_);
}

bool StudioWindow::Init(const std::wstring& projectToOpen) {
    showMaximize_ = true;
    captionHeight_ = 44.f;
    minSize_ = D2D1::SizeF(1120.f, 700.f);
    if (!projectToOpen.empty()) {
        std::wstring err;
        if (LoadProjectFile(projectToOpen, cfg_, err)) projectPath_ = projectToOpen;
    }
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    if (!Create(L"OBELISK Builder Studio", 1380, 860, true, icon, nullptr, false, settings_.uiScale)) return false;
    ApplyDwmTheme(true, 0x3A3328);
    pal_ = StudioPalette();
    preview_.previewMode = true;

    CreateEdits();
    RecalcSources();
    PopulateEditsFromConfig();
    ApplyConfigToPreview(true);
    MarkClean();
    tabAnim_.Set((float)tab_);
    DragAcceptFiles(hwnd_, TRUE);

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    if (cfg_.theme.bgEffect == BgEffect::Aurora) RequestAnimation();
    if (!settings_.tutorialSeen) PostMessageW(hwnd_, kMsgFirstRunPrompt, 0, 0);
    return true;
}

// ========================================================================= native EDIT controls
void StudioWindow::RecreateEditFont(float scale) {
    if (editFont_) DeleteObject(editFont_);
    editFont_ = CreateFontW(-(int)std::lround(12.5f * scale), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    for (int i = 0; i < ED_COUNT; ++i)
        if (edits_[i]) {
            SendMessageW(edits_[i], WM_SETFONT, (WPARAM)editFont_, TRUE);
            SendMessageW(edits_[i], EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        }
}

void StudioWindow::UpdateEditPlaceholders() {
    if (edits_[ED_MAIN_EXE])
        SendMessageW(edits_[ED_MAIN_EXE], 0x1501 /* EM_SETCUEBANNER */, FALSE,
                     (LPARAM)T(lang_, L"Otomatik algılanır (örn. bin\\App.exe)", L"Auto-detected (e.g. bin\\App.exe)"));
}

void StudioWindow::CreateEdits() {
    editBrush_ = CreateSolidBrush(RGB(0x14, 0x16, 0x1B));
    RecreateEditFont(Scale());
    HINSTANCE inst = GetModuleHandleW(nullptr);
    for (int i = 0; i < ED_COUNT; ++i) {
        bool multi = (i == ED_LICENSE);
        editMultiline_[i] = multi;
        DWORD style = WS_CHILD | WS_TABSTOP | (multi ? (ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN) : ES_AUTOHSCROLL);
        edits_[i] = CreateWindowExW(0, L"EDIT", L"", style, 0, 0, multi ? 360 : 200, multi ? 106 : 20, hwnd_, (HMENU)(kEditBaseId + i), inst, nullptr);
        SendMessageW(edits_[i], WM_SETFONT, (WPARAM)editFont_, TRUE);
        SendMessageW(edits_[i], EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        if (i >= ED_HEX_BG && i <= ED_HEX_TEXT) SendMessageW(edits_[i], EM_SETLIMITTEXT, 7, 0);
        lastEditPx_[i] = {0, 0, 0, 0};
        lastEditVis_[i] = false;
    }
    UpdateEditPlaceholders();
}

std::wstring StudioWindow::ReadEditText(EditSlot slot) const {
    HWND h = edits_[slot];
    if (!h) return L"";
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}

void StudioWindow::SetEditText(EditSlot slot, const std::wstring& text) {
    if (!edits_[slot]) return;
    syncingEdits_ = true;
    SetWindowTextW(edits_[slot], text.c_str());
    syncingEdits_ = false;
}

void StudioWindow::PopulateHexEdits() {
    SetEditText(ED_HEX_BG, FromUtf8(ColorToHex(cfg_.theme.colors.background)));
    SetEditText(ED_HEX_SURFACE, FromUtf8(ColorToHex(cfg_.theme.colors.surface)));
    SetEditText(ED_HEX_ACCENT, FromUtf8(ColorToHex(cfg_.theme.colors.accent)));
    SetEditText(ED_HEX_TEXT, FromUtf8(ColorToHex(cfg_.theme.colors.text)));
}

void StudioWindow::PopulateEditsFromConfig() {
    SetEditText(ED_APP_NAME, cfg_.appName);
    SetEditText(ED_VERSION, cfg_.version);
    SetEditText(ED_PUBLISHER, cfg_.publisher);
    SetEditText(ED_INSTALL_DIR, cfg_.installDir);
    SetEditText(ED_MAIN_EXE, cfg_.mainExe);
    PopulateHexEdits();
    SetEditText(ED_LICENSE, ToCrLf(cfg_.licenseText));
}

void StudioWindow::HideAllEdits() {
    for (int i = 0; i < ED_COUNT; ++i) {
        if (edits_[i] && lastEditVis_[i]) {
            ShowWindow(edits_[i], SW_HIDE);
            lastEditVis_[i] = false;
        }
    }
    if (focusedEdit_ >= 0) { focusedEdit_ = -1; if (hwnd_) SetFocus(hwnd_); }
}

void StudioWindow::SyncEdits() {
    float s = Scale();
    int linePx = (int)std::lround(17.f * s);
    bool anyMovedOrHidden = false;
    for (int i = 0; i < ED_COUNT; ++i) {
        if (!edits_[i]) continue;
        bool show = !tourActive_ && editWanted_[i] && RW(editRects_[i]) > 8.f && RH(editRects_[i]) > 8.f;
        if (show) {
            D2D1_RECT_F r = editRects_[i];
            RECT px{};
            if (editMultiline_[i]) {
                px.left = (LONG)std::lround((r.left + 8) * s);
                px.top = (LONG)std::lround((r.top + 6) * s);
                px.right = (LONG)std::lround((r.right - 6) * s);
                px.bottom = (LONG)std::lround((r.bottom - 6) * s);
            } else {
                int cy = (int)std::lround(((r.top + r.bottom) * 0.5f) * s);
                px.left = (LONG)std::lround((r.left + 9) * s);
                px.right = (LONG)std::lround((r.right - 9) * s);
                px.top = cy - linePx / 2;
                px.bottom = px.top + linePx;
            }
            bool wasVis = lastEditVis_[i];
            bool moved = wasVis && memcmp(&px, &lastEditPx_[i], sizeof(RECT)) != 0;
            if (!wasVis || moved) {
                SetWindowPos(edits_[i], nullptr, px.left, px.top, std::max<LONG>(4, px.right - px.left),
                             std::max<LONG>(4, px.bottom - px.top),
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOCOPYBITS);
                lastEditPx_[i] = px;
                lastEditVis_[i] = true;
                RedrawWindow(edits_[i], nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                if (moved) anyMovedOrHidden = true;
            }
        } else if (lastEditVis_[i]) {
            ShowWindow(edits_[i], SW_HIDE);
            lastEditVis_[i] = false;
            if (focusedEdit_ == i) { focusedEdit_ = -1; SetFocus(hwnd_); }
            anyMovedOrHidden = true;
        }
    }
    if (anyMovedOrHidden) {
        // Parent was painted with WS_CLIPCHILDREN around old child rects; schedule one clean repaint at the new rects.
        InvalidateRect(hwnd_, nullptr, FALSE);
        for (int i = 0; i < ED_COUNT; ++i)
            if (lastEditVis_[i]) InvalidateRect(edits_[i], nullptr, TRUE);
    }
}

void StudioWindow::OnEditChanged(EditSlot slot) {
    if (syncingEdits_) return;
    std::wstring val = ReadEditText(slot);
    switch (slot) {
        case ED_APP_NAME: cfg_.appName = val; ApplyConfigToPreview(); break;
        case ED_VERSION: cfg_.version = val; ApplyConfigToPreview(); break;
        case ED_PUBLISHER: cfg_.publisher = val; ApplyConfigToPreview(); break;
        case ED_INSTALL_DIR: cfg_.installDir = val; ApplyConfigToPreview(); break;
        case ED_MAIN_EXE: cfg_.mainExe = val; ApplyConfigToPreview(); break;
        case ED_LICENSE: cfg_.licenseText = StripCr(val); ApplyConfigToPreview(); break;
        case ED_HEX_BG:
        case ED_HEX_SURFACE:
        case ED_HEX_ACCENT:
        case ED_HEX_TEXT: {
            uint32_t rgb = 0;
            if (HexToColor(ToUtf8(val), rgb)) ApplyCustomColor(slot - ED_HEX_BG, rgb, false);
            break;
        }
        default: break;
    }
}

void StudioWindow::ApplyCustomColor(int slot, uint32_t rgb, bool updateHexEdit) {
    ThemeColors& c = cfg_.theme.colors;
    bool dark = Luminance(slot == 0 ? rgb : c.background) < 0.5f;
    switch (slot) {
        case 0:
            c.background = rgb;
            // Keep text readable when user flips background between dark and light extremes.
            if (!dark && Luminance(c.text) > 0.62f) {
                c.text = 0x1B1F27;
                SetEditText(ED_HEX_TEXT, FromUtf8(ColorToHex(c.text)));
            } else if (dark && Luminance(c.text) < 0.35f) {
                c.text = 0xF0EEE9;
                SetEditText(ED_HEX_TEXT, FromUtf8(ColorToHex(c.text)));
            }
            c.text2 = MixRgb(c.text, c.background, 0.44f);
            break;
        case 1:
            c.surface = rgb;
            c.surface2 = dark ? MixRgb(rgb, 0xFFFFFF, 0.08f) : MixRgb(rgb, 0x000000, 0.06f);
            break;
        case 2:
            c.accent = rgb;
            c.border = rgb;
            break;
        case 3:
            c.text = rgb;
            c.text2 = MixRgb(rgb, c.background, 0.44f);
            break;
        default: return;
    }
    cfg_.theme.preset = T(lang_, L"Özel", L"Custom");
    if (updateHexEdit) SetEditText((EditSlot)(ED_HEX_BG + slot), FromUtf8(ColorToHex(rgb)));
    ApplyConfigToPreview();
}

void StudioWindow::OpenThemedColorPicker(int slot) {
    ThemeColors& c = cfg_.theme.colors;
    uint32_t cur = slot == 0 ? c.background : (slot == 1 ? c.surface : (slot == 2 ? c.accent : c.text));
    const wchar_t* titlesTr[4] = {L"Arka Plan Rengi", L"Yüzey Rengi", L"Vurgu Rengi", L"Metin Rengi"};
    const wchar_t* titlesEn[4] = {L"Background Color", L"Surface Color", L"Accent Color", L"Text Color"};
    ThemeConfig studioTheme;
    uint32_t picked = cur;
    if (ShowThemedColorPicker(hwnd_, studioTheme, lang_, T(lang_, titlesTr[slot], titlesEn[slot]), cur, picked, settings_.uiScale))
        ApplyCustomColor(slot, picked, true);
}

// ========================================================================= preview & sources
void StudioWindow::ApplyConfigToPreview(bool reloadImages) {
    ProjectConfig c = cfg_;
    if (!c.totalInstallSize) c.totalInstallSize = sourceBytes_ ? sourceBytes_ : (48ull << 20);
    // When setup language is "auto", follow Studio's active preview language so switching Studio lang updates preview naturally.
    if (_wcsicmp(c.language.c_str(), L"auto") == 0) c.language = (lang_ == Lang::Tr ? L"tr" : L"en");
    preview_.SetConfig(c);
    WizardState& st = preview_.State();
    st.installDir = ResolveInstallDir(c.installDir);
    st.desktop = c.options.desktopShortcut;
    st.startMenu = c.options.startMenuShortcut;
    st.launchAfter = c.options.launchAfterInstall;
    uint64_t fb = 0;
    st.freeKnown = GetFreeDiskSpace(st.installDir, fb);
    st.freeBytes = fb;
    if (reloadImages || loadedLogoPath_ != cfg_.logoPath) {
        loadedLogoPath_ = cfg_.logoPath;
        if (cfg_.logoPath.empty()) preview_.Logo().Reset();
        else preview_.Logo().LoadFromFile(cfg_.logoPath);
    }
    if (reloadImages || loadedBgPath_ != cfg_.backgroundPath) {
        loadedBgPath_ = cfg_.backgroundPath;
        if (cfg_.backgroundPath.empty()) preview_.Background().Reset();
        else preview_.Background().LoadFromFile(cfg_.backgroundPath);
    }
    if (cfg_.theme.bgEffect == BgEffect::Aurora) RequestAnimation();
    dirty_ = IsDirty();
    Invalidate();
}

void StudioWindow::RecalcSources() {
    std::vector<ArchiveSource> files;
    CollectSources(cfg_.sources, files, &sourceBytes_);
    sourceFiles_ = (uint32_t)files.size();
    detectedExes_.clear();
    for (auto& f : files) {
        const std::wstring& p = f.relativePath;
        if (p.size() > 4 && _wcsicmp(p.c_str() + p.size() - 4, L".exe") == 0) detectedExes_.push_back(p);
    }
    bool valid = false;
    for (auto& e : detectedExes_) if (_wcsicmp(e.c_str(), cfg_.mainExe.c_str()) == 0) valid = true;
    if (!valid && !detectedExes_.empty()) {
        cfg_.mainExe = detectedExes_[0];
        SetEditText(ED_MAIN_EXE, cfg_.mainExe);
    } else if (files.empty() && !cfg_.mainExe.empty()) {
        cfg_.mainExe.clear();
        SetEditText(ED_MAIN_EXE, L"");
    }
}

// ========================================================================= custom controls
bool StudioWindow::IsSidebarZone(int id) const {
    if (id == ID_BUILD || id == ID_PREVIEW_RESET) return false;
    if (id >= ID_STUDIO_LANG0 && id <= ID_TOUR_HELP) return false;
    if (id >= ID_TOUR_NEXT && id <= ID_TOUR_SKIP) return false;
    if (id >= ID_PREVIEW_STEP0 && id < ID_PREVIEW_STEP0 + 16) return false;
    return true;
}

void StudioWindow::Button(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool primary, bool enabled) {
    D2D1_RECT_F hit = IsSidebarZone(id) ? IntersectRectF(r, sidebarVp_) : r;
    if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, enabled});
    float h = enabled ? Hover(id) : 0.f, a = enabled ? 1.f : 0.38f;
    TextStyle ts; ts.size = 12.2f; ts.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; ts.align = TextAlign::Center;
    if (primary) {
        if (enabled && h > 0.01f) g.RadialGlow((r.left + r.right) / 2, r.bottom, RW(r) * 0.6f, RH(r), WithAlpha(pal_.accent, 0.32f * h));
        g.FillGradient(r, 8, WithAlpha(Mix(pal_.accent, Rgb(0xFFFFFF), 0.12f * h + 0.04f), a), WithAlpha(Mix(pal_.accent, Rgb(0x6B5530), 0.28f), a), true);
        g.Text(label, r, WithAlpha(Rgb(0x0B0C0F), a), ts);
    } else {
        g.FillRound(r, 7, WithAlpha(pal_.surface2, a));
        if (h > 0.01f) g.FillRound(r, 7, WithAlpha(pal_.text, 0.06f * h));
        g.StrokeRound(r, 7, WithAlpha(pal_.border, (0.22f + 0.32f * h) * a), 1.f);
        g.Text(label, r, WithAlpha(pal_.text, 0.92f * a), ts);
    }
}

void StudioWindow::Chip(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool active) {
    D2D1_RECT_F hit = IsSidebarZone(id) ? IntersectRectF(r, sidebarVp_) : r;
    if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, true});
    float h = Hover(id);
    TextStyle ts; ts.size = 11.4f; ts.align = TextAlign::Center; ts.weight = active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    g.FillRound(r, 7, active ? WithAlpha(pal_.accent, 0.15f) : WithAlpha(pal_.text, 0.03f + 0.045f * h));
    g.StrokeRound(r, 7, active ? WithAlpha(pal_.accent, 0.85f) : WithAlpha(pal_.border, 0.22f + 0.25f * h), 1.f);
    g.Text(label, r, active ? pal_.accent : WithAlpha(pal_.text, 0.85f), ts);
}

void StudioWindow::SmallIconBtn(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& sym, bool danger) {
    D2D1_RECT_F hit = IntersectRectF(r, sidebarVp_);
    if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, true});
    float h = Hover(id);
    D2D1_COLOR_F accent = danger ? pal_.danger : pal_.accent;
    g.FillRound(r, 6, h > 0.01f ? WithAlpha(accent, 0.14f * h) : WithAlpha(pal_.text, 0.03f));
    g.StrokeRound(r, 6, h > 0.01f ? WithAlpha(accent, 0.5f * h + 0.15f) : pal_.border, 1.f);
    TextStyle ts; ts.size = 12.f; ts.align = TextAlign::Center; ts.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    g.Text(sym, r, h > 0.2f ? accent : pal_.text2, ts);
}

void StudioWindow::EditBox(Graphics& g, EditSlot slot, const D2D1_RECT_F& box, const std::wstring& fallbackText, bool multiline) {
    bool focused = (focusedEdit_ == (int)slot);
    g.FillRound(box, 7, Rgb(0x14161B));
    if (focused) {
        g.StrokeRound(Inset(box, -2.5f, -2.5f), 9.5f, WithAlpha(pal_.accent, 0.16f), 2.5f);
        g.StrokeRound(box, 7, WithAlpha(pal_.accent, 0.92f), 1.3f);
    } else {
        g.StrokeRound(box, 7, pal_.border, 1.f);
    }
    bool fits = (box.top >= sidebarVp_.top + 1.f && box.bottom <= sidebarVp_.bottom - 1.f);
    if (fits) {
        editRects_[slot] = box;
        editWanted_[slot] = true;
        zones_.push_back({box, kFocusZoneBase + (int)slot, true});
    }
    if (!fits || tourActive_) {
        // Draw fallback text only when the native EDIT cannot be displayed (partially scrolled or behind tutorial scrim).
        float s = Scale();
        TextStyle ts;
        ts.size = (float)std::lround(12.5f * s) / s;
        ts.wrap = multiline;
        ts.ellipsis = !multiline;
        ts.valign = multiline ? ParaAlign::Top : ParaAlign::Middle;
        D2D1_RECT_F ir = multiline
            ? D2D1::RectF(box.left + 8.f, box.top + 6.f, box.right - 6.f, box.bottom - 6.f)
            : D2D1::RectF(box.left + 9.f, box.top, box.right - 9.f, box.bottom);
        g.PushClip(ir);
        g.Text(fallbackText, ir, pal_.text, ts);
        g.PopClip();
    }
}

void StudioWindow::Slider(Graphics& g, int id, const D2D1_RECT_F& area, float t, const std::wstring& label, const std::wstring& valueText) {
    t = std::max(0.f, std::min(1.f, t));
    TextStyle l; l.size = 12.f;
    g.Text(label, D2D1::RectF(area.left, area.top, area.right - 60, area.top + 18), pal_.text, l);
    TextStyle v = l; v.align = TextAlign::Trailing; v.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    g.Text(valueText, D2D1::RectF(area.right - 64, area.top, area.right, area.top + 18), pal_.accent, v);

    D2D1_RECT_F trackHit = D2D1::RectF(area.left, area.top + 20, area.right, area.bottom);
    if (id == ID_SLIDER_RADIUS) radiusTrack_ = trackHit;
    else if (id == ID_SLIDER_DIM) dimTrack_ = trackHit;
    else if (id == ID_SLIDER_EFFECT) effectTrack_ = trackHit;
    D2D1_RECT_F hit = IntersectRectF(trackHit, sidebarVp_);
    if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, true});

    float cy = (trackHit.top + trackHit.bottom) * 0.5f;
    float x0 = area.left + 7, x1 = area.right - 7;
    float kx = x0 + (x1 - x0) * t;
    float h = (draggingSlider_ == id) ? 1.f : Hover(id);

    g.FillRound(D2D1::RectF(x0, cy - 2, x1, cy + 2), 2, WithAlpha(pal_.text, 0.12f));
    g.FillRound(D2D1::RectF(x0, cy - 2, kx, cy + 2), 2, pal_.accent);
    if (h > 0.01f) g.RadialGlow(kx, cy, 14, 14, WithAlpha(pal_.accent, 0.35f * h));
    g.FillCircle(kx, cy, 6.5f + 1.f * h, pal_.accent);
    g.FillCircle(kx, cy, 2.5f, Rgb(0x0B0C0F));
}

void StudioWindow::ToggleRow(Graphics& g, int id, const D2D1_RECT_F& row, const std::wstring& label, bool on, bool locked) {
    D2D1_RECT_F hit = IntersectRectF(row, sidebarVp_);
    if (!locked && RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, true});
    float h = locked ? 0.f : Hover(id);
    if (h > 0.01f) g.FillRound(row, 7, WithAlpha(pal_.text, 0.045f * h));

    auto it = toggleAnim_.find(id);
    if (it == toggleAnim_.end()) { toggleAnim_[id].Set(on ? 1.f : 0.f); it = toggleAnim_.find(id); }
    else it->second.target = on ? 1.f : 0.f;
    float t = it->second.value;

    float cy = (row.top + row.bottom) * 0.5f;
    D2D1_RECT_F sw = Rect(row.right - 44, cy - 10, 38, 20);
    D2D1_COLOR_F offBg = WithAlpha(pal_.text, 0.11f + 0.05f * h);
    D2D1_COLOR_F onBg = WithAlpha(pal_.accent, locked ? 0.42f : 1.f);
    g.FillRound(sw, 10, Mix(offBg, onBg, t));
    if (t < 0.99f) g.StrokeRound(sw, 10, WithAlpha(pal_.border, 0.25f * (1.f - t)), 1.f);
    float kx = (sw.left + 10) + (RW(sw) - 20) * t;
    g.FillCircle(kx, cy, 7.f, Mix(WithAlpha(pal_.text, 0.8f), Rgb(0x0B0C0F), t));

    TextStyle ts; ts.size = 12.5f;
    g.Text(label, D2D1::RectF(row.left + 8, row.top, sw.left - 10, row.bottom), (on || locked) ? pal_.text : pal_.text2, ts);
}

// ========================================================================= main paint
void StudioWindow::OnPaint(Graphics& g, float w, float h) {
    zones_.clear();
    for (int i = 0; i < ED_COUNT; ++i) editWanted_[i] = false;
    iconCardRect_ = logoCardRect_ = bgCardRect_ = D2D1::RectF(0, 0, 0, 0);

    g.Clear(pal_.bg);

    // Top caption bar with faceted OBELISK emblem + title + UI Scale & Studio language controls
    DrawObeliskLogo(g, Rect(18, 9, 26, 26), pal_, true);
    TextStyle mark; mark.size = 13.f; mark.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    g.Text(L"O B E L I S K", D2D1::RectF(52, 0, 175, captionHeight_), pal_.accent, mark);
    TextStyle sub; sub.size = 12.f;
    g.Text(L"Builder Studio", D2D1::RectF(172, 0, 290, captionHeight_), pal_.text2, sub);

    // Right utility cluster: [ ? ]  [ − 100% + ]  [ OTO | TR | EN ]
    float capRight = w - 46.f * 3 - 14.f;
    captionLangBar_ = Rect(capRight - 118.f, 9.f, 118.f, 26.f);
    captionScaleBar_ = Rect(captionLangBar_.left - 8.f - 102.f, 9.f, 102.f, 26.f);
    captionHelpBtn_ = Rect(captionScaleBar_.left - 8.f - 26.f, 9.f, 26.f, 26.f);
    tourRectTopTools_ = D2D1::RectF(captionHelpBtn_.left - 6.f, 4.f, captionLangBar_.right + 6.f, captionHeight_ - 4.f);

    // Center project title (clamped cleanly between left brand and right utility cluster)
    std::wstring proj = (dirty_ ? L"• " : L"") +
                        (projectPath_.empty() ? T(lang_, L"Yeni Proje", L"Untitled Project") : PathFileName(projectPath_));
    TextStyle pc = sub; pc.align = TextAlign::Center;
    if (captionHelpBtn_.left > 320.f)
        g.Text(proj + L"  ·  " + (cfg_.appName.empty() ? T(lang_, L"Adsız Uygulama", L"Unnamed App") : cfg_.appName),
               D2D1::RectF(286, 0, captionHelpBtn_.left - 14.f, captionHeight_), WithAlpha(pal_.text2, 0.9f), pc);

    // Quick Tutorial "?" button
    {
        zones_.push_back({captionHelpBtn_, ID_TOUR_HELP, true});
        float hh = Hover(ID_TOUR_HELP);
        g.FillRound(captionHelpBtn_, 7, tourActive_ ? WithAlpha(pal_.accent, 0.22f) : (hh > 0.01f ? WithAlpha(pal_.accent, 0.14f * hh) : pal_.surface));
        g.StrokeRound(captionHelpBtn_, 7, (tourActive_ || hh > 0.1f) ? WithAlpha(pal_.accent, 0.7f) : pal_.border, 1.f);
        TextStyle qm; qm.size = 11.5f; qm.align = TextAlign::Center; qm.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(L"?", captionHelpBtn_, (tourActive_ || hh > 0.1f) ? pal_.accent : pal_.text2, qm);
    }

    // Scale pill: [ − | 100% | + ]
    g.FillRound(captionScaleBar_, 7, pal_.surface);
    g.StrokeRound(captionScaleBar_, 7, pal_.border, 1.f);
    {
        D2D1_RECT_F rMinus = D2D1::RectF(captionScaleBar_.left + 2, captionScaleBar_.top + 2, captionScaleBar_.left + 26, captionScaleBar_.bottom - 2);
        D2D1_RECT_F rVal   = D2D1::RectF(captionScaleBar_.left + 26, captionScaleBar_.top + 2, captionScaleBar_.right - 26, captionScaleBar_.bottom - 2);
        D2D1_RECT_F rPlus  = D2D1::RectF(captionScaleBar_.right - 26, captionScaleBar_.top + 2, captionScaleBar_.right - 2, captionScaleBar_.bottom - 2);
        bool canDown = settings_.uiScale > 0.81f, canUp = settings_.uiScale < 1.29f;
        zones_.push_back({rMinus, ID_SCALE_DOWN, canDown});
        zones_.push_back({rVal, ID_SCALE_RESET, true});
        zones_.push_back({rPlus, ID_SCALE_UP, canUp});
        if (canDown && Hover(ID_SCALE_DOWN) > 0.01f) g.FillRound(rMinus, 5, WithAlpha(pal_.text, 0.07f * Hover(ID_SCALE_DOWN)));
        if (Hover(ID_SCALE_RESET) > 0.01f) g.FillRound(rVal, 5, WithAlpha(pal_.accent, 0.12f * Hover(ID_SCALE_RESET)));
        if (canUp && Hover(ID_SCALE_UP) > 0.01f) g.FillRound(rPlus, 5, WithAlpha(pal_.text, 0.07f * Hover(ID_SCALE_UP)));
        TextStyle sb; sb.size = 12.f; sb.align = TextAlign::Center; sb.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(L"−", rMinus, canDown ? pal_.text2 : WithAlpha(pal_.text2, 0.3f), sb);
        g.Text(L"+", rPlus, canUp ? pal_.text2 : WithAlpha(pal_.text2, 0.3f), sb);
        TextStyle sv; sv.size = 10.5f; sv.align = TextAlign::Center; sv.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        int pct = (int)std::lround(settings_.uiScale * 100.f);
        g.Text(std::to_wstring(pct) + L"%", rVal, pct == 100 ? pal_.text2 : pal_.accent, sv);
    }

    // Studio language pill bar (AUTO | TR | EN)
    g.FillRound(captionLangBar_, 7, pal_.surface);
    g.StrokeRound(captionLangBar_, 7, pal_.border, 1.f);
    const wchar_t* langLbls[3] = {T(lang_, L"OTO", L"AUTO"), L"TR", L"EN"};
    const wchar_t* langCodes[3] = {L"auto", L"tr", L"en"};
    float lw = RW(captionLangBar_) / 3.f;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F pr = D2D1::RectF(captionLangBar_.left + i * lw + 2, captionLangBar_.top + 2,
                                     captionLangBar_.left + (i + 1) * lw - 2, captionLangBar_.bottom - 2);
        zones_.push_back({pr, ID_STUDIO_LANG0 + i, true});
        bool act = (_wcsicmp(settings_.language.c_str(), langCodes[i]) == 0);
        float hv = Hover(ID_STUDIO_LANG0 + i);
        if (act) g.FillRound(pr, 5, WithAlpha(pal_.accent, 0.22f));
        else if (hv > 0.01f) g.FillRound(pr, 5, WithAlpha(pal_.text, 0.05f * hv));
        TextStyle ls; ls.size = 10.5f; ls.align = TextAlign::Center; ls.weight = act ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        g.Text(langLbls[i], pr, act ? pal_.accent : pal_.text2, ls);
    }

    g.Line(0, captionHeight_ - 0.5f, w, captionHeight_ - 0.5f, pal_.border, 1.f);

    // Responsive sidebar width so zooming up to 130% always preserves balanced preview space.
    float sw = std::min(kSidebarW, std::max(336.f, w * 0.42f));
    PaintSidebar(g, D2D1::RectF(0, captionHeight_, sw, h));
    PaintPreview(g, D2D1::RectF(sw, captionHeight_, w, h));
    if (tourActive_) PaintTutorialOverlay(g, w, h);
    PaintCaptionButtons(g, pal_, w);
}

void StudioWindow::PaintSidebar(Graphics& g, const D2D1_RECT_F& r) {
    g.FillRect(r, pal_.surface);
    g.Line(r.right - 0.5f, r.top, r.right - 0.5f, r.bottom, pal_.border, 1.f);

    // Segmented tab bar
    const wchar_t* names[TabCount] = {
        T(lang_, L"Genel", L"General"),
        T(lang_, L"Görünüm", L"Theme"),
        T(lang_, L"Adımlar", L"Steps"),
        T(lang_, L"Dışa Aktar", L"Export")};
    D2D1_RECT_F bar = D2D1::RectF(r.left + 18, r.top + 14, r.right - 18, r.top + 50);
    tourRectTabs_ = Inset(bar, -6.f, -5.f);
    g.FillRound(bar, 9, pal_.bg);
    g.StrokeRound(bar, 9, pal_.border, 1.f);
    float tw = RW(bar) / TabCount;
    // Animated active-tab pill gliding cleanly across the tab bar
    {
        float px = bar.left + tabAnim_.value * tw + 3.f;
        D2D1_RECT_F pill = D2D1::RectF(px, bar.top + 3.f, px + tw - 6.f, bar.bottom - 3.f);
        g.FillRound(pill, 7, pal_.surface2);
        g.StrokeRound(pill, 7, WithAlpha(pal_.accent, 0.48f), 1.f);
    }
    for (int i = 0; i < TabCount; ++i) {
        D2D1_RECT_F t = D2D1::RectF(bar.left + i * tw + 3, bar.top + 3, bar.left + (i + 1) * tw - 3, bar.bottom - 3);
        zones_.push_back({t, ID_TAB0 + i, true});
        bool act = i == (int)tab_;
        float h = Hover(ID_TAB0 + i);
        if (!act && h > 0.01f) g.FillRound(t, 7, WithAlpha(pal_.text, 0.045f * h));
        TextStyle ts; ts.size = 11.8f; ts.align = TextAlign::Center; ts.weight = act ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        g.Text(names[i], t, act ? pal_.accent : pal_.text2, ts);
    }

    // Scrollable content viewport
    sidebarVp_ = D2D1::RectF(r.left, bar.bottom + 10, r.right - 1, r.bottom - 104);
    tourRectSidebarBody_ = D2D1::RectF(r.left + 12.f, sidebarVp_.top + 2.f, r.right - 12.f, std::min(sidebarVp_.bottom - 6.f, sidebarVp_.top + 430.f));
    D2D1_RECT_F content = D2D1::RectF(r.left + 22, sidebarVp_.top + 8, r.right - 22, sidebarVp_.bottom);

    g.PushClip(sidebarVp_);
    float startY = content.top - scrollY_;
    float endY = startY;
    switch (tab_) {
        case TabGeneral: endY = PaintTabGeneral(g, content, startY); break;
        case TabTheme:   endY = PaintTabTheme(g, content, startY); break;
        case TabSteps:   endY = PaintTabSteps(g, content, startY); break;
        default:         endY = PaintTabExport(g, content, startY); break;
    }

    // Scrollbar
    float contentH = (endY - startY) + 20.f;
    scrollMax_ = std::max(0.f, contentH - RH(sidebarVp_));
    if (scrollY_ > scrollMax_) scrollY_ = scrollMax_;
    scrollThumb_ = D2D1::RectF(0, 0, 0, 0);
    if (scrollMax_ > 1.f) {
        float vpH = RH(sidebarVp_) - 12.f;
        float th = std::max(32.f, vpH * (RH(sidebarVp_) / contentH));
        float ty = sidebarVp_.top + 6.f + (vpH - th) * (scrollY_ / scrollMax_);
        scrollThumb_ = Rect(sidebarVp_.right - 7.f, ty, 4.f, th);
        float sh = draggingScroll_ ? 1.f : Hover(ID_SCROLL_BAR);
        g.FillRound(scrollThumb_, 2.f, WithAlpha(pal_.accent, 0.28f + 0.45f * sh));
        zones_.push_back({Inset(scrollThumb_, -5, -4), ID_SCROLL_BAR, true});
    }
    g.PopClip();

    // Fixed bottom Build footer
    D2D1_RECT_F foot = D2D1::RectF(r.left, r.bottom - 104, r.right - 1, r.bottom);
    g.FillRect(foot, pal_.surface);
    g.Line(foot.left, foot.top + 0.5f, foot.right, foot.top + 0.5f, pal_.border, 1.f);
    TextStyle info; info.size = 11.5f;
    std::wstring line = std::to_wstring(sourceFiles_) + T(lang_, L" dosya  ·  ", L" files  ·  ") + FormatBytes(sourceBytes_);
    if (building_) {
        std::lock_guard<std::mutex> l(buildMtx_);
        line = std::wstring(T(lang_, L"Paketleniyor: ", L"Packaging: ")) +
               (buildItem_.empty() ? T(lang_, L"hazırlanıyor…", L"preparing…") : buildItem_);
    } else if (!building_ && buildDone_ && buildOk_) {
        wchar_t b[128];
        swprintf(b, 128, T(lang_, L"Son derleme: %ls (oran %.1f%%)", L"Last build: %ls (ratio %.1f%%)"),
                 FormatBytes(buildResult_.finalSize).c_str(), buildResult_.ratio * 100.0);
        line = b;
    }
    g.Text(line, D2D1::RectF(foot.left + 22, foot.top + 12, foot.right - 22, foot.top + 30), pal_.text2, info);
    D2D1_RECT_F pb = D2D1::RectF(foot.left + 22, foot.top + 34, foot.right - 22, foot.top + 37);
    g.FillRound(pb, 1.5f, WithAlpha(pal_.text2, 0.18f));
    float v = buildProgress_.value;
    if (v > 0.001f) {
        g.FillRound(D2D1::RectF(pb.left, pb.top, pb.left + RW(pb) * v, pb.bottom), 1.5f, pal_.accent);
        g.RadialGlow(pb.left + RW(pb) * v, pb.top + 1.5f, 18, 6, WithAlpha(pal_.accent, 0.6f));
    }
    D2D1_RECT_F buildRect = D2D1::RectF(foot.left + 22, foot.top + 48, foot.right - 22, foot.top + 88);
    tourRectBuild_ = Inset(buildRect, -8.f, -6.f);
    Button(g, ID_BUILD, buildRect,
           building_ ? T(lang_, L"Setup Oluşturuluyor…", L"Building Setup…")
                     : T(lang_, L"Tek EXE Setup Oluştur", L"Build Single-EXE Setup"),
           true, !building_ && sourceFiles_ > 0);
}

// ========================================================================= Tab 1: General & Files
float StudioWindow::PaintTabGeneral(Graphics& g, D2D1_RECT_F r, float y) {
    float W = RW(r);
    TextStyle lbl; lbl.size = 11.2f;

    SectionTitle(g, pal_, T(lang_, L"UYGULAMA BİLGİLERİ", L"APPLICATION INFO"), r.left, y, W);
    y += 22;

    g.Text(T(lang_, L"Uygulama Adı", L"Application Name"), D2D1::RectF(r.left, y, r.right, y + 16), pal_.text2, lbl);
    EditBox(g, ED_APP_NAME, D2D1::RectF(r.left, y + 18, r.right, y + 48), cfg_.appName);
    y += 56;

    float vw = (W - 10) * 0.36f;
    g.Text(T(lang_, L"Sürüm", L"Version"), D2D1::RectF(r.left, y, r.left + vw, y + 16), pal_.text2, lbl);
    EditBox(g, ED_VERSION, D2D1::RectF(r.left, y + 18, r.left + vw, y + 48), cfg_.version);
    g.Text(T(lang_, L"Yayıncı", L"Publisher"), D2D1::RectF(r.left + vw + 10, y, r.right, y + 16), pal_.text2, lbl);
    EditBox(g, ED_PUBLISHER, D2D1::RectF(r.left + vw + 10, y + 18, r.right, y + 48), cfg_.publisher);
    y += 56;

    // Setup language selector (Auto / TR / EN)
    g.Text(T(lang_, L"Kurulum Sihirbazı Dili", L"Installer Language"), D2D1::RectF(r.left, y, r.right, y + 16), pal_.text2, lbl);
    y += 18;
    float slw = (W - 12) / 3.f;
    Chip(g, ID_SETUP_LANG0 + 0, Rect(r.left, y, slw, 26), T(lang_, L"Sistem (Oto)", L"System (Auto)"), _wcsicmp(cfg_.language.c_str(), L"auto") == 0);
    Chip(g, ID_SETUP_LANG0 + 1, Rect(r.left + slw + 6, y, slw, 26), L"Türkçe", _wcsicmp(cfg_.language.c_str(), L"tr") == 0);
    Chip(g, ID_SETUP_LANG0 + 2, Rect(r.left + 2 * (slw + 6), y, slw, 26), L"English", _wcsicmp(cfg_.language.c_str(), L"en") == 0);
    y += 36;

    // Default Install Directory
    g.Text(T(lang_, L"Varsayılan Kurulum Dizini", L"Default Install Directory"), D2D1::RectF(r.left, y, r.right, y + 16), pal_.text2, lbl);
    EditBox(g, ED_INSTALL_DIR, D2D1::RectF(r.left, y + 18, r.right, y + 48), cfg_.installDir);
    y += 54;
    bool isLocal = _wcsnicmp(cfg_.installDir.c_str(), L"%LOCALAPPDATA%", 14) == 0;
    bool isProg = _wcsnicmp(cfg_.installDir.c_str(), L"%ProgramFiles%", 14) == 0;
    float cw = (W - 8) * 0.5f;
    Chip(g, ID_DIR_LOCAL, Rect(r.left, y, cw, 24), L"%LOCALAPPDATA%", isLocal);
    Chip(g, ID_DIR_PROGFILES, Rect(r.left + cw + 8, y, cw, 24), L"%ProgramFiles%", isProg);
    y += 34;

    // Main EXE after install
    g.Text(T(lang_, L"Ana Uygulama (.exe — kısayol ve başlatma için)", L"Main Executable (.exe — shortcuts & launch)"),
           D2D1::RectF(r.left, y, r.right, y + 16), pal_.text2, lbl);
    bool hasExes = !detectedExes_.empty();
    float ebRight = hasExes ? r.right - 78 : r.right;
    EditBox(g, ED_MAIN_EXE, D2D1::RectF(r.left, y + 18, ebRight, y + 48), cfg_.mainExe.empty() ? T(lang_, L"(otomatik)", L"(auto)") : cfg_.mainExe);
    if (hasExes) {
        std::wstring tag = std::wstring(T(lang_, L"Seç (", L"Pick (")) + std::to_wstring(detectedExes_.size()) + L")";
        Button(g, ID_CYCLE_EXE, D2D1::RectF(ebRight + 6, y + 18, r.right, y + 48), tag, false);
    }
    y += 62;

    // Sources section
    SectionTitle(g, pal_, T(lang_, L"KAYNAK DOSYALAR VE KLASÖRLER", L"SOURCE FILES & FOLDERS"), r.left, y, W);
    TextStyle badge; badge.size = 11.f; badge.align = TextAlign::Trailing;
    g.Text(std::to_wstring(sourceFiles_) + T(lang_, L" dosya · ", L" files · ") + FormatBytes(sourceBytes_),
           D2D1::RectF(r.left + 170, y, r.right, y + 16), pal_.text2, badge);
    y += 22;

    float bw = (W - 16) / 3.f;
    Button(g, ID_ADD_FOLDER, Rect(r.left, y, bw, 31), T(lang_, L"+ Klasör", L"+ Folder"), false);
    Button(g, ID_ADD_FILES, Rect(r.left + bw + 8, y, bw, 31), T(lang_, L"+ Dosya", L"+ Files"), false);
    Button(g, ID_CLEAR_SOURCES, Rect(r.left + 2 * (bw + 8), y, bw, 31), T(lang_, L"Temizle", L"Clear"), false, !cfg_.sources.empty());
    y += 40;

    float listH = cfg_.sources.empty() ? 54.f : (float)cfg_.sources.size() * 34.f + 12.f;
    D2D1_RECT_F listBox = Rect(r.left, y, W, listH);
    g.FillRound(listBox, 8, pal_.bg);
    g.StrokeRound(listBox, 8, pal_.border, 1.f);
    if (cfg_.sources.empty()) {
        TextStyle emp; emp.size = 11.5f; emp.align = TextAlign::Center;
        g.Text(T(lang_, L"Henüz kaynak eklenmedi. Klasör/dosya ekleyin veya sürükleyip bırakın.",
                        L"No sources added yet. Add or drag & drop folders/files."), listBox, pal_.text2, emp);
    } else {
        float ry = listBox.top + 6;
        TextStyle nm; nm.size = 12.f; nm.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        TextStyle pt; pt.size = 10.5f;
        for (size_t i = 0; i < cfg_.sources.size(); ++i) {
            bool dir = DirExists(cfg_.sources[i]);
            g.FillCircle(listBox.left + 13, ry + 14, 3.f, dir ? pal_.accent : pal_.text2);
            g.Text(PathFileName(cfg_.sources[i]) + (dir ? T(lang_, L"  (Klasör)", L"  (Folder)") : L""),
                   D2D1::RectF(listBox.left + 24, ry, listBox.right - 38, ry + 16), pal_.text, nm);
            g.Text(cfg_.sources[i], D2D1::RectF(listBox.left + 24, ry + 15, listBox.right - 38, ry + 29), pal_.text2, pt);
            SmallIconBtn(g, ID_REMOVE_SRC0 + (int)i, Rect(listBox.right - 30, ry + 3, 22, 22), L"×", true);
            ry += 34.f;
        }
    }
    y += listH + 18;

    // Custom Icon (.ico)
    SectionTitle(g, pal_, T(lang_, L"ÇIKTI EXE ÖZEL İKONU (.ICO)", L"CUSTOM OUTPUT EXE ICON (.ICO)"), r.left, y, W);
    y += 22;
    D2D1_RECT_F ic = Rect(r.left, y, W, 40);
    iconCardRect_ = IntersectRectF(ic, sidebarVp_);
    g.FillRound(ic, 8, pal_.bg);
    g.StrokeRound(ic, 8, pal_.border, 1.f);
    Button(g, ID_PICK_ICON, Rect(ic.left + 6, ic.top + 5, 112, 30), T(lang_, L"İkon Seç…", L"Pick Icon…"), false);
    bool hasIcon = !cfg_.iconPath.empty();
    TextStyle fn; fn.size = 11.8f;
    g.Text(hasIcon ? PathFileName(cfg_.iconPath) : T(lang_, L"OBELISK varsayılan ikonu", L"Default OBELISK icon"),
           D2D1::RectF(ic.left + 128, ic.top, ic.right - (hasIcon ? 36 : 10), ic.bottom), hasIcon ? pal_.text : pal_.text2, fn);
    if (hasIcon) SmallIconBtn(g, ID_CLEAR_ICON, Rect(ic.right - 30, ic.top + 9, 22, 22), L"×", true);
    y += 48;

    return y;
}

// ========================================================================= Tab 2: Theme & Appearance
float StudioWindow::PaintTabTheme(Graphics& g, D2D1_RECT_F r, float y) {
    float W = RW(r);

    // 1. Presets
    SectionTitle(g, pal_, T(lang_, L"HAZIR TEMALAR (TEK TIK)", L"THEME PRESETS (ONE CLICK)"), r.left, y, W);
    y += 22;
    const auto& presets = ThemePresets();
    float cw = (W - 10) * 0.5f, ch = 58.f;
    for (size_t i = 0; i < presets.size(); ++i) {
        const ThemePreset& p = presets[i];
        bool lastOdd = (i == presets.size() - 1) && (presets.size() % 2 == 1);
        D2D1_RECT_F c = lastOdd ? Rect(r.left, y + (i / 2) * (ch + 8), W, ch)
                                : Rect(r.left + (i % 2) * (cw + 10), y + (i / 2) * (ch + 8), cw, ch);
        int id = ID_PRESET0 + (int)i;
        D2D1_RECT_F hit = IntersectRectF(c, sidebarVp_);
        if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, true});
        bool act = cfg_.theme.preset == p.name;
        float h = Hover(id);
        g.FillRound(c, 9, Rgb(p.colors.background));
        g.StrokeRound(c, 9, act ? pal_.accent : WithAlpha(pal_.accent, 0.2f + 0.35f * h), act ? 1.6f : 1.f);
        uint32_t sw[4] = {p.colors.surface2, p.colors.accent, p.colors.text, p.colors.text2};
        for (int k = 0; k < 4; ++k) g.FillCircle(c.left + 15 + k * 13, c.bottom - 15, 4.5f, Rgb(sw[k]));
        TextStyle ts; ts.size = 12.f; ts.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(p.name, D2D1::RectF(c.left + 12, c.top + 7, c.right - 26, c.top + 27), Rgb(p.colors.text), ts);
        if (act) g.FillCircle(c.right - 14, c.top + 15, 4.f, pal_.accent);
    }
    y += ((presets.size() + 1) / 2) * (ch + 8) + 14;

    // 2. Layout templates
    SectionTitle(g, pal_, T(lang_, L"YERLEŞİM ŞABLONU", L"LAYOUT TEMPLATE"), r.left, y, W);
    y += 22;
    const wchar_t* layouts[3] = {L"Split-Sidebar", L"Hero-Banner", L"Minimal-Card"};
    float lw = (W - 16) / 3.f, lh = 66.f;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F c = Rect(r.left + i * (lw + 8), y, lw, lh);
        int id = ID_LAYOUT0 + i;
        D2D1_RECT_F hit = IntersectRectF(c, sidebarVp_);
        if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, id, true});
        bool act = (int)cfg_.theme.layout == i;
        float h = Hover(id);
        g.FillRound(c, 8, act ? WithAlpha(pal_.accent, 0.12f) : WithAlpha(pal_.text, 0.03f + 0.04f * h));
        g.StrokeRound(c, 8, act ? WithAlpha(pal_.accent, 0.85f) : WithAlpha(pal_.border, 0.22f + 0.25f * h), act ? 1.3f : 1.f);
        D2D1_RECT_F wf = Rect(c.left + (lw - 46) * 0.5f, c.top + 9, 46, 30);
        D2D1_COLOR_F wc = act ? pal_.accent : WithAlpha(pal_.text2, 0.7f);
        g.StrokeRound(wf, 3, WithAlpha(wc, 0.55f), 1.f);
        if (i == 0) {
            g.FillRound(D2D1::RectF(wf.left + 1, wf.top + 1, wf.left + 15, wf.bottom - 1), 2, WithAlpha(wc, 0.32f));
            g.Line(wf.left + 15, wf.top, wf.left + 15, wf.bottom, wc, 1.f);
            g.Line(wf.left + 20, wf.top + 9, wf.right - 6, wf.top + 9, WithAlpha(wc, 0.7f), 1.5f);
            g.Line(wf.left + 20, wf.top + 15, wf.right - 12, wf.top + 15, WithAlpha(wc, 0.4f), 1.2f);
        } else if (i == 1) {
            g.FillRound(D2D1::RectF(wf.left + 1, wf.top + 1, wf.right - 1, wf.top + 12), 2, WithAlpha(wc, 0.35f));
            g.Line(wf.left, wf.top + 12, wf.right, wf.top + 12, wc, 1.f);
            g.Line(wf.left + 6, wf.top + 18, wf.right - 10, wf.top + 18, WithAlpha(wc, 0.7f), 1.5f);
            g.Line(wf.left + 6, wf.top + 23, wf.right - 18, wf.top + 23, WithAlpha(wc, 0.4f), 1.2f);
        } else {
            D2D1_RECT_F mc = Inset(wf, 8, 4);
            g.FillRound(mc, 3, WithAlpha(wc, 0.22f));
            g.StrokeRound(mc, 3, wc, 1.f);
            g.Line(mc.left + 4, mc.top + 8, mc.right - 4, mc.top + 8, WithAlpha(wc, 0.8f), 1.5f);
            g.Line(mc.left + 4, mc.top + 14, mc.right - 10, mc.top + 14, WithAlpha(wc, 0.45f), 1.2f);
        }
        TextStyle ls; ls.size = 11.f; ls.align = TextAlign::Center; ls.weight = act ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        g.Text(layouts[i], D2D1::RectF(c.left + 2, c.bottom - 22, c.right - 2, c.bottom - 4), act ? pal_.accent : pal_.text2, ls);
    }
    y += lh + 18;

    // 3. Color customization (inline quick swatches + themed HSV color picker + hex EDIT)
    SectionTitle(g, pal_, T(lang_, L"RENK PALETİ & HEX", L"COLORS & HEX"), r.left, y, W);
    TextStyle hint; hint.size = 10.5f; hint.align = TextAlign::Trailing;
    g.Text(T(lang_, L"Kutu: hızlı palet  ·  … : HSV seçici", L"Swatch: quick  ·  … : HSV picker"),
           D2D1::RectF(r.left + 120, y, r.right, y + 16), pal_.text2, hint);
    y += 22;

    const wchar_t* cnames[4] = {
        T(lang_, L"Arka Plan", L"Background"),
        T(lang_, L"Yüzey", L"Surface"),
        T(lang_, L"Vurgu", L"Accent"),
        T(lang_, L"Metin", L"Text")};
    uint32_t cvals[4] = {cfg_.theme.colors.background, cfg_.theme.colors.surface, cfg_.theme.colors.accent, cfg_.theme.colors.text};
    float colW = (W - 10) * 0.5f;
    for (int i = 0; i < 4; ++i) {
        float x = r.left + (i % 2) * (colW + 10);
        float ry = y + (i / 2) * 54.f;
        TextStyle cl; cl.size = 11.f;
        g.Text(cnames[i], D2D1::RectF(x, ry, x + colW, ry + 15), pal_.text2, cl);
        float by = ry + 17;

        D2D1_RECT_F sw = Rect(x, by, 28, 28);
        D2D1_RECT_F swhit = IntersectRectF(sw, sidebarVp_);
        if (RW(swhit) > 1 && RH(swhit) > 1) zones_.push_back({swhit, ID_COLOR_SWATCH0 + i, true});
        g.FillRound(sw, 6, Rgb(cvals[i]));
        bool open = (activeColorSlot_ == i);
        g.StrokeRound(sw, 6, open ? pal_.accent : WithAlpha(pal_.text, 0.32f), open ? 1.8f : 1.f);

        D2D1_RECT_F hx = D2D1::RectF(sw.right + 6, by, x + colW - 30, by + 28);
        EditBox(g, (EditSlot)(ED_HEX_BG + i), hx, FromUtf8(ColorToHex(cvals[i])));
        SmallIconBtn(g, ID_COLOR_DIALOG0 + i, Rect(x + colW - 26, by, 26, 28), L"…");
    }
    y += 110;

    if (activeColorSlot_ >= 0 && activeColorSlot_ < 4) {
        D2D1_RECT_F dr = Rect(r.left, y, W, 74);
        g.FillRound(dr, 8, pal_.bg);
        g.StrokeRound(dr, 8, WithAlpha(pal_.accent, 0.45f), 1.f);
        TextStyle dt; dt.size = 10.5f; dt.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(std::wstring(cnames[activeColorSlot_]) + T(lang_, L" — Hızlı Renk Paleti", L" — Quick Swatches"),
               D2D1::RectF(dr.left + 12, dr.top + 6, dr.right - 12, dr.top + 22), pal_.accent, dt);
        float gap = 6.f, swSize = (W - 24 - gap * 11) / 12.f;
        for (int k = 0; k < 12; ++k) {
            D2D1_RECT_F sr = Rect(dr.left + 12 + k * (swSize + gap), dr.top + 28, swSize, 32);
            D2D1_RECT_F hit = IntersectRectF(sr, sidebarVp_);
            if (RW(hit) > 1 && RH(hit) > 1) zones_.push_back({hit, ID_PALETTE_PICK0 + k, true});
            uint32_t col = kSwatches[activeColorSlot_][k];
            bool sel = (cvals[activeColorSlot_] == col);
            g.FillRound(sr, 5, Rgb(col));
            g.StrokeRound(sr, 5, sel ? pal_.accent : WithAlpha(pal_.text, 0.25f), sel ? 1.8f : 1.f);
        }
        y += 84;
    }

    // 4. Background Effect & Intensity
    SectionTitle(g, pal_, T(lang_, L"ARKA PLAN EFEKTİ", L"BACKGROUND EFFECT"), r.left, y, W);
    y += 22;
    float ew3 = (W - 12) / 3.f, ew2 = (W - 6) * 0.5f;
    for (int i = 0; i < 3; ++i)
        Chip(g, ID_BGEFFECT0 + i, Rect(r.left + i * (ew3 + 6), y, ew3, 28), BgEffectLabel((BgEffect)i, lang_), (int)cfg_.theme.bgEffect == i);
    y += 34;
    for (int i = 0; i < 2; ++i)
        Chip(g, ID_BGEFFECT0 + 3 + i, Rect(r.left + i * (ew2 + 6), y, ew2, 28), BgEffectLabel((BgEffect)(3 + i), lang_), (int)cfg_.theme.bgEffect == (3 + i));
    y += 38;
    Slider(g, ID_SLIDER_EFFECT, Rect(r.left, y, W, 42), cfg_.theme.bgEffectIntensity,
           T(lang_, L"Efekt Yoğunluğu", L"Effect Intensity"),
           (lang_ == Lang::Tr ? L"%" : L"") + std::to_wstring((int)std::lround(cfg_.theme.bgEffectIntensity * 100.f)) + (lang_ == Lang::Tr ? L"" : L"%"));
    y += 48;

    // 5. Corner radius & Progress style
    SectionTitle(g, pal_, T(lang_, L"BİÇİM & İLERLEME ÇUBUĞU", L"SHAPE & PROGRESS BAR"), r.left, y, W);
    y += 22;
    Slider(g, ID_SLIDER_RADIUS, Rect(r.left, y, W, 42), cfg_.theme.cornerRadius / 20.f,
           T(lang_, L"Köşe Yarıçapı", L"Corner Radius"),
           std::to_wstring((int)std::lround(cfg_.theme.cornerRadius)) + L" px");
    y += 48;

    const wchar_t* prog[3] = {
        T(lang_, L"İnce Çizgi", L"Slim Line"),
        T(lang_, L"Dolgulu Parıltılı", L"Glow Fill"),
        T(lang_, L"Segmentli", L"Segmented")};
    float pw = (W - 12) / 3.f;
    for (int i = 0; i < 3; ++i) Chip(g, ID_PROGRESS0 + i, Rect(r.left + i * (pw + 6), y, pw, 30), prog[i], (int)cfg_.theme.progress == i);
    y += 46;

    // 6. Images & Vignette
    SectionTitle(g, pal_, T(lang_, L"GÖRSELLER & VİNYET", L"IMAGES & VIGNETTE"), r.left, y, W);
    y += 22;
    auto imgCard = [&](int pickId, int clearId, const wchar_t* btnLabel, const std::wstring& path, Image& img, D2D1_RECT_F& outHit) {
        D2D1_RECT_F card = Rect(r.left, y, W, 42);
        outHit = IntersectRectF(card, sidebarVp_);
        g.FillRound(card, 8, pal_.bg);
        g.StrokeRound(card, 8, pal_.border, 1.f);
        Button(g, pickId, Rect(card.left + 6, card.top + 6, 114, 30), btnLabel, false);
        float textLeft = card.left + 128;
        if (img.Valid()) {
            D2D1_RECT_F th = Rect(card.left + 126, card.top + 6, 30, 30);
            g.DrawImageCover(img, th, 1.f, 4.f);
            g.StrokeRound(th, 4.f, pal_.border, 1.f);
            textLeft = th.right + 8;
        }
        bool has = !path.empty();
        TextStyle fn; fn.size = 11.5f;
        g.Text(has ? PathFileName(path) : T(lang_, L"Seçilmedi (PNG / JPG)", L"None (PNG / JPG)"),
               D2D1::RectF(textLeft, card.top, card.right - (has ? 34 : 10), card.bottom), has ? pal_.text : pal_.text2, fn);
        if (has) SmallIconBtn(g, clearId, Rect(card.right - 29, card.top + 10, 22, 22), L"×", true);
        y += 48;
    };
    imgCard(ID_PICK_LOGO, ID_CLEAR_LOGO, T(lang_, L"Logo Seç…", L"Pick Logo…"), cfg_.logoPath, preview_.Logo(), logoCardRect_);
    imgCard(ID_PICK_BG, ID_CLEAR_BG, T(lang_, L"Arka Plan…", L"Background…"), cfg_.backgroundPath, preview_.Background(), bgCardRect_);

    y += 4;
    Slider(g, ID_SLIDER_DIM, Rect(r.left, y, W, 42), cfg_.theme.backgroundDim,
           T(lang_, L"Arka Plan Karartma / Vinyet", L"Image Dim / Vignette"),
           (lang_ == Lang::Tr ? L"%" : L"") + std::to_wstring((int)std::lround(cfg_.theme.backgroundDim * 100.f)) + (lang_ == Lang::Tr ? L"" : L"%"));
    y += 46;

    return y;
}

// ========================================================================= Tab 3: Steps & Behavior
float StudioWindow::PaintTabSteps(Graphics& g, D2D1_RECT_F r, float y) {
    float W = RW(r);
    SectionTitle(g, pal_, T(lang_, L"AKTİF SİHİRBAZ ADIMLARI", L"WIZARD STEPS"), r.left, y, W);
    y += 22;

    struct Item { const wchar_t* label; bool* v; bool locked; };
    Item stepItems[6] = {
        {T(lang_, L"Hoş Geldiniz", L"Welcome"), &cfg_.steps.welcome, false},
        {T(lang_, L"Lisans Sözleşmesi", L"License Agreement"), &cfg_.steps.license, false},
        {T(lang_, L"Dizin Seçimi", L"Directory Selection"), &cfg_.steps.directory, false},
        {T(lang_, L"Bileşen / Ek Seçenekler", L"Components & Options"), &cfg_.steps.components, false},
        {T(lang_, L"Kurulum İlerlemesi (zorunlu)", L"Install Progress (required)"), &cfg_.steps.progress, true},
        {T(lang_, L"Tamamlandı", L"Completion"), &cfg_.steps.finish, false},
    };
    for (int i = 0; i < 6; ++i) {
        ToggleRow(g, ID_STEP0 + i, Rect(r.left, y, W, 34), stepItems[i].label, *stepItems[i].v || stepItems[i].locked, stepItems[i].locked);
        y += 36;
    }

    y += 10;
    SectionTitle(g, pal_, T(lang_, L"LİSANS SÖZLEŞMESİ METNİ", L"LICENSE AGREEMENT TEXT"), r.left, y, W);
    y += 22;
    EditBox(g, ED_LICENSE, Rect(r.left, y, W, 118), cfg_.licenseText, true);
    y += 130;

    SectionTitle(g, pal_, T(lang_, L"KISAYOLLAR VE KURULUM DAVRANIŞI", L"SHORTCUTS & BEHAVIOR"), r.left, y, W);
    y += 22;
    Item optItems[5] = {
        {T(lang_, L"Masaüstü kısayolu (varsayılan)", L"Desktop shortcut (default)"), &cfg_.options.desktopShortcut, false},
        {T(lang_, L"Başlat menüsü kısayolu (varsayılan)", L"Start Menu shortcut (default)"), &cfg_.options.startMenuShortcut, false},
        {T(lang_, L"Kurulum bitince uygulamayı başlat", L"Launch app after install"), &cfg_.options.launchAfterInstall, false},
        {T(lang_, L"Program Ekle/Kaldır + uninstall.exe", L"Add/Remove Programs + uninstall.exe"), &cfg_.options.registerUninstall, false},
        {T(lang_, L"Yönetici izni iste (UAC / Program Files)", L"Request Administrator (UAC / Program Files)"), &cfg_.options.requireAdmin, false},
    };
    for (int i = 0; i < 5; ++i) {
        ToggleRow(g, ID_STEP0 + 6 + i, Rect(r.left, y, W, 34), optItems[i].label, *optItems[i].v, false);
        y += 36;
    }

    y += 6;
    D2D1_RECT_F ex = Rect(r.left, y, W, 42);
    g.FillRound(ex, 8, pal_.bg);
    g.StrokeRound(ex, 8, pal_.border, 1.f);
    TextStyle k; k.size = 10.5f;
    TextStyle v; v.size = 11.8f;
    g.Text(T(lang_, L"BAŞLATILACAK ANA EXE", L"POST-INSTALL EXECUTABLE"),
           D2D1::RectF(ex.left + 12, ex.top + 5, ex.right - 80, ex.top + 19), pal_.text2, k);
    g.Text(cfg_.mainExe.empty() ? T(lang_, L"Tanımlı değil (Genel sekmesinden seçin)", L"Not set (configure in General tab)") : cfg_.mainExe,
           D2D1::RectF(ex.left + 12, ex.top + 20, ex.right - (detectedExes_.empty() ? 12 : 80), ex.bottom - 4),
           cfg_.mainExe.empty() ? pal_.text2 : pal_.text, v);
    if (!detectedExes_.empty())
        Button(g, ID_CYCLE_EXE, Rect(ex.right - 74, ex.top + 6, 68, 30), T(lang_, L"Değiştir", L"Switch"), false);
    y += 50;

    return y;
}

// ========================================================================= Tab 4: Export & Save
float StudioWindow::PaintTabExport(Graphics& g, D2D1_RECT_F r, float y) {
    float W = RW(r);
    SectionTitle(g, pal_, T(lang_, L"PROJE DOSYASI (.OBELISK)", L"PROJECT FILE (.OBELISK)"), r.left, y, W);
    y += 22;

    float bw = (W - 12) / 3.f;
    Button(g, ID_SAVE, Rect(r.left, y, bw, 32), T(lang_, L"Kaydet", L"Save"), false);
    Button(g, ID_SAVE_AS, Rect(r.left + bw + 6, y, bw, 32), T(lang_, L"Farklı Kaydet", L"Save As"), false);
    Button(g, ID_OPEN, Rect(r.left + 2 * (bw + 6), y, bw, 32), T(lang_, L"Proje Aç…", L"Open…"), false);
    y += 40;
    TextStyle ps; ps.size = 11.2f;
    g.Text(projectPath_.empty() ? T(lang_, L"Henüz kaydedilmedi (.obelisk JSON)", L"Not saved yet (.obelisk JSON)") : projectPath_,
           D2D1::RectF(r.left, y, r.right, y + 18), pal_.text2, ps);
    y += 28;

    SectionTitle(g, pal_, T(lang_, L"PAKET ÖZETİ", L"PACKAGE SUMMARY"), r.left, y, W);
    y += 22;
    const wchar_t* ln[3] = {L"Split-Sidebar", L"Hero-Banner", L"Minimal-Card"};
    int activeSteps = (cfg_.steps.welcome ? 1 : 0) + (cfg_.steps.license ? 1 : 0) + (cfg_.steps.directory ? 1 : 0) +
                      (cfg_.steps.components ? 1 : 0) + 1 + (cfg_.steps.finish ? 1 : 0);
    std::wstring assets;
    if (!cfg_.iconPath.empty()) assets += T(lang_, L"İkon ", L"Icon ");
    if (!cfg_.logoPath.empty()) assets += L"Logo ";
    if (!cfg_.backgroundPath.empty()) assets += T(lang_, L"Arka Plan", L"Background");
    if (assets.empty()) assets = T(lang_, L"Varsayılan", L"Default");

    struct Row { const wchar_t* k = L""; std::wstring v; } rows[] = {
        {T(lang_, L"Uygulama", L"Application"), cfg_.appName + L"  v" + cfg_.version},
        {T(lang_, L"Yayıncı", L"Publisher"), cfg_.publisher},
        {T(lang_, L"Tema / Yerleşim", L"Theme / Layout"), cfg_.theme.preset + L"  ·  " + ln[(int)cfg_.theme.layout]},
        {T(lang_, L"Arka Plan Efekti", L"Backdrop Effect"), BgEffectLabel(cfg_.theme.bgEffect, lang_)},
        {T(lang_, L"Kaynaklar", L"Sources"), std::to_wstring(sourceFiles_) + T(lang_, L" dosya  (", L" files  (") + FormatBytes(sourceBytes_) + L")"},
        {T(lang_, L"Adımlar / Varlık", L"Steps / Assets"), std::to_wstring(activeSteps) + L"  ·  " + assets}};

    D2D1_RECT_F sum = Rect(r.left, y, W, 174);
    g.FillRound(sum, 9, pal_.bg);
    g.StrokeRound(sum, 9, pal_.border, 1.f);
    float ry = sum.top + 10;
    TextStyle rk; rk.size = 11.5f;
    TextStyle rv; rv.size = 11.8f; rv.align = TextAlign::Trailing; rv.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    for (int i = 0; i < 6; ++i) {
        g.Text(rows[i].k, D2D1::RectF(sum.left + 14, ry, sum.left + 135, ry + 24), pal_.text2, rk);
        g.Text(rows[i].v, D2D1::RectF(sum.left + 138, ry, sum.right - 14, ry + 24), pal_.text, rv);
        if (i < 5) g.Line(sum.left + 14, ry + 25.5f, sum.right - 14, ry + 25.5f, WithAlpha(pal_.border, 0.10f), 1.f);
        ry += 26.f;
    }
    y += 192;

    SectionTitle(g, pal_, T(lang_, L"SON DERLEME RAPORU", L"LAST BUILD REPORT"), r.left, y, W);
    y += 22;
    if (!building_ && buildDone_ && buildOk_) {
        D2D1_RECT_F card = Rect(r.left, y, W, 152);
        g.FillRound(card, 9, pal_.bg);
        g.StrokeRound(card, 9, WithAlpha(pal_.accent, 0.55f), 1.f);
        TextStyle hd; hd.size = 11.5f; hd.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        g.Text(PathFileName(cfg_.outputPath), D2D1::RectF(card.left + 14, card.top + 10, card.right - 14, card.top + 28), pal_.accent, hd);
        wchar_t ratioBuf[32]; swprintf(ratioBuf, 32, L"%.1f%%", buildResult_.ratio * 100.0);
        struct Metric { const wchar_t* l = L""; std::wstring v; } ms[4] = {
            {T(lang_, L"ORİJİNAL", L"ORIGINAL"), FormatBytes(buildResult_.originalBytes)},
            {T(lang_, L"ARŞİV", L"ARCHIVE"), FormatBytes(buildResult_.archiveBytes)},
            {T(lang_, L"NİHAİ EXE", L"FINAL EXE"), FormatBytes(buildResult_.finalSize)},
            {T(lang_, L"ORAN", L"RATIO"), ratioBuf}};
        float mw = (W - 28 - 18) / 4.f;
        for (int i = 0; i < 4; ++i) {
            D2D1_RECT_F m = Rect(card.left + 14 + i * (mw + 6), card.top + 36, mw, 52);
            g.FillRound(m, 6, pal_.surface2);
            TextStyle ml; ml.size = 9.5f; ml.align = TextAlign::Center;
            TextStyle mv; mv.size = 12.f; mv.align = TextAlign::Center; mv.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
            g.Text(ms[i].l, D2D1::RectF(m.left + 2, m.top + 7, m.right - 2, m.top + 21), pal_.text2, ml);
            g.Text(ms[i].v, D2D1::RectF(m.left + 2, m.top + 23, m.right - 2, m.bottom - 5), pal_.text, mv);
        }
        float abw = (W - 28 - 8) * 0.5f;
        Button(g, ID_OPEN_OUT_DIR, Rect(card.left + 14, card.top + 102, abw, 34), T(lang_, L"Klasörde Göster", L"Show in Folder"), false);
        Button(g, ID_RUN_SETUP, Rect(card.left + 14 + abw + 8, card.top + 102, abw, 34), T(lang_, L"Setup'ı Test Et", L"Test Setup"), false);
        y += 162;
    } else if (!building_ && buildDone_) {
        D2D1_RECT_F card = Rect(r.left, y, W, 68);
        g.FillRound(card, 9, pal_.bg);
        g.StrokeRound(card, 9, WithAlpha(pal_.danger, 0.7f), 1.f);
        TextStyle er; er.size = 12.f; er.wrap = true; er.valign = ParaAlign::Top;
        g.Text(std::wstring(T(lang_, L"Derleme hatası:\n", L"Build failed:\n")) + buildResult_.error, Inset(card, 14, 10), pal_.danger, er);
        y += 78;
    } else {
        D2D1_RECT_F card = Rect(r.left, y, W, 64);
        g.FillRound(card, 9, pal_.bg);
        g.StrokeRound(card, 9, pal_.border, 1.f);
        TextStyle info; info.size = 11.8f; info.wrap = true; info.align = TextAlign::Center;
        g.Text(T(lang_, L"Henüz derleme yapılmadı.\nAlttaki \"Tek EXE Setup Oluştur\" düğmesi ile paketi oluşturun.",
                        L"No build yet.\nUse \"Build Single-EXE Setup\" below to package your installer."),
               Inset(card, 14, 10), pal_.text2, info);
        y += 74;
    }

    return y;
}

// ========================================================================= Right panel: Live Preview
void StudioWindow::PaintPreview(Graphics& g, const D2D1_RECT_F& r) {
    g.RadialGlow(r.left + RW(r) * 0.5f, r.top, RW(r) * 0.55f, RH(r) * 0.48f, WithAlpha(pal_.accent, 0.055f));
    for (float y = r.top + 20; y < r.bottom; y += 24)
        for (float x = r.left + 20; x < r.right; x += 24)
            g.FillRect(Rect(x, y, 1, 1), WithAlpha(pal_.text, 0.055f));

    g.FillCircle(r.left + 30, r.top + 25, 3.5f, pal_.accent);
    TextStyle lab; lab.size = 10.5f; lab.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    g.Text(T(lang_, L"CANLI ETKİLEŞİMLİ ÖNİZLEME", L"LIVE INTERACTIVE PREVIEW"),
           D2D1::RectF(r.left + 40, r.top + 14, r.left + 280, r.top + 36), pal_.accent, lab);
    Chip(g, ID_PREVIEW_RESET, Rect(r.right - 102, r.top + 12, 74, 26), T(lang_, L"Sıfırla", L"Reset"), false);

    // Interactive step quick-jump bar
    const auto& steps = preview_.State().steps;
    if (!steps.empty()) {
        float barY = r.top + 48, gap = 6.f, maxW = RW(r) - 64;
        float pillW = std::min(118.f, (maxW - gap * (steps.size() - 1)) / (float)steps.size());
        float totalW = pillW * steps.size() + gap * (steps.size() - 1);
        float sx = r.left + (RW(r) - totalW) * 0.5f;
        for (size_t i = 0; i < steps.size(); ++i) {
            std::wstring label = std::to_wstring(i + 1) + L". " + preview_.StepTitle(steps[i]);
            Chip(g, ID_PREVIEW_STEP0 + (int)i, Rect(sx + i * (pillW + gap), barY, pillW, 26), label, (int)i == preview_.State().index);
        }
    }

    float topPad = 90.f, botPad = 48.f;
    float availW = RW(r) - 72, availH = RH(r) - topPad - botPad;
    previewScale_ = std::max(0.25f, std::min(1.f, std::min(availW / kPreviewW, availH / kPreviewH)));
    float pw = kPreviewW * previewScale_, ph = kPreviewH * previewScale_;
    previewRect_ = Rect(r.left + (RW(r) - pw) * 0.5f, r.top + topPad + (availH - ph) * 0.5f, pw, ph);
    tourRectPreview_ = D2D1::RectF(previewRect_.left - 12.f, r.top + 40.f, previewRect_.right + 12.f, previewRect_.bottom + 14.f);

    g.Shadow(previewRect_, 10.f * previewScale_, 26.f, 1.f);
    g.PushLayer(previewRect_, 1.f, 10.f * previewScale_);
    g.SetBaseTransform(D2D1::Matrix3x2F::Scale(previewScale_, previewScale_) * D2D1::Matrix3x2F::Translation(previewRect_.left, previewRect_.top));
    preview_.Paint(g, D2D1::RectF(0, 0, kPreviewW, kPreviewH));
    Palette pp = Palette::From(cfg_.theme.colors);
    g.Line(kPreviewW - 46 - 18, 16, kPreviewW - 46 - 8, 16, WithAlpha(pp.text, 0.7f), 1.f);
    g.Line(kPreviewW - 28, 11, kPreviewW - 18, 21, WithAlpha(pp.text, 0.7f), 1.f);
    g.Line(kPreviewW - 18, 11, kPreviewW - 28, 21, WithAlpha(pp.text, 0.7f), 1.f);
    g.SetBaseTransform(D2D1::Matrix3x2F::Identity());
    g.PopLayer();
    g.StrokeRound(previewRect_, 10.f * previewScale_, WithAlpha(pal_.accent, 0.28f), 1.f);

    TextStyle cap; cap.size = 11.2f; cap.align = TextAlign::Center;
    const wchar_t* ln[3] = {L"Split-Sidebar", L"Hero-Banner", L"Minimal-Card"};
    const wchar_t* pn[3] = {T(lang_, L"İnce Çizgi", L"Slim"), T(lang_, L"Parıltılı", L"Glow"), T(lang_, L"Segmentli", L"Segmented")};
    g.Text(cfg_.theme.preset + L"  ·  " + ln[(int)cfg_.theme.layout] + L"  ·  " + BgEffectLabel(cfg_.theme.bgEffect, lang_) +
               L"  ·  " + pn[(int)cfg_.theme.progress] + L"  ·  " +
               std::to_wstring((int)std::lround(cfg_.theme.cornerRadius)) + L"px  ·  " +
               std::to_wstring((int)std::lround(previewScale_ * 100.f)) + L"%",
           D2D1::RectF(previewRect_.left, previewRect_.bottom + 14, previewRect_.right, previewRect_.bottom + 34), pal_.text2, cap);
}

// ========================================================================= Quick Tutorial Spotlight Tour
D2D1_RECT_F StudioWindow::CurrentTourTarget(float& outRadius) const {
    switch (tourStep_) {
        case 0: outRadius = RH(tourRectTabs_) * 0.5f; return tourRectTabs_;
        case 1: outRadius = 22.f; return tourRectSidebarBody_;
        case 2: outRadius = 22.f; return tourRectSidebarBody_;
        case 3: outRadius = 22.f; return tourRectPreview_;
        case 4: outRadius = RH(tourRectTopTools_) * 0.5f; return tourRectTopTools_;
        default: outRadius = RH(tourRectBuild_) * 0.5f; return tourRectBuild_;
    }
}

void StudioWindow::StartTutorial() {
    tourActive_ = true;
    tourTime_ = 0.f;
    tourFade_.value = 0.f;
    tourFade_.target = 1.f;
    activeColorSlot_ = -1;
    HideAllEdits();
    SetTourStep(0);
    // Snap spotlight onto step 0 on start so it fades in cleanly without flying from (0,0).
    float rad = 18.f;
    D2D1_RECT_F r = CurrentTourTarget(rad);
    tourL_.Set(r.left); tourT_.Set(r.top); tourR_.Set(r.right); tourB_.Set(r.bottom); tourRad_.Set(rad);
    RequestAnimation();
    Invalidate();
}

void StudioWindow::SetTourStep(int step) {
    tourStep_ = std::max(0, std::min(kTourSteps - 1, step));
    Tab wantTab = (tourStep_ == 2 || tourStep_ == 3) ? TabTheme : TabGeneral;
    if (tab_ != wantTab) {
        HideAllEdits();
        tab_ = wantTab;
        scrollY_ = 0.f;
        tabAnim_.target = (float)tab_;
    } else if (scrollY_ > 0.f) {
        scrollY_ = 0.f;
    }
    RequestAnimation();
    Invalidate();
}

void StudioWindow::StopTutorial() {
    tourActive_ = false;
    hover_.clear();
    hot_ = 0;
    pressed_ = 0;
    Invalidate();
}

void StudioWindow::PaintTutorialOverlay(Graphics& g, float w, float h) {
    // Replace underlying interactive zones so only tutorial controls receive clicks during the tour.
    zones_.clear();
    float rad = 18.f;
    D2D1_RECT_F target = CurrentTourTarget(rad);
    tourL_.target = target.left;
    tourT_.target = target.top;
    tourR_.target = target.right;
    tourB_.target = target.bottom;
    tourRad_.target = rad;

    D2D1_RECT_F hole = D2D1::RectF(tourL_.value, tourT_.value, tourR_.value, tourB_.value);
    float hr = std::max(6.f, std::min(tourRad_.value, std::min(RW(hole), RH(hole)) * 0.5f));
    float fade = tourFade_.value;
    float pulse = 0.5f + 0.5f * std::sin(tourTime_ * 3.4f);

    // 1. Dark scrim with real transparent oval/rounded cutout
    g.SpotlightScrim(D2D1::RectF(0, 0, w, h), hole, hr, D2D1::ColorF(0.02f, 0.024f, 0.035f, 0.78f * fade));

    // 2. Pulsing champagne-gold halo rings around the cutout
    float expand = 4.f + 5.f * pulse;
    g.StrokeRound(Inset(hole, -expand, -expand), hr + expand, WithAlpha(pal_.accent, (0.34f - 0.16f * pulse) * fade), 2.f);
    g.StrokeRound(Inset(hole, -1.5f, -1.5f), hr + 1.5f, WithAlpha(pal_.accent, 0.92f * fade), 2.f);

    // 3. Step copy (bilingual TR / EN)
    const wchar_t* titlesTr[kTourSteps] = {
        L"Tasarım Sekmeleri", L"Uygulama ve Dosyalar", L"Tema, Yerleşim ve Efektler",
        L"Canlı Etkileşimli Önizleme", L"Ölçek ve Dil Ayarı", L"Tek EXE Setup Oluştur"};
    const wchar_t* titlesEn[kTourSteps] = {
        L"Workspace Tabs", L"App Info & Files", L"Themes, Layouts & Effects",
        L"Live Interactive Preview", L"UI Scale & Language", L"Build Single-EXE Setup"};
    const wchar_t* bodiesTr[kTourSteps] = {
        L"Genel bilgiler, görünüm, kurulum adımları ve dışa aktarma arasında buradan geçiş yapın.",
        L"Uygulama adını, kurulum dizinini, özel .ico ikonunu ve paketlenecek dosyaları buradan ekleyin.",
        L"Tek tıkla tema seçin; yerleşimi, renk paletini, köşe yarıçapını ve arka plan efektlerini özelleştirin.",
        L"Tüm değişiklikler burada anlık görünür. Adımlara ve butonlara tıklayıp kurulumu canlı test edin.",
        L"Arayüz ölçeğini (%80–%130) ve uygulama dilini (TR / EN) dilediğiniz zaman değiştirin. ? ile turu tekrar açabilirsiniz.",
        L"Hazır olduğunuzda tüm dosyaları, özel temanızı ve kaldırıcıyı tek bir bağımsız .exe içine paketleyin."};
    const wchar_t* bodiesEn[kTourSteps] = {
        L"Switch between General info, Theme styling, Wizard steps, and Export options here.",
        L"Configure app details, default install directory, custom .ico icon, and add files or folders to pack.",
        L"Pick a one-click theme, switch layouts, customize colors with the HSV picker, and choose backdrop effects.",
        L"Every edit updates live right here. Click step pills or wizard buttons to test the full flow interactively.",
        L"Adjust UI scale (80%–130%) and switch language (TR / EN) anytime. Click ? whenever you want to replay this tour.",
        L"When everything looks right, build your standalone single-EXE installer with built-in uninstaller."};

    // 4. Compute tooltip card position and curved dashed pointer arrow (- - ->)
    const float cardW = 352.f, cardH = 178.f;
    float holeCx = (hole.left + hole.right) * 0.5f, holeCy = (hole.top + hole.bottom) * 0.5f;
    D2D1_RECT_F card{};
    D2D1_POINT_2F aStart{}, aCtrl{}, aTip{};

    if (tourStep_ == 3) {
        // Target is Preview (right) -> place card over the left sidebar, arrow points right
        float cx = std::max(26.f, hole.left - 78.f - cardW);
        float cy = std::max(captionHeight_ + 28.f, std::min(h - cardH - 28.f, holeCy - cardH * 0.5f));
        card = Rect(cx, cy, cardW, cardH);
        aStart = D2D1::Point2F(card.right + 4.f, (card.top + card.bottom) * 0.5f);
        aTip   = D2D1::Point2F(hole.left - 9.f, holeCy);
        aCtrl  = D2D1::Point2F((aStart.x + aTip.x) * 0.5f, (aStart.y + aTip.y) * 0.5f - 28.f);
    } else if (tourStep_ == 4) {
        // Target is Top-Right tools -> place card below-left, arrow curves upward
        float cx = std::max(26.f, std::min(w - cardW - 36.f, holeCx - cardW * 0.65f));
        float cy = hole.bottom + 72.f;
        card = Rect(cx, cy, cardW, cardH);
        aStart = D2D1::Point2F(std::min(card.right - 36.f, holeCx - 30.f), card.top - 4.f);
        aTip   = D2D1::Point2F(holeCx, hole.bottom + 9.f);
        aCtrl  = D2D1::Point2F(aStart.x - 16.f, (aStart.y + aTip.y) * 0.5f);
    } else {
        // Target is on Left sidebar -> place card to the right, arrow points left
        float cx = std::min(w - cardW - 28.f, hole.right + 78.f);
        float cy = std::max(captionHeight_ + 28.f, std::min(h - cardH - 28.f, holeCy - cardH * 0.5f));
        card = Rect(cx, cy, cardW, cardH);
        aStart = D2D1::Point2F(card.left - 4.f, (card.top + card.bottom) * 0.5f);
        aTip   = D2D1::Point2F(hole.right + 9.f, std::max(hole.top + 14.f, std::min(hole.bottom - 14.f, holeCy)));
        float arch = (tourStep_ == 5) ? 26.f : -26.f;
        aCtrl  = D2D1::Point2F((aStart.x + aTip.x) * 0.5f, (aStart.y + aTip.y) * 0.5f + arch);
    }

    // Draw animated marching dashed arrow (- - ->)
    g.DashedArrow(aStart, aCtrl, aTip, WithAlpha(pal_.accent, 0.95f * fade), 2.2f, -tourTime_ * 4.5f);

    // 5. Floating Noir Atelier tooltip card
    g.Shadow(card, 12.f, 22.f, 1.f * fade);
    g.FillRound(card, 12.f, WithAlpha(Rgb(0x14161D), fade));
    g.RadialGlow(card.left + 40.f, card.top, 160.f, 90.f, WithAlpha(pal_.accent, 0.12f * fade));
    g.StrokeRound(card, 12.f, WithAlpha(pal_.accent, 0.65f * fade), 1.2f);

    // Eyebrow step counter + close button + title
    TextStyle eb; eb.size = 10.5f; eb.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    std::wstring stepBadge = std::wstring(T(lang_, L"HIZLI REHBER  ·  ", L"QUICK TOUR  ·  ")) +
                             std::to_wstring(tourStep_ + 1) + L" / " + std::to_wstring(kTourSteps);
    g.Text(stepBadge, D2D1::RectF(card.left + 20, card.top + 16, card.right - 44, card.top + 32), WithAlpha(pal_.accent, fade), eb);
    {
        D2D1_RECT_F xBtn = Rect(card.right - 34, card.top + 12, 22, 22);
        zones_.push_back({xBtn, ID_TOUR_SKIP, true});
        float xh = Hover(ID_TOUR_SKIP);
        if (xh > 0.01f) g.FillRound(xBtn, 5, WithAlpha(pal_.text, 0.08f * xh));
        TextStyle xt; xt.size = 13.f; xt.align = TextAlign::Center;
        g.Text(L"×", xBtn, WithAlpha(pal_.text2, (0.7f + 0.3f * xh) * fade), xt);
    }

    TextStyle tt; tt.size = 16.f; tt.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD; tt.display = true;
    g.Text(T(lang_, titlesTr[tourStep_], titlesEn[tourStep_]),
           D2D1::RectF(card.left + 20, card.top + 34, card.right - 20, card.top + 58), WithAlpha(pal_.text, fade), tt);

    TextStyle bd; bd.size = 12.5f; bd.wrap = true; bd.valign = ParaAlign::Top; bd.ellipsis = false;
    g.Text(T(lang_, bodiesTr[tourStep_], bodiesEn[tourStep_]),
           D2D1::RectF(card.left + 20, card.top + 62, card.right - 20, card.bottom - 52), WithAlpha(pal_.text2, fade), bd);

    // Step progress dots
    float dotY = card.bottom - 28.f;
    for (int i = 0; i < kTourSteps; ++i) {
        float dx = card.left + 24.f + i * 11.f;
        bool cur = (i == tourStep_);
        g.FillCircle(dx, dotY, cur ? 3.5f : 2.2f, cur ? WithAlpha(pal_.accent, fade) : WithAlpha(pal_.text2, 0.35f * fade));
    }

    // Tour action buttons: Skip / Back / Next (or Finish)
    float by = card.bottom - 44.f, bh = 30.f;
    bool isLast = (tourStep_ == kTourSteps - 1);
    Button(g, ID_TOUR_NEXT, Rect(card.right - 18 - 84, by, 84, bh),
           isLast ? T(lang_, L"Bitir", L"Done") : T(lang_, L"İleri", L"Next"), true);
    if (tourStep_ > 0)
        Button(g, ID_TOUR_BACK, Rect(card.right - 18 - 84 - 8 - 68, by, 68, bh), T(lang_, L"Geri", L"Back"), false);
    else
        Button(g, ID_TOUR_SKIP, Rect(card.right - 18 - 84 - 8 - 68, by, 68, bh), T(lang_, L"Atla", L"Skip"), false);
}

// ========================================================================= animation & events
bool StudioWindow::OnAnimate(float dt) {
    bool more = tabAnim_.Step(dt, 13.f);
    for (auto& kv : hover_) more |= kv.second.Step(dt, 16.f);
    for (auto& kv : toggleAnim_) more |= kv.second.Step(dt, 18.f);
    more |= preview_.Animate(dt);

    if (tourActive_) {
        tourTime_ += dt;
        tourL_.Step(dt, 11.f); tourT_.Step(dt, 11.f); tourR_.Step(dt, 11.f); tourB_.Step(dt, 11.f);
        tourRad_.Step(dt, 11.f); tourFade_.Step(dt, 10.f);
        more = true;
    }

    if (previewSimulating_) {
        static const wchar_t* fake[] = {L"bin\\app.exe", L"bin\\engine.dll", L"assets\\ui.pak", L"assets\\audio.pak", L"data\\config.json", L"docs\\readme.txt"};
        previewSimT_ += dt / 3.2f;
        WizardState& st = preview_.State();
        Lang pl = preview_.Language();
        st.progress = std::min(1.f, previewSimT_);
        st.currentFile = fake[std::min(5, (int)(previewSimT_ * 6))];
        st.phase = T(pl, L"DOSYALAR ÇIKARILIYOR", L"EXTRACTING FILES");
        st.speedText = L"48.4 MB/s";
        if (previewSimT_ >= 1.f) {
            previewSimulating_ = false;
            st.installing = false; st.done = true; st.failed = false;
            st.phase = T(pl, L"TAMAMLANDI", L"COMPLETE");
            st.currentFile = T(pl, L"Önizleme kurulumu tamamlandı", L"Preview installation complete");
            if (st.index + 1 < (int)st.steps.size()) preview_.Next();
        }
        more = true;
    }

    if (building_ || buildDone_) {
        uint64_t t = buildTotalBytes_.load(), d = buildDoneBytes_.load();
        buildProgress_.target = t ? (float)((double)d / t) : 0.f;
        if (!building_ && buildDone_) buildProgress_.target = buildOk_ ? 1.f : 0.f;
        more |= buildProgress_.Step(dt, 6.f);
        more |= building_.load();
    }
    if (!closingPrompt_ && buildDone_ && buildThread_.joinable() && !building_) {
        buildThread_.join();
        // Post to top-level loop so the modal dialog never runs nested inside WM_TIMER.
        PostMessageW(hwnd_, kMsgBuildFinished, 0, 0);
    }
    return more;
}

void StudioWindow::ShowBuildReportDialog() {
    if (buildOk_) {
        wchar_t buf[1024];
        swprintf(buf, 1024,
                 T(lang_,
                   L"Setup başarıyla oluşturuldu!\n\n%ls\n\nDosya sayısı: %u\nOrijinal boyut: %ls\nSıkıştırılmış arşiv: %ls (oran %.1f%%)\nNihai setup boyutu: %ls",
                   L"Setup built successfully!\n\n%ls\n\nFiles: %u\nOriginal size: %ls\nCompressed archive: %ls (ratio %.1f%%)\nFinal setup size: %ls"),
                 cfg_.outputPath.c_str(), buildResult_.fileCount, FormatBytes(buildResult_.originalBytes).c_str(),
                 FormatBytes(buildResult_.archiveBytes).c_str(), buildResult_.ratio * 100.0, FormatBytes(buildResult_.finalSize).c_str());
        ShowStudioMessage(hwnd_, lang_, DialogKind::Success, T(lang_, L"OBELISK — Derleme Tamamlandı", L"OBELISK — Build Complete"), buf, false, settings_.uiScale);
    } else {
        ShowStudioMessage(hwnd_, lang_, DialogKind::Error, T(lang_, L"OBELISK — Derleme Hatası", L"OBELISK — Build Error"),
                          std::wstring(T(lang_, L"Setup oluşturulamadı:\n", L"Could not build setup:\n")) + buildResult_.error, false, settings_.uiScale);
    }
}

bool StudioWindow::ToPreview(float x, float y, float& px, float& py) const {
    if (!Contains(previewRect_, x, y)) return false;
    px = (x - previewRect_.left) / previewScale_;
    py = (y - previewRect_.top) / previewScale_;
    return true;
}

void StudioWindow::UpdateSliderFromX(int sliderId, float x) {
    D2D1_RECT_F tr = sliderId == ID_SLIDER_RADIUS ? radiusTrack_ : (sliderId == ID_SLIDER_EFFECT ? effectTrack_ : dimTrack_);
    float x0 = tr.left + 7, x1 = tr.right - 7;
    if (x1 <= x0) return;
    float t = std::max(0.f, std::min(1.f, (x - x0) / (x1 - x0)));
    if (sliderId == ID_SLIDER_RADIUS) cfg_.theme.cornerRadius = std::round(t * 20.f);
    else if (sliderId == ID_SLIDER_EFFECT) cfg_.theme.bgEffectIntensity = t;
    else if (sliderId == ID_SLIDER_DIM) cfg_.theme.backgroundDim = t;
    ApplyConfigToPreview();
}

void StudioWindow::OnMouseMove(float x, float y) {
    if (draggingSlider_) { UpdateSliderFromX(draggingSlider_, x); return; }
    if (draggingScroll_ && scrollMax_ > 0) {
        float vpH = RH(sidebarVp_) - 12.f, th = RH(scrollThumb_);
        float rel = (y - (sidebarVp_.top + 6.f) - scrollDragOff_) / std::max(1.f, vpH - th);
        scrollY_ = std::max(0.f, std::min(scrollMax_, rel * scrollMax_));
        Invalidate();
        return;
    }

    int hit = 0;
    for (auto& z : zones_) if (z.enabled && z.id && Contains(z.r, x, y)) hit = z.id;
    bool redraw = false;
    if (hit != hot_) {
        if (hot_) hover_[hot_].target = 0;
        hot_ = hit;
        if (hot_) hover_[hot_].target = 1;
        redraw = true;
    }
    float px, py;
    if (!tourActive_ && ToPreview(x, y, px, py)) redraw |= preview_.MouseMove(px, py);
    else redraw |= preview_.MouseMove(-1000, -1000);
    if (redraw) RequestAnimation();
}

void StudioWindow::OnMouseLeave() {
    if (hot_) { hover_[hot_].target = 0; hot_ = 0; RequestAnimation(); }
    if (preview_.MouseMove(-1000, -1000)) RequestAnimation();
}

void StudioWindow::OnCaptureLost() {
    draggingSlider_ = 0;
    draggingScroll_ = false;
    pressed_ = 0;
    preview_.CancelPress();
}

void StudioWindow::OnMouseDown(float x, float y) {
    pressed_ = 0;
    for (auto& z : zones_) if (z.enabled && z.id && Contains(z.r, x, y)) pressed_ = z.id;
    if (pressed_ == ID_SLIDER_RADIUS || pressed_ == ID_SLIDER_DIM || pressed_ == ID_SLIDER_EFFECT) {
        draggingSlider_ = pressed_;
        UpdateSliderFromX(draggingSlider_, x);
        return;
    }
    if (pressed_ == ID_SCROLL_BAR) {
        draggingScroll_ = true;
        scrollDragOff_ = y - scrollThumb_.top;
        return;
    }
    if (pressed_ >= kFocusZoneBase && pressed_ < kFocusZoneBase + ED_COUNT) {
        int slot = pressed_ - kFocusZoneBase;
        ReleaseCapture();
        if (edits_[slot] && lastEditVis_[slot]) SetFocus(edits_[slot]);
        pressed_ = 0;
        return;
    }
    float px, py;
    if (!tourActive_ && ToPreview(x, y, px, py)) preview_.MouseDown(px, py);
}

void StudioWindow::OnMouseUp(float x, float y) {
    if (draggingSlider_) { draggingSlider_ = 0; RequestAnimation(); return; }
    if (draggingScroll_) { draggingScroll_ = false; RequestAnimation(); return; }
    int hit = 0;
    for (auto& z : zones_) if (z.enabled && z.id && Contains(z.r, x, y)) hit = z.id;
    int p = pressed_;
    pressed_ = 0;
    if (hit && hit == p) { Click(hit); return; }
    float px, py;
    if (!tourActive_ && ToPreview(x, y, px, py)) PreviewAction(preview_.MouseUp(px, py));
}

void StudioWindow::OnMouseWheel(float x, float y, float d) {
    if (tourActive_) return;
    if (Contains(sidebarVp_, x, y) && scrollMax_ > 0) {
        float before = scrollY_;
        scrollY_ = std::max(0.f, std::min(scrollMax_, scrollY_ - d * 48.f));
        if (scrollY_ != before) Invalidate();
        return;
    }
    float px, py;
    if (ToPreview(x, y, px, py) && preview_.MouseWheel(px, py, d)) Invalidate();
}

void StudioWindow::OnResize(float, float) { Invalidate(); }

void StudioWindow::OnDpiChanged(float scale) {
    RecreateEditFont(scale);
    for (int i = 0; i < ED_COUNT; ++i) lastEditPx_[i] = {0, 0, 0, 0};
    Invalidate();
}

bool StudioWindow::IsCaptionArea(float x, float y) {
    return y < captionHeight_ && !Contains(captionLangBar_, x, y) && !Contains(captionScaleBar_, x, y) && !Contains(captionHelpBtn_, x, y);
}

bool StudioWindow::IsHandCursor(float x, float y) const {
    for (auto& z : zones_)
        if (z.enabled && z.id && !(z.id >= kFocusZoneBase && z.id < kFocusZoneBase + ED_COUNT) && Contains(z.r, x, y))
            return true;
    float px, py;
    if (!tourActive_ && ToPreview(x, y, px, py)) return preview_.IsInteractive(px, py);
    return false;
}

LRESULT StudioWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    if (msg == kMsgBuildFinished) {
        if (!closingPrompt_) ShowBuildReportDialog();
        handled = true;
        return 0;
    }
    if (msg == kMsgFirstRunPrompt) {
        if (!settings_.tutorialSeen) {
            settings_.tutorialSeen = true;
            SaveStudioSettings(settings_);
            bool want = ShowStudioMessage(
                hwnd_, lang_, DialogKind::Question,
                T(lang_, L"OBELISK'e Hoş Geldiniz", L"Welcome to OBELISK"),
                T(lang_, L"Uygulamayı ilk kez açıyorsunuz. Hızlı ve görsel bir rehber turu ile arayüzü tanımak ister misiniz?",
                         L"First time here? Would you like a quick visual tour of the workspace?"),
                true, settings_.uiScale);
            if (want) StartTutorial();
        }
        handled = true;
        return 0;
    }
    if (tourActive_ && msg == WM_KEYDOWN) {
        if (wp == VK_ESCAPE) { StopTutorial(); handled = true; return 0; }
        if (wp == VK_RIGHT || wp == VK_RETURN || wp == VK_SPACE) {
            if (tourStep_ + 1 < kTourSteps) SetTourStep(tourStep_ + 1);
            else StopTutorial();
            handled = true;
            return 0;
        }
        if (wp == VK_LEFT && tourStep_ > 0) { SetTourStep(tourStep_ - 1); handled = true; return 0; }
    }
    if (msg == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
        if (wp == 'S') { SaveProject(false); handled = true; return 0; }
        if (wp == 'O') { Click(ID_OPEN); handled = true; return 0; }
        if (wp == VK_OEM_PLUS || wp == VK_ADD) { StepUiScale(+1); handled = true; return 0; }
        if (wp == VK_OEM_MINUS || wp == VK_SUBTRACT) { StepUiScale(-1); handled = true; return 0; }
        if (wp == '0' || wp == VK_NUMPAD0) { StepUiScale(0); handled = true; return 0; }
    }
    if (msg == WM_CTLCOLOREDIT) {
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB(0xF0, 0xEE, 0xE9));
        SetBkColor(dc, RGB(0x14, 0x16, 0x1B));
        handled = true;
        return (LRESULT)editBrush_;
    }
    if (msg == WM_COMMAND) {
        UINT id = LOWORD(wp);
        if (id >= kEditBaseId && id < kEditBaseId + ED_COUNT) {
            EditSlot slot = (EditSlot)(id - kEditBaseId);
            WORD code = HIWORD(wp);
            if (code == EN_CHANGE) OnEditChanged(slot);
            else if (code == EN_SETFOCUS) { focusedEdit_ = (int)slot; Invalidate(); }
            else if (code == EN_KILLFOCUS) {
                if (focusedEdit_ == (int)slot) focusedEdit_ = -1;
                if (slot >= ED_HEX_BG && slot <= ED_HEX_TEXT) PopulateHexEdits();
                Invalidate();
            }
            handled = true;
            return 0;
        }
    }
    handled = false;
    return 0;
}

// ========================================================================= actions
void StudioWindow::PreviewAction(WizardAction a) {
    WizardState& st = preview_.State();
    switch (a) {
        case WizardAction::None: return;
        case WizardAction::Next: if (preview_.CanGoNext()) preview_.Next(); break;
        case WizardAction::Back: preview_.Back(); break;
        case WizardAction::Install:
            if (!preview_.CanGoNext()) break;
            preview_.Next();
            st.installing = true; st.done = false; st.failed = false; st.progress = 0; st.shownProgress.Set(0);
            previewSimulating_ = true; previewSimT_ = 0;
            break;
        case WizardAction::Cancel:
        case WizardAction::Finish:
            previewSimulating_ = false;
            st.installing = st.done = st.failed = false;
            st.progress = 0; st.shownProgress.Set(0); st.licenseAccepted = false;
            preview_.GoTo(0);
            break;
        case WizardAction::Browse: break;
        case WizardAction::ToggleLicense: st.licenseAccepted = !st.licenseAccepted; break;
        case WizardAction::ToggleDesktop: st.desktop = !st.desktop; break;
        case WizardAction::ToggleStartMenu: st.startMenu = !st.startMenu; break;
        case WizardAction::ToggleLaunch: st.launchAfter = !st.launchAfter; break;
    }
    RequestAnimation();
    Invalidate();
}

void StudioWindow::StepUiScale(int delta) {
    static const float steps[] = {0.80f, 0.90f, 1.00f, 1.10f, 1.20f, 1.30f};
    const int n = 6;
    float next = 1.00f;
    if (delta != 0) {
        int cur = 2;
        float best = 10.f;
        for (int i = 0; i < n; ++i) {
            float d = std::fabs(settings_.uiScale - steps[i]);
            if (d < best) { best = d; cur = i; }
        }
        cur = std::max(0, std::min(n - 1, cur + delta));
        next = steps[cur];
    }
    if (std::fabs(next - settings_.uiScale) < 0.001f) return;
    settings_.uiScale = next;
    SaveStudioSettings(settings_);
    SetUiScale(next);
}

void StudioWindow::Click(int id) {
    if (id == ID_TOUR_HELP) { if (tourActive_) StopTutorial(); else StartTutorial(); return; }
    if (id == ID_TOUR_SKIP) { StopTutorial(); return; }
    if (id == ID_TOUR_BACK) { if (tourStep_ > 0) SetTourStep(tourStep_ - 1); return; }
    if (id == ID_TOUR_NEXT) { if (tourStep_ + 1 < kTourSteps) SetTourStep(tourStep_ + 1); else StopTutorial(); return; }
    if (id == ID_SCALE_DOWN) { StepUiScale(-1); return; }
    if (id == ID_SCALE_RESET) { StepUiScale(0); return; }
    if (id == ID_SCALE_UP) { StepUiScale(+1); return; }
    if (id >= ID_STUDIO_LANG0 && id < ID_STUDIO_LANG0 + 3) {
        const wchar_t* codes[3] = {L"auto", L"tr", L"en"};
        Lang prev = lang_;
        settings_.language = codes[id - ID_STUDIO_LANG0];
        lang_ = ResolveLang(settings_.language);
        SaveStudioSettings(settings_);
        if (prev != lang_) {
            bool wasClean = !IsDirty();
            if (cfg_.licenseText == DefaultLicenseText(prev)) {
                cfg_.licenseText = DefaultLicenseText(lang_);
                SetEditText(ED_LICENSE, ToCrLf(cfg_.licenseText));
            }
            if (cfg_.theme.preset == L"Özel" || cfg_.theme.preset == L"Custom")
                cfg_.theme.preset = T(lang_, L"Özel", L"Custom");
            UpdateEditPlaceholders();
            ApplyConfigToPreview();
            if (wasClean) MarkClean();
        }
    } else if (id >= ID_SETUP_LANG0 && id < ID_SETUP_LANG0 + 3) {
        const wchar_t* codes[3] = {L"auto", L"tr", L"en"};
        cfg_.language = codes[id - ID_SETUP_LANG0];
        ApplyConfigToPreview();
    } else if (id >= ID_TAB0 && id < ID_TAB0 + TabCount) {
        Tab nt = (Tab)(id - ID_TAB0);
        if (tab_ != nt) {
            HideAllEdits();
            tab_ = nt;
            scrollY_ = 0;
            tabAnim_.target = (float)tab_;
            hover_.clear(); hot_ = 0;
            activeColorSlot_ = -1;
        }
    } else if (id >= ID_PRESET0 && id < ID_PRESET0 + (int)ThemePresets().size()) {
        ApplyPreset(cfg_.theme, ThemePresets()[id - ID_PRESET0].name);
        PopulateHexEdits();
        ApplyConfigToPreview();
    } else if (id >= ID_LAYOUT0 && id < ID_LAYOUT0 + 3) {
        cfg_.theme.layout = (LayoutKind)(id - ID_LAYOUT0);
        ApplyConfigToPreview();
    } else if (id >= ID_BGEFFECT0 && id < ID_BGEFFECT0 + 5) {
        cfg_.theme.bgEffect = (BgEffect)(id - ID_BGEFFECT0);
        ApplyConfigToPreview();
    } else if (id >= ID_PROGRESS0 && id < ID_PROGRESS0 + 3) {
        cfg_.theme.progress = (ProgressStyle)(id - ID_PROGRESS0);
        ApplyConfigToPreview();
        WizardState& st = preview_.State();
        for (size_t i = 0; i < st.steps.size(); ++i) {
            if (st.steps[i] == WizardStep::Progress) {
                preview_.GoTo((int)i);
                st.installing = true; st.done = false; st.failed = false; st.progress = 0; st.shownProgress.Set(0);
                previewSimulating_ = true; previewSimT_ = 0;
                break;
            }
        }
    } else if (id >= ID_COLOR_SWATCH0 && id < ID_COLOR_SWATCH0 + 4) {
        int s = id - ID_COLOR_SWATCH0;
        activeColorSlot_ = (activeColorSlot_ == s) ? -1 : s;
    } else if (id >= ID_COLOR_DIALOG0 && id < ID_COLOR_DIALOG0 + 4) {
        OpenThemedColorPicker(id - ID_COLOR_DIALOG0);
    } else if (id >= ID_PALETTE_PICK0 && id < ID_PALETTE_PICK0 + 12) {
        if (activeColorSlot_ >= 0 && activeColorSlot_ < 4)
            ApplyCustomColor(activeColorSlot_, kSwatches[activeColorSlot_][id - ID_PALETTE_PICK0], true);
    } else if (id >= ID_STEP0 && id < ID_STEP0 + 11) {
        bool* vals[11] = {&cfg_.steps.welcome, &cfg_.steps.license, &cfg_.steps.directory, &cfg_.steps.components, &cfg_.steps.progress,
                          &cfg_.steps.finish, &cfg_.options.desktopShortcut, &cfg_.options.startMenuShortcut,
                          &cfg_.options.launchAfterInstall, &cfg_.options.registerUninstall, &cfg_.options.requireAdmin};
        *vals[id - ID_STEP0] = !*vals[id - ID_STEP0];
        cfg_.steps.progress = true;
        ApplyConfigToPreview();
    } else if (id >= ID_PREVIEW_STEP0 && id < ID_PREVIEW_STEP0 + 16) {
        int idx = id - ID_PREVIEW_STEP0;
        WizardState& st = preview_.State();
        if (idx >= 0 && idx < (int)st.steps.size()) {
            WizardStep target = st.steps[idx];
            preview_.GoTo(idx);
            if (target == WizardStep::Progress) {
                st.installing = true; st.done = false; st.failed = false; st.progress = 0; st.shownProgress.Set(0);
                previewSimulating_ = true; previewSimT_ = 0;
            } else if (target == WizardStep::Finish) {
                previewSimulating_ = false;
                st.installing = false; st.done = true; st.failed = false; st.progress = 1.f; st.shownProgress.Set(1.f);
            } else {
                previewSimulating_ = false;
                st.installing = false;
            }
        }
    } else if (id >= ID_REMOVE_SRC0 && id < ID_REMOVE_SRC0 + (int)cfg_.sources.size()) {
        cfg_.sources.erase(cfg_.sources.begin() + (id - ID_REMOVE_SRC0));
        RecalcSources();
        ApplyConfigToPreview();
    } else switch (id) {
        case ID_PREVIEW_RESET: PreviewAction(WizardAction::Finish); return;
        case ID_DIR_LOCAL:
            cfg_.installDir = L"%LOCALAPPDATA%\\" + SanitizeName(cfg_.appName);
            cfg_.options.requireAdmin = false;
            SetEditText(ED_INSTALL_DIR, cfg_.installDir);
            ApplyConfigToPreview();
            break;
        case ID_DIR_PROGFILES:
            cfg_.installDir = L"%ProgramFiles%\\" + SanitizeName(cfg_.appName);
            cfg_.options.requireAdmin = true;
            SetEditText(ED_INSTALL_DIR, cfg_.installDir);
            ApplyConfigToPreview();
            break;
        case ID_CYCLE_EXE:
            if (!detectedExes_.empty()) {
                size_t next = 0;
                for (size_t i = 0; i < detectedExes_.size(); ++i)
                    if (_wcsicmp(detectedExes_[i].c_str(), cfg_.mainExe.c_str()) == 0) { next = (i + 1) % detectedExes_.size(); break; }
                cfg_.mainExe = detectedExes_[next];
                SetEditText(ED_MAIN_EXE, cfg_.mainExe);
                ApplyConfigToPreview();
            }
            break;
        case ID_ADD_FOLDER: {
            std::wstring d;
            if (PickFolder(hwnd_, L"", d, T(lang_, L"Paketlenecek klasörü seçin", L"Select folder to package"))) {
                bool dup = false;
                for (auto& s : cfg_.sources) if (_wcsicmp(s.c_str(), d.c_str()) == 0) dup = true;
                if (!dup) cfg_.sources.push_back(d);
                RecalcSources(); ApplyConfigToPreview();
            }
            break;
        }
        case ID_ADD_FILES: {
            std::vector<std::wstring> files;
            if (PickOpenFiles(hwnd_, {{T(lang_, L"Tüm dosyalar", L"All files"), L"*.*"}}, files,
                              T(lang_, L"Paketlenecek dosyaları seçin", L"Select files to package"))) {
                for (auto& f : files) {
                    bool dup = false;
                    for (auto& s : cfg_.sources) if (_wcsicmp(s.c_str(), f.c_str()) == 0) dup = true;
                    if (!dup) cfg_.sources.push_back(f);
                }
                RecalcSources(); ApplyConfigToPreview();
            }
            break;
        }
        case ID_CLEAR_SOURCES: cfg_.sources.clear(); RecalcSources(); ApplyConfigToPreview(); break;
        case ID_PICK_ICON: {
            std::wstring f;
            if (PickOpenFile(hwnd_, {{T(lang_, L"İkon Dosyası", L"Icon File"), L"*.ico"}}, f,
                             T(lang_, L"Özel .ico seçin", L"Select custom .ico"))) {
                cfg_.iconPath = f;
                dirty_ = IsDirty();
            }
            break;
        }
        case ID_CLEAR_ICON: cfg_.iconPath.clear(); dirty_ = IsDirty(); break;
        case ID_PICK_LOGO: {
            std::wstring f;
            if (PickOpenFile(hwnd_, {{T(lang_, L"Görseller", L"Images"), L"*.png;*.jpg;*.jpeg;*.bmp"}}, f,
                             T(lang_, L"Logo görseli seçin", L"Select logo image"))) {
                cfg_.logoPath = f; ApplyConfigToPreview(true);
            }
            break;
        }
        case ID_CLEAR_LOGO: cfg_.logoPath.clear(); ApplyConfigToPreview(true); break;
        case ID_PICK_BG: {
            std::wstring f;
            if (PickOpenFile(hwnd_, {{T(lang_, L"Görseller", L"Images"), L"*.png;*.jpg;*.jpeg;*.bmp"}}, f,
                             T(lang_, L"Arka plan görseli seçin", L"Select background image"))) {
                cfg_.backgroundPath = f; ApplyConfigToPreview(true);
            }
            break;
        }
        case ID_CLEAR_BG: cfg_.backgroundPath.clear(); ApplyConfigToPreview(true); break;
        case ID_SAVE: SaveProject(false); break;
        case ID_SAVE_AS: SaveProject(true); break;
        case ID_OPEN: {
            std::wstring f;
            if (PickOpenFile(hwnd_, {{T(lang_, L"OBELISK Projesi", L"OBELISK Project"), L"*.obelisk"}}, f,
                             T(lang_, L"Proje Aç", L"Open Project"))) {
                OpenProjectPath(f);
            }
            break;
        }
        case ID_OPEN_OUT_DIR:
            if (!cfg_.outputPath.empty() && FileExists(cfg_.outputPath))
                ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + cfg_.outputPath + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            break;
        case ID_RUN_SETUP:
            if (!cfg_.outputPath.empty() && FileExists(cfg_.outputPath))
                LaunchFile(cfg_.outputPath, PathParent(cfg_.outputPath));
            break;
        case ID_BUILD: StartBuild(); break;
    }
    RequestAnimation();
    Invalidate();
}

void StudioWindow::MarkClean() {
    savedSnapshot_ = ProjectToJson(cfg_, true).Dump(false);
    dirty_ = false;
}

bool StudioWindow::IsDirty() const {
    return ProjectToJson(cfg_, true).Dump(false) != savedSnapshot_;
}

bool StudioWindow::ConfirmDiscardDirty() {
    if (!IsDirty()) return true;
    return ShowStudioMessage(hwnd_, lang_, DialogKind::Question, L"OBELISK",
                             T(lang_, L"Mevcut projedeki kaydedilmemiş değişiklikler kaybolacak. Devam edilsin mi?",
                                      L"Unsaved changes in the current project will be lost. Continue?"),
                             true, settings_.uiScale);
}

void StudioWindow::OpenProjectPath(const std::wstring& path) {
    if (!ConfirmDiscardDirty()) return;
    ProjectConfig c;
    std::wstring err;
    if (LoadProjectFile(path, c, err)) {
        cfg_ = c;
        projectPath_ = path;
        buildDone_ = false;
        buildOk_ = false;
        RecalcSources();
        PopulateEditsFromConfig();
        ApplyConfigToPreview(true);
        MarkClean();
        Invalidate();
    } else {
        ShowStudioMessage(hwnd_, lang_, DialogKind::Error, L"OBELISK", err, false, settings_.uiScale);
    }
}

void StudioWindow::OnDropFiles(HDROP hDrop, float x, float y) {
    if (building_ || tourActive_) return;
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    if (count == 0) return;
    std::vector<std::wstring> paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        if (len == 0) continue;
        std::wstring p(len + 1, L'\0');
        DragQueryFileW(hDrop, i, &p[0], len + 1);
        p.resize(len);
        paths.push_back(std::move(p));
    }
    if (paths.empty()) return;

    auto extEq = [](const std::wstring& p, const wchar_t* ext) {
        size_t n = wcslen(ext);
        return p.size() > n && _wcsicmp(p.c_str() + p.size() - n, ext) == 0;
    };
    auto isImage = [&](const std::wstring& p) {
        return extEq(p, L".png") || extEq(p, L".jpg") || extEq(p, L".jpeg") || extEq(p, L".bmp");
    };

    // 1. Single .obelisk project file -> open project from any tab
    if (paths.size() == 1 && FileExists(paths[0]) && extEq(paths[0], L".obelisk")) {
        OpenProjectPath(paths[0]);
        return;
    }

    // 2. Theme tab + single image -> assign Background (on bg card) or Logo (elsewhere on Theme tab)
    if (tab_ == TabTheme && paths.size() == 1 && FileExists(paths[0]) && isImage(paths[0])) {
        if (Contains(bgCardRect_, x, y)) cfg_.backgroundPath = paths[0];
        else cfg_.logoPath = paths[0];
        ApplyConfigToPreview(true);
        return;
    }

    // 3. General tab + single .ico dropped onto the Icon card -> assign custom EXE icon
    if (tab_ == TabGeneral && paths.size() == 1 && FileExists(paths[0]) && extEq(paths[0], L".ico") &&
        Contains(iconCardRect_, x, y)) {
        cfg_.iconPath = paths[0];
        dirty_ = IsDirty();
        Invalidate();
        return;
    }

    // 4. Otherwise add all dropped files/folders to package sources
    bool added = false;
    for (const auto& p : paths) {
        if (!DirExists(p) && !FileExists(p)) continue;
        if (FileExists(p) && extEq(p, L".obelisk")) continue;
        bool dup = false;
        for (const auto& s : cfg_.sources) if (_wcsicmp(s.c_str(), p.c_str()) == 0) { dup = true; break; }
        if (!dup) { cfg_.sources.push_back(p); added = true; }
    }
    if (added) {
        RecalcSources();
        ApplyConfigToPreview();
    }
}

void StudioWindow::SaveProject(bool saveAs) {
    std::wstring f = projectPath_;
    if (saveAs || f.empty()) {
        std::wstring def = SanitizeName(cfg_.appName) + L".obelisk";
        if (!PickSaveFile(hwnd_, {{T(lang_, L"OBELISK Projesi", L"OBELISK Project"), L"*.obelisk"}}, def, L"obelisk", f,
                          T(lang_, L"Projeyi Kaydet", L"Save Project"))) return;
    }
    if (SaveProjectFile(f, cfg_)) {
        projectPath_ = f;
        MarkClean();
        Invalidate();
    } else {
        ShowStudioMessage(hwnd_, lang_, DialogKind::Error, L"OBELISK",
                          T(lang_, L"Proje dosyası kaydedilemedi.", L"Could not save project file."), false, settings_.uiScale);
    }
}

void StudioWindow::StartBuild() {
    if (building_ || cfg_.sources.empty()) return;
    if (buildThread_.joinable()) buildThread_.join();
    std::wstring out;
    std::wstring def = cfg_.outputPath.empty() ? SanitizeName(cfg_.appName) + L"_Setup.exe" : PathFileName(cfg_.outputPath);
    if (!PickSaveFile(hwnd_, {{T(lang_, L"Uygulama", L"Executable"), L"*.exe"}}, def, L"exe", out,
                      T(lang_, L"Tek EXE Setup Kaydet", L"Save Single-EXE Setup"))) return;
    cfg_.outputPath = out;
    building_ = true;
    buildDone_ = false;
    buildCancel_ = false;
    buildDoneBytes_ = 0;
    buildTotalBytes_ = 1;
    buildProgress_.Set(0);
    ProjectConfig snapshot = cfg_;
    if (snapshot.appName.find_first_not_of(L" \t\r\n") == std::wstring::npos) snapshot.appName = L"Application";
    buildThread_ = std::thread([this, snapshot, out]() {
        BuildResult res;
        bool ok = BuildSetup(snapshot, GetSelfPath(), out, res,
            [this](BuildPhase ph, uint64_t d, uint64_t t, const std::wstring& item) {
                if (ph == BuildPhase::Archive) { buildDoneBytes_ = d; buildTotalBytes_ = t ? t : 1; }
                std::lock_guard<std::mutex> l(buildMtx_);
                buildItem_ = item;
            }, &buildCancel_);
        buildResult_ = res;
        buildOk_ = ok;
        buildDone_ = true;
        building_ = false;
    });
    RequestAnimation();
}

bool StudioWindow::OnCloseRequest() {
    if (building_) {
        closingPrompt_ = true;
        bool yes = ShowStudioMessage(hwnd_, lang_, DialogKind::Warning, L"OBELISK",
                                     T(lang_, L"Derleme sürüyor. İptal edip çıkılsın mı?",
                                              L"Build is in progress. Cancel and exit?"),
                                     true, settings_.uiScale);
        closingPrompt_ = false;
        if (!yes) {
            if (buildDone_ && !building_) {
                if (buildThread_.joinable()) buildThread_.join();
                PostMessageW(hwnd_, kMsgBuildFinished, 0, 0);
            }
            return false;
        }
        buildCancel_ = true;
        if (buildThread_.joinable()) buildThread_.join();
        return true;
    }
    if (IsDirty()) {
        return ShowStudioMessage(hwnd_, lang_, DialogKind::Question, L"OBELISK",
                                 T(lang_, L"Kaydedilmemiş değişiklikler var. Kaydetmeden çıkmak istiyor musunuz?",
                                          L"You have unsaved changes. Exit without saving?"),
                                 true, settings_.uiScale);
    }
    return true;
}

}} // namespace obk::ui
