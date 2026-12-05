// OBELISK — Builder Studio: full Noir Atelier designer with bilingual TR/EN support,
// native Win32 EDIT fields, custom D2D sliders/toggles/color picker, background effects,
// scrollable tabs and interactive live preview.
#pragma once
#include "installer_window.h"
#include "../core/packager.h"
#include "../core/i18n.h"

namespace obk { namespace ui {

class StudioWindow : public FramelessWindow {
public:
    StudioWindow();
    ~StudioWindow() override;
    bool Init(const std::wstring& projectToOpen);

protected:
    void OnPaint(Graphics& g, float w, float h) override;
    void OnAfterPaint() override { SyncEdits(); }
    bool OnAnimate(float dt) override;
    void OnMouseMove(float x, float y) override;
    void OnMouseDown(float x, float y) override;
    void OnMouseUp(float x, float y) override;
    void OnMouseWheel(float x, float y, float d) override;
    void OnMouseLeave() override;
    void OnCaptureLost() override;
    void OnResize(float w, float h) override;
    void OnDpiChanged(float scale) override;
    void OnDropFiles(HDROP hDrop, float x, float y) override;
    bool OnCloseRequest() override;
    bool IsCaptionArea(float x, float y) override;
    bool IsHandCursor(float x, float y) const override;
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;

private:
    enum Tab { TabGeneral, TabTheme, TabSteps, TabExport, TabCount };

    enum EditSlot {
        ED_APP_NAME = 0,
        ED_VERSION,
        ED_PUBLISHER,
        ED_INSTALL_DIR,
        ED_MAIN_EXE,
        ED_HEX_BG,
        ED_HEX_SURFACE,
        ED_HEX_ACCENT,
        ED_HEX_TEXT,
        ED_LICENSE,
        ED_COUNT
    };

    struct Zone { D2D1_RECT_F r{}; int id = 0; bool enabled = true; };

    enum Ids {
        ID_TAB0 = 10,
        ID_STUDIO_LANG0 = 20,       // 3 pills in caption bar: Auto, TR, EN
        ID_SCALE_DOWN = 23, ID_SCALE_RESET, ID_SCALE_UP, ID_TOUR_HELP,
        ID_SETUP_LANG0 = 28,        // 3 chips in General tab: Auto, TR, EN
        ID_TOUR_NEXT = 95, ID_TOUR_BACK, ID_TOUR_SKIP,
        ID_PRESET0 = 30,
        ID_LAYOUT0 = 50,
        ID_PROGRESS0 = 60,
        ID_BGEFFECT0 = 64,          // 5 chips: None, Glow, DotGrid, Aurora, Mesh
        ID_DIR_LOCAL = 72, ID_DIR_PROGFILES, ID_CYCLE_EXE,
        ID_ADD_FOLDER = 80, ID_ADD_FILES, ID_CLEAR_SOURCES,
        ID_PICK_ICON, ID_CLEAR_ICON,
        ID_PICK_LOGO, ID_CLEAR_LOGO,
        ID_PICK_BG, ID_CLEAR_BG,
        ID_BUILD, ID_SAVE, ID_SAVE_AS, ID_OPEN,
        ID_OPEN_OUT_DIR, ID_RUN_SETUP,
        ID_PREVIEW_RESET,
        ID_SLIDER_RADIUS, ID_SLIDER_DIM, ID_SLIDER_EFFECT,
        ID_SCROLL_BAR,
        ID_STEP0 = 120,             // 10 toggles (6 steps + 4 options)
        ID_COLOR_SWATCH0 = 150,     // 4 color rows (open inline palette)
        ID_COLOR_DIALOG0 = 160,     // 4 themed HSV color picker buttons
        ID_PALETTE_PICK0 = 170,     // 12 curated swatches
        ID_PREVIEW_STEP0 = 200,     // step quick-jump pills in preview header
        ID_REMOVE_SRC0 = 1000,      // individual source removal buttons (supports thousands of files)
    };

    // Paint helpers
    void PaintSidebar(Graphics& g, const D2D1_RECT_F& r);
    void PaintPreview(Graphics& g, const D2D1_RECT_F& r);
    void PaintTutorialOverlay(Graphics& g, float w, float h);
    float PaintTabGeneral(Graphics& g, D2D1_RECT_F r, float y);
    float PaintTabTheme(Graphics& g, D2D1_RECT_F r, float y);
    float PaintTabSteps(Graphics& g, D2D1_RECT_F r, float y);
    float PaintTabExport(Graphics& g, D2D1_RECT_F r, float y);

