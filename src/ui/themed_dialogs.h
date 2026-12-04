// OBELISK — custom Direct2D frameless themed dialogs (message/confirm & HSV color picker).
// Replaces standard Win32 MessageBoxW and ChooseColorW with theme-matched UI.
#pragma once
#include "d2d_renderer.h"
#include "../core/i18n.h"

namespace obk { namespace ui {

enum class DialogKind { Info, Success, Warning, Error, Question };

// Shows a modal theme-matched message or Yes/No confirmation dialog.
// Returns true on OK / Yes, false on No / Cancel / Close.
bool ShowThemedMessage(HWND owner, const ThemeConfig& theme, Lang lang, DialogKind kind,
                       const std::wstring& title, const std::wstring& message, bool yesNo = false, float uiScale = 1.f);

// Convenience overload using the Noir Atelier Studio palette and saved UI scale.
inline bool ShowStudioMessage(HWND owner, Lang lang, DialogKind kind,
                              const std::wstring& title, const std::wstring& message, bool yesNo = false, float uiScale = 0.f) {
    ThemeConfig studio;
    float sc = uiScale > 0.f ? uiScale : LoadStudioSettings().uiScale;
    return ShowThemedMessage(owner, studio, lang, kind, title, message, yesNo, sc);
}

// Shows a modal Direct2D HSV color picker styled with `theme`.
// Returns true if the user confirmed a new color (written to `outRgb`).
bool ShowThemedColorPicker(HWND owner, const ThemeConfig& theme, Lang lang,
                           const std::wstring& title, uint32_t initialRgb, uint32_t& outRgb, float uiScale = 1.f);

}} // namespace obk::ui
