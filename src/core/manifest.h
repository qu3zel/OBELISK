// OBELISK — dependency-free JSON + project/manifest model.
#pragma once
#include "common.h"
#include <cmath>
#include <map>
#include <memory>

namespace obk {

// ------------------------------------------------------------------ JSON value
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), b_(b) {}
    Json(int v) : type_(Type::Number), n_(v) {}
    Json(double v) : type_(Type::Number), n_(v) {}
    Json(uint64_t v) : type_(Type::Number), n_((double)v) {}
    Json(const char* s) : type_(Type::String), s_(s) {}
    Json(const std::string& s) : type_(Type::String), s_(s) {}
    Json(const std::wstring& s) : type_(Type::String), s_(ToUtf8(s)) {}

    static Json Array() { Json j; j.type_ = Type::Array; return j; }
    static Json Object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsObject() const { return type_ == Type::Object; }
    bool IsArray() const { return type_ == Type::Array; }

    bool AsBool(bool def = false) const { return type_ == Type::Bool ? b_ : def; }
    double AsNumber(double def = 0) const { return (type_ == Type::Number && std::isfinite(n_)) ? n_ : def; }
    int AsInt(int def = 0) const { return (type_ == Type::Number && std::isfinite(n_) && n_ >= -2147483648.0 && n_ <= 2147483647.0) ? (int)n_ : def; }
    uint64_t AsU64(uint64_t def = 0) const { return (type_ == Type::Number && std::isfinite(n_) && n_ >= 0.0 && n_ < 18446744073709551616.0) ? (uint64_t)n_ : def; }
    std::string AsString(const std::string& def = {}) const { return type_ == Type::String ? s_ : def; }
    std::wstring AsWString(const std::wstring& def = {}) const { return type_ == Type::String ? FromUtf8(s_) : def; }

    // Object access (insertion ordered).
    Json& operator[](const std::string& key);
    const Json& Get(const std::string& key) const;
    bool Has(const std::string& key) const;
    const std::vector<std::pair<std::string, Json>>& Items() const { return obj_; }

    // Array access.
    void Push(const Json& v) { if (type_ != Type::Array) { *this = Array(); } arr_.push_back(v); }
    size_t Size() const { return type_ == Type::Array ? arr_.size() : obj_.size(); }
    const Json& At(size_t i) const { return i < arr_.size() ? arr_[i] : Null(); }

    std::string Dump(bool pretty = true) const;
    static bool Parse(const std::string& text, Json& out, std::string* error = nullptr);

    static const Json& Null() { static Json n; return n; }

private:
    void DumpTo(std::string& out, bool pretty, int indent) const;
    Type type_ = Type::Null;
    bool b_ = false;
    double n_ = 0;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json>> obj_;
};

// ------------------------------------------------------------------ project model
struct ThemeColors {
    uint32_t background = 0x0B0C0F;
    uint32_t surface = 0x13151A;
    uint32_t surface2 = 0x1A1D24;
    uint32_t accent = 0xD4B475;
    uint32_t text = 0xF0EEE9;
    uint32_t text2 = 0x8D929E;
    uint32_t border = 0xC8A96A;
    float borderOpacity = 0.22f;
};

enum class LayoutKind { SplitSidebar, HeroBanner, MinimalCard };
enum class ProgressStyle { Line, Glow, Segmented };
enum class BgEffect { None, AmbientGlow, DotGrid, Aurora, GeometricMesh };

struct ThemeConfig {
    std::wstring preset = L"Noir Atelier";
    ThemeColors colors;
    LayoutKind layout = LayoutKind::SplitSidebar;
    ProgressStyle progress = ProgressStyle::Glow;
    BgEffect bgEffect = BgEffect::AmbientGlow;
    float bgEffectIntensity = 0.65f; // 0..1 procedural background effect intensity
    float cornerRadius = 10.0f;      // 0..20 px
    float backgroundDim = 0.55f;     // 0..1 darken/vignette over background image
};

struct StepConfig {
    bool welcome = true;
    bool license = true;
    bool directory = true;
    bool components = true;
    bool progress = true;   // always forced on at install time
    bool finish = true;
};

struct OptionsConfig {
    bool desktopShortcut = true;
    bool startMenuShortcut = true;
    bool launchAfterInstall = true;
    bool registerUninstall = true;
    bool requireAdmin = false;
};

struct AssetRef {           // location inside the setup's assets block
    uint64_t offset = 0;
    uint64_t size = 0;
    bool Present() const { return size > 0; }
};

struct ProjectConfig {
    // General
    std::wstring appName = L"My Application";
    std::wstring version = L"1.0.0";
    std::wstring publisher = L"OBELISK";
    std::wstring installDir = L"%LOCALAPPDATA%\\My Application";
    std::wstring mainExe;             // relative path inside the package (e.g. "MyApp\\MyApp.exe")
    std::wstring licenseText = L"Bu yazılımı kurarak lisans koşullarını kabul etmiş olursunuz.";
    std::wstring language = L"auto";  // "auto" (system UI language), "tr", "en"

    // Studio-only inputs (paths on the designer's machine)
    std::vector<std::wstring> sources;
    std::wstring iconPath;
    std::wstring logoPath;
    std::wstring backgroundPath;
    std::wstring outputPath;

    ThemeConfig theme;
    StepConfig steps;
    OptionsConfig options;

    // Setup-only (filled by the packager)
    AssetRef logoAsset;
    AssetRef backgroundAsset;
    uint64_t totalInstallSize = 0;
    uint32_t fileCount = 0;
    bool uninstallerMode = false;     // stub copy written into the install dir as uninstall.exe
};

std::string ColorToHex(uint32_t rgb);
bool HexToColor(const std::string& hex, uint32_t& out);

Json ProjectToJson(const ProjectConfig& p, bool includeStudioFields);
ProjectConfig ProjectFromJson(const Json& j);

bool SaveProjectFile(const std::wstring& path, const ProjectConfig& p);
bool LoadProjectFile(const std::wstring& path, ProjectConfig& p, std::wstring& error);

// Built-in theme presets.
struct ThemePreset {
    const wchar_t* name = L"";
    ThemeColors colors{};
    float radius = 10.f;
    ProgressStyle progress = ProgressStyle::Glow;
};
const std::vector<ThemePreset>& ThemePresets();
bool ApplyPreset(ThemeConfig& t, const std::wstring& name);

} // namespace obk