    void Button(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool primary, bool enabled = true);
    void Chip(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool active);
    void SmallIconBtn(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& sym, bool danger = false);
    void EditBox(Graphics& g, EditSlot slot, const D2D1_RECT_F& box, const std::wstring& fallbackText, bool multiline = false);
    void Slider(Graphics& g, int id, const D2D1_RECT_F& trackRect, float t, const std::wstring& label, const std::wstring& valueText);
    void ToggleRow(Graphics& g, int id, const D2D1_RECT_F& row, const std::wstring& label, bool on, bool locked = false);
    float Hover(int id) { auto it = hover_.find(id); return it == hover_.end() ? 0.f : it->second.value; }
    bool IsSidebarZone(int id) const;

    // Native edit helpers
    void CreateEdits();
    void RecreateEditFont(float scale);
    void PopulateEditsFromConfig();
    void PopulateHexEdits();
    void UpdateEditPlaceholders();
    void HideAllEdits();
    void SyncEdits();
    void OnEditChanged(EditSlot slot);
    std::wstring ReadEditText(EditSlot slot) const;
    void SetEditText(EditSlot slot, const std::wstring& text);

    // Interactions & logic
    void Click(int id);
    void StepUiScale(int delta);    // -1 down, 0 reset to 100%, +1 up
    void StartTutorial();
    void SetTourStep(int step);
    void StopTutorial();
    D2D1_RECT_F CurrentTourTarget(float& outRadius) const;
    void ShowBuildReportDialog();
    void PreviewAction(WizardAction a);
    void ApplyConfigToPreview(bool reloadImages = false);
    void ApplyCustomColor(int slot, uint32_t rgb, bool updateHexEdit = true);
    void OpenThemedColorPicker(int slot);
    void UpdateSliderFromX(int sliderId, float x);
    void RecalcSources();
    void StartBuild();
    void SaveProject(bool saveAs);
    void OpenProjectPath(const std::wstring& path);
    void MarkClean();
    bool IsDirty() const;
    bool ConfirmDiscardDirty();
    bool ToPreview(float x, float y, float& px, float& py) const;

    ProjectConfig cfg_;
    std::wstring projectPath_;
    std::string savedSnapshot_;
    bool dirty_ = false;
    D2D1_RECT_F iconCardRect_{}, logoCardRect_{}, bgCardRect_{};
    Palette pal_;
    StudioSettings settings_;
    Lang lang_ = Lang::Tr;
    D2D1_RECT_F captionLangBar_{};
    D2D1_RECT_F captionScaleBar_{};
    D2D1_RECT_F captionHelpBtn_{};

    // Quick Tutorial spotlight tour state
    bool tourActive_ = false;
    int tourStep_ = 0;
    float tourTime_ = 0.f;
    Anim tourL_, tourT_, tourR_, tourB_, tourRad_, tourFade_;
    D2D1_RECT_F tourRectTabs_{}, tourRectSidebarBody_{}, tourRectPreview_{}, tourRectTopTools_{}, tourRectBuild_{};

    Tab tab_ = TabGeneral;
    Anim tabAnim_;
    std::vector<Zone> zones_;
    std::map<int, Anim> hover_;
    std::map<int, Anim> toggleAnim_;
    int hot_ = 0, pressed_ = 0;

    // Sidebar scroll
    D2D1_RECT_F sidebarVp_{};
    D2D1_RECT_F scrollThumb_{};
    float scrollY_ = 0.f, scrollMax_ = 0.f;
    bool draggingScroll_ = false;
    float scrollDragOff_ = 0.f;

    // Sliders & inline color palette
    D2D1_RECT_F radiusTrack_{}, dimTrack_{}, effectTrack_{};
    int draggingSlider_ = 0;
    int activeColorSlot_ = -1;

    // Native child EDIT controls
    HWND edits_[ED_COUNT]{};
    D2D1_RECT_F editRects_[ED_COUNT]{};
    bool editWanted_[ED_COUNT]{};
    RECT lastEditPx_[ED_COUNT]{};
    bool lastEditVis_[ED_COUNT]{};
    bool editMultiline_[ED_COUNT]{};
    int focusedEdit_ = -1;
    bool syncingEdits_ = false;
    HFONT editFont_ = nullptr;
    HBRUSH editBrush_ = nullptr;

    // Preview
    WizardView preview_;
    D2D1_RECT_F previewRect_{};
    float previewScale_ = 1.f;
    bool previewSimulating_ = false;
    float previewSimT_ = 0.f;
    std::wstring loadedLogoPath_, loadedBgPath_;

    // Source scan
    uint64_t sourceBytes_ = 0;
    uint32_t sourceFiles_ = 0;
    std::vector<std::wstring> detectedExes_;

    // Build thread
    std::thread buildThread_;
    std::atomic<bool> building_{false}, buildDone_{false}, buildCancel_{false};
    bool closingPrompt_ = false;
    std::atomic<uint64_t> buildDoneBytes_{0}, buildTotalBytes_{0};
    std::mutex buildMtx_;
    std::wstring buildItem_;
    BuildResult buildResult_;
    bool buildOk_ = false;
    Anim buildProgress_;
};

}} // namespace obk::ui
