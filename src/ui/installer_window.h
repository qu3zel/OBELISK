// OBELISK — installer wizard (WizardView is shared with the Studio live preview).
#pragma once
#include "d2d_renderer.h"
#include "../core/install_engine.h"
#include "../core/i18n.h"
#include <thread>
#include <memory>

namespace obk { namespace ui {

enum class WizardStep { Welcome, License, Directory, Components, Progress, Finish };

// Actions emitted by the view; the host decides what they mean (real install vs. preview simulation).
enum class WizardAction { None, Next, Back, Cancel, Browse, Install, Finish, ToggleLicense, ToggleDesktop, ToggleStartMenu, ToggleLaunch };

struct WizardState {
    std::vector<WizardStep> steps;
    int index = 0;
    bool licenseAccepted = false;
    std::wstring installDir;
    bool desktop = true, startMenu = true, launchAfter = true;
    float progress = 0;                  // target 0..1
    Anim shownProgress;                  // interpolated
    std::wstring currentFile, speedText, phase;
    bool installing = false, done = false, failed = false;
    std::wstring error;
    uint64_t freeBytes = 0;
    bool freeKnown = false;
};

class WizardView {
public:
    void SetConfig(const ProjectConfig& cfg);           // rebuilds the step list, keeps position when possible
    void SetLogo(const uint8_t* data, size_t size) { logo_.LoadFromMemory(data, size); }
    void SetBackground(const uint8_t* data, size_t size) { bg_.LoadFromMemory(data, size); }
    void ClearImages() { logo_.Reset(); bg_.Reset(); }
    Image& Logo() { return logo_; }
    Image& Background() { return bg_; }

    void Paint(Graphics& g, const D2D1_RECT_F& bounds);
    bool Animate(float dt);                              // true while animating

    bool MouseMove(float x, float y);                    // true when a redraw is needed
    void MouseDown(float x, float y);
    WizardAction MouseUp(float x, float y);
    void CancelPress() { pressed_ = 0; }
    bool MouseWheel(float x, float y, float delta);
    bool IsInteractive(float x, float y) const;          // used to keep caption drag off widgets

    void GoTo(int index);
    void Next();
    void Back();
    WizardStep Current() const { return state_.steps.empty() ? WizardStep::Welcome : state_.steps[state_.index]; }
    bool CanGoNext() const;
    bool IsLastBeforeInstall() const;
    std::wstring StepTitle(WizardStep s) const;

    WizardState& State() { return state_; }
    const ProjectConfig& Config() const { return cfg_; }
    Lang Language() const { return lang_; }
    void SetLanguage(Lang l) { lang_ = l; }
    D2D1_RECT_F DirEditRect() const { return dirEditRect_; }   // where the host should place a native EDIT
    bool PageSettled() const { return pageAnim_.value > 0.995f; }
    bool previewMode = false;
    bool editFocused = false;

private:
    struct Zone { D2D1_RECT_F r{}; int id = 0; bool enabled = true; };
    enum ZoneId { Z_NEXT = 1, Z_BACK, Z_CANCEL, Z_BROWSE, Z_LICENSE, Z_DESKTOP, Z_STARTMENU, Z_LAUNCH, Z_FINISH, Z_STEP0 = 100 };

    void PaintContent(Graphics& g, const D2D1_RECT_F& r);
    void PaintNav(Graphics& g, const D2D1_RECT_F& r);
    void PaintBgEffect(Graphics& g, const D2D1_RECT_F& r);
    void PaintProgressBar(Graphics& g, const D2D1_RECT_F& r, float v);
    void Button(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool primary, bool enabled);
    void Check(Graphics& g, int id, const D2D1_RECT_F& r, const std::wstring& label, bool on, bool toggleStyle);
    void PaintStepList(Graphics& g, const D2D1_RECT_F& r, bool vertical);
    void PaintLogoMark(Graphics& g, const D2D1_RECT_F& r);
    float Hover(int id) { auto it = hover_.find(id); return it == hover_.end() ? 0.f : it->second.value; }
    std::wstring NextLabel() const;

    ProjectConfig cfg_;
    Palette pal_;
    Lang lang_ = Lang::Tr;
    WizardState state_;
    Image logo_, bg_;
    std::vector<Zone> zones_;
    std::map<int, Anim> hover_;
    std::map<int, Anim> toggle_;
    int hot_ = 0, pressed_ = 0;
    Anim pageAnim_;
    int pageDir_ = 1;
    float effectTime_ = 0.f;
    float licenseScroll_ = 0, licenseMax_ = 0;
    D2D1_RECT_F licenseRect_{}, dirEditRect_{};
    D2D1_RECT_F bounds_{};
};

struct InstallerLaunchArgs {
    std::wstring overrideDir;
    bool autoInstall = false;
    int desktop = -1;       // -1 = keep config default, 0 = false, 1 = true
    int startMenu = -1;
    int launchAfter = -1;
};

class InstallerWindow : public FramelessWindow {
public:
    explicit InstallerWindow(std::unique_ptr<LoadedSetup> setup);
    ~InstallerWindow() override;
    bool Init(const InstallerLaunchArgs& launch = {});

protected:
    void OnPaint(Graphics& g, float w, float h) override;
    void OnAfterPaint() override { SyncEdit(); }
    bool OnAnimate(float dt) override;
    void OnMouseMove(float x, float y) override;
    void OnMouseLeave() override;
    void OnCaptureLost() override;
    void OnMouseDown(float x, float y) override;
    void OnMouseUp(float x, float y) override;
    void OnMouseWheel(float x, float y, float d) override;
    bool OnCloseRequest() override;
    bool IsCaptionArea(float x, float y) override;
    bool IsHandCursor(float x, float y) const override { return view_.IsInteractive(x, y); }
    void OnDpiChanged(float scale) override;
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;

private:
    void HandleAction(WizardAction a);
    void StartInstall();
    void SyncEdit();
    void RefreshFreeSpace();

    std::unique_ptr<LoadedSetup> setup_;
    Lang lang_ = Lang::Tr;
    WizardView view_;
    HWND edit_ = nullptr;
    HFONT editFont_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    RECT lastEditPx_{};
    bool lastEditVis_ = false;
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    bool closingPrompt_ = false;
    InstallProgress prog_;
    InstallLog log_;
    LARGE_INTEGER startTick_{};
};

}} // namespace obk::ui
