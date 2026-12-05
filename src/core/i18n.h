// OBELISK — bilingual TR / EN localization and persisted Studio settings (language + UI scale).
#pragma once
#include "common.h"
#include "manifest.h"
#include <cmath>

namespace obk {

enum class Lang { Tr, En };

inline Lang DetectSystemLang() {
    LANGID id = GetUserDefaultUILanguage();
    return PRIMARYLANGID(id) == LANG_TURKISH ? Lang::Tr : Lang::En;
}

inline Lang ResolveLang(const std::wstring& code) {
    if (_wcsicmp(code.c_str(), L"tr") == 0) return Lang::Tr;
    if (_wcsicmp(code.c_str(), L"en") == 0) return Lang::En;
    return DetectSystemLang();
}

inline const wchar_t* T(Lang l, const wchar_t* tr, const wchar_t* en) {
    return l == Lang::Tr ? tr : en;
}

inline std::wstring StudioSettingsPath() {
    return PathJoin(ExpandEnv(L"%LOCALAPPDATA%\\OBELISK"), L"settings.json");
}

struct StudioSettings {
    std::wstring language = L"auto";   // "auto", "tr", "en"
    float uiScale = 1.0f;              // 0.80 .. 1.30
    bool tutorialSeen = false;
};

inline float ClampUiScale(float s) {
    if (!std::isfinite(s)) return 1.0f;
    if (s < 0.80f) return 0.80f;
    if (s > 1.30f) return 1.30f;
    return s;
}

inline StudioSettings LoadStudioSettings() {
    StudioSettings st;
    std::vector<uint8_t> buf;
    if (!ReadWholeFile(StudioSettingsPath(), buf)) return st;
    Json j;
    if (!Json::Parse(std::string(buf.begin(), buf.end()), j)) return st;
    std::wstring pref = j.Get("language").AsWString(L"auto");
    if (_wcsicmp(pref.c_str(), L"tr") == 0) st.language = L"tr";
    else if (_wcsicmp(pref.c_str(), L"en") == 0) st.language = L"en";
    else st.language = L"auto";
    st.uiScale = ClampUiScale((float)j.Get("uiScale").AsNumber(1.0));
    st.tutorialSeen = j.Get("tutorialSeen").AsBool(false);
    return st;
}

inline void SaveStudioSettings(const StudioSettings& st) {
    std::wstring p = StudioSettingsPath();
    CreateDirectoryTree(PathParent(p));
    Json j = Json::Object();
    j["language"] = st.language;
    j["uiScale"] = Json((double)ClampUiScale(st.uiScale));
    j["tutorialSeen"] = st.tutorialSeen;
    std::string s = j.Dump(true);
    WriteWholeFile(p, s.data(), s.size());
}

inline std::wstring DefaultLicenseText(Lang l) {
    if (l == Lang::Tr) {
        return L"OBELISK ÖRNEK LİSANS SÖZLEŞMESİ\n\n"
               L"1. Bu yazılım \"olduğu gibi\" sunulmaktadır.\n"
               L"2. Yazılımı kişisel ve ticari projelerinizde kullanabilirsiniz.\n"
               L"3. Yazılımın kaynak kodu veya ikili dosyaları izinsiz yeniden dağıtılamaz.\n"
               L"4. Yayıncı, yazılımın kullanımından doğabilecek zararlardan sorumlu tutulamaz.\n\n"
               L"Kurulumu sürdürerek bu koşulları kabul etmiş sayılırsınız.";
    }
    return L"OBELISK SAMPLE LICENSE AGREEMENT\n\n"
           L"1. This software is provided \"as is\", without warranty of any kind.\n"
           L"2. You may use this software for personal and commercial projects.\n"
           L"3. Redistribution of source or binary files without permission is prohibited.\n"
           L"4. The publisher shall not be liable for any damages arising from use.\n\n"
           L"By continuing installation, you agree to these terms.";
}

} // namespace obk
