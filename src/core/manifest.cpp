#include "manifest.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

namespace obk {

// ================================================================== JSON
Json& Json::operator[](const std::string& key) {
    if (type_ != Type::Object) { *this = Object(); }
    for (auto& kv : obj_) if (kv.first == key) return kv.second;
    obj_.emplace_back(key, Json());
    return obj_.back().second;
}

const Json& Json::Get(const std::string& key) const {
    if (type_ == Type::Object)
        for (auto& kv : obj_) if (kv.first == key) return kv.second;
    return Null();
}

bool Json::Has(const std::string& key) const {
    if (type_ != Type::Object) return false;
    for (auto& kv : obj_) if (kv.first == key) return true;
    return false;
}

static void EscapeString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out.push_back((char)c);  // UTF-8 passes through untouched
        }
    }
    out.push_back('"');
}

void Json::DumpTo(std::string& out, bool pretty, int indent) const {
    auto nl = [&](int ind) { if (pretty) { out.push_back('\n'); out.append((size_t)ind * 2, ' '); } };
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += b_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(n_)) { out += "0"; break; }
            char b[64];
            if (std::fabs(n_) < 9007199254740992.0 && n_ == std::floor(n_)) snprintf(b, sizeof b, "%lld", (long long)n_);
            else snprintf(b, sizeof b, "%.9g", n_);
            out += b; break;
        }
        case Type::String: EscapeString(s_, out); break;
        case Type::Array:
            out.push_back('[');
            for (size_t i = 0; i < arr_.size(); ++i) {
                if (i) out.push_back(',');
                nl(indent + 1);
                arr_[i].DumpTo(out, pretty, indent + 1);
            }
            if (!arr_.empty()) nl(indent);
            out.push_back(']');
            break;
        case Type::Object:
            out.push_back('{');
            for (size_t i = 0; i < obj_.size(); ++i) {
                if (i) out.push_back(',');
                nl(indent + 1);
                EscapeString(obj_[i].first, out);
                out += pretty ? ": " : ":";
                obj_[i].second.DumpTo(out, pretty, indent + 1);
            }
            if (!obj_.empty()) nl(indent);
            out.push_back('}');
            break;
    }
}

std::string Json::Dump(bool pretty) const {
    std::string s;
    DumpTo(s, pretty, 0);
    return s;
}

namespace {
struct Parser {
    const char* p = nullptr;
    const char* end = nullptr;
    std::string err;
    int depth = 0;

    void Ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }
    bool Fail(const char* m) { if (err.empty()) err = m; return false; }

    static void AppendUtf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) o.push_back((char)cp);
        else if (cp < 0x800) { o.push_back((char)(0xC0 | (cp >> 6))); o.push_back((char)(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) { o.push_back((char)(0xE0 | (cp >> 12))); o.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); o.push_back((char)(0x80 | (cp & 0x3F))); }
        else { o.push_back((char)(0xF0 | (cp >> 18))); o.push_back((char)(0x80 | ((cp >> 12) & 0x3F))); o.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); o.push_back((char)(0x80 | (cp & 0x3F))); }
    }
    bool Hex4(uint32_t& v) {
        if (end - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p++; v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool Str(std::string& o) {
        if (p >= end || *p != '"') return Fail("expected string");
        ++p;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c == '\\') {
                if (p >= end) return Fail("bad escape");
                char e = *p++;
                switch (e) {
                    case '"': o.push_back('"'); break;
                    case '\\': o.push_back('\\'); break;
                    case '/': o.push_back('/'); break;
                    case 'b': o.push_back('\b'); break;
                    case 'f': o.push_back('\f'); break;
                    case 'n': o.push_back('\n'); break;
                    case 'r': o.push_back('\r'); break;
                    case 't': o.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp;
                        if (!Hex4(cp)) return Fail("bad \\u escape");
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (end - p < 6 || p[0] != '\\' || p[1] != 'u') return Fail("unpaired surrogate");
                            p += 2; uint32_t lo;
                            if (!Hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return Fail("bad surrogate");
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            return Fail("unpaired surrogate");
                        }
                        AppendUtf8(o, cp);
                        break;
                    }
                    default: return Fail("bad escape");
                }
            } else {
                o.push_back(c);
            }
        }
        if (p >= end) return Fail("unterminated string");
        ++p;
        return true;
    }
    bool Value(Json& out) {
        if (++depth > 256) return Fail("nesting too deep");
        Ws();
        if (p >= end) return Fail("unexpected end");
        bool ok = true;
        if (*p == '{') {
            ++p; out = Json::Object(); Ws();
            if (p < end && *p == '}') { ++p; }
            else for (;;) {
                Ws(); std::string k;
                if (!Str(k)) { ok = false; break; }
                Ws();
                if (p >= end || *p != ':') { ok = Fail("expected ':'"); break; }
                ++p;
                Json v;
                if (!Value(v)) { ok = false; break; }
                out[k] = v;
                Ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; break; }
                ok = Fail("expected ',' or '}'"); break;
            }
        } else if (*p == '[') {
            ++p; out = Json::Array(); Ws();
            if (p < end && *p == ']') { ++p; }
            else for (;;) {
                Json v;
                if (!Value(v)) { ok = false; break; }
                out.Push(v);
                Ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; break; }
                ok = Fail("expected ',' or ']'"); break;
            }
        } else if (*p == '"') {
            std::string s;
            ok = Str(s);
            out = Json(s);
        } else if (end - p >= 4 && !strncmp(p, "true", 4)) { p += 4; out = Json(true); }
        else if (end - p >= 5 && !strncmp(p, "false", 5)) { p += 5; out = Json(false); }
        else if (end - p >= 4 && !strncmp(p, "null", 4)) { p += 4; out = Json(); }
        else if (*p == '-' || (*p >= '0' && *p <= '9')) {
            std::string num;
            while (p < end && (*p == '+' || *p == '-' || *p == '.' || *p == 'e' || *p == 'E' || (*p >= '0' && *p <= '9')))
                num.push_back(*p++);
            char* e = nullptr;
            double d = strtod(num.c_str(), &e);
            if (!e || *e || e == num.c_str() || !std::isfinite(d)) ok = Fail("bad number");
            out = Json(d);
        } else {
            ok = Fail("unexpected character");
        }
        --depth;
        return ok;
    }
};
} // namespace

bool Json::Parse(const std::string& text, Json& out, std::string* error) {
    Parser ps{text.data(), text.data() + text.size()};
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p += 3;
    bool ok = ps.Value(out);
    if (ok) { ps.Ws(); if (ps.p != ps.end) ok = ps.Fail("trailing data"); }
    if (!ok && error) *error = ps.err;
    return ok;
}

// ================================================================== project model
std::string ColorToHex(uint32_t rgb) {
    char b[16];
    snprintf(b, sizeof b, "#%06X", rgb & 0xFFFFFF);
    return b;
}

bool HexToColor(const std::string& hex, uint32_t& out) {
    std::string h = hex;
    if (!h.empty() && h[0] == '#') h.erase(0, 1);
    if (h.size() == 3) h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
    if (h.size() != 6) return false;
    uint32_t v = 0;
    for (char c : h) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

static const char* LayoutName(LayoutKind k) {
    switch (k) { case LayoutKind::HeroBanner: return "hero-banner"; case LayoutKind::MinimalCard: return "minimal-card"; default: return "split-sidebar"; }
}
static LayoutKind LayoutFrom(const std::string& s) {
    if (s == "hero-banner") return LayoutKind::HeroBanner;
    if (s == "minimal-card") return LayoutKind::MinimalCard;
    return LayoutKind::SplitSidebar;
}
static const char* ProgressName(ProgressStyle k) {
    switch (k) { case ProgressStyle::Line: return "line"; case ProgressStyle::Segmented: return "segmented"; default: return "glow"; }
}
static ProgressStyle ProgressFrom(const std::string& s) {
    if (s == "line") return ProgressStyle::Line;
    if (s == "segmented") return ProgressStyle::Segmented;
    return ProgressStyle::Glow;
}
static const char* BgEffectName(BgEffect k) {
    switch (k) {
        case BgEffect::None: return "none";
        case BgEffect::DotGrid: return "dot-grid";
        case BgEffect::Aurora: return "aurora";
        case BgEffect::GeometricMesh: return "mesh";
        default: return "ambient-glow";
    }
}
static BgEffect BgEffectFrom(const std::string& s) {
    if (s == "none") return BgEffect::None;
    if (s == "dot-grid") return BgEffect::DotGrid;
    if (s == "aurora") return BgEffect::Aurora;
    if (s == "mesh") return BgEffect::GeometricMesh;
    return BgEffect::AmbientGlow;
}

static Json AssetJson(const AssetRef& a) {
    Json j = Json::Object();
    j["offset"] = Json(a.offset);
    j["size"] = Json(a.size);
    return j;
}
static AssetRef AssetFrom(const Json& j) { return AssetRef{j.Get("offset").AsU64(), j.Get("size").AsU64()}; }

Json ProjectToJson(const ProjectConfig& p, bool studio) {
    Json j = Json::Object();
    j["format"] = "obelisk";
    j["formatVersion"] = 1;

    Json& app = j["app"];
    app["name"] = p.appName;
    app["version"] = p.version;
    app["publisher"] = p.publisher;
    app["installDir"] = p.installDir;
    app["mainExe"] = p.mainExe;
    app["licenseText"] = p.licenseText;
    app["language"] = p.language;

    Json& th = j["theme"];
    th["preset"] = p.theme.preset;
    th["layout"] = LayoutName(p.theme.layout);
    th["progressStyle"] = ProgressName(p.theme.progress);
    th["bgEffect"] = BgEffectName(p.theme.bgEffect);
    th["bgEffectIntensity"] = Json((double)p.theme.bgEffectIntensity);
    th["cornerRadius"] = Json((double)p.theme.cornerRadius);
    th["backgroundDim"] = Json((double)p.theme.backgroundDim);
    Json& c = th["colors"];
    c["background"] = ColorToHex(p.theme.colors.background);
    c["surface"] = ColorToHex(p.theme.colors.surface);
    c["surface2"] = ColorToHex(p.theme.colors.surface2);
    c["accent"] = ColorToHex(p.theme.colors.accent);
    c["text"] = ColorToHex(p.theme.colors.text);
    c["text2"] = ColorToHex(p.theme.colors.text2);
    c["border"] = ColorToHex(p.theme.colors.border);
    c["borderOpacity"] = Json((double)p.theme.colors.borderOpacity);

    Json& st = j["steps"];
    st["welcome"] = p.steps.welcome;
    st["license"] = p.steps.license;
    st["directory"] = p.steps.directory;
    st["components"] = p.steps.components;
    st["progress"] = p.steps.progress;
    st["finish"] = p.steps.finish;

    Json& op = j["options"];
    op["desktopShortcut"] = p.options.desktopShortcut;
    op["startMenuShortcut"] = p.options.startMenuShortcut;
    op["launchAfterInstall"] = p.options.launchAfterInstall;
    op["registerUninstall"] = p.options.registerUninstall;
    op["requireAdmin"] = p.options.requireAdmin;

    if (studio) {
        Json& s = j["studio"];
        Json arr = Json::Array();
        for (auto& src : p.sources) arr.Push(Json(src));
        s["sources"] = arr;
        s["iconPath"] = p.iconPath;
        s["logoPath"] = p.logoPath;
        s["backgroundPath"] = p.backgroundPath;
        s["outputPath"] = p.outputPath;
    } else {
        Json& s = j["setup"];
        s["logo"] = AssetJson(p.logoAsset);
        s["background"] = AssetJson(p.backgroundAsset);
        s["totalInstallSize"] = Json(p.totalInstallSize);
        s["fileCount"] = Json((uint64_t)p.fileCount);
        s["uninstallerMode"] = p.uninstallerMode;
    }
    return j;
}

ProjectConfig ProjectFromJson(const Json& j) {
    ProjectConfig p;
    const Json& app = j.Get("app");
    p.appName = app.Get("name").AsWString(p.appName);
    p.version = app.Get("version").AsWString(p.version);
    p.publisher = app.Get("publisher").AsWString(p.publisher);
    p.installDir = app.Get("installDir").AsWString(p.installDir);
    p.mainExe = app.Get("mainExe").AsWString(p.mainExe);
    p.licenseText = app.Get("licenseText").AsWString(p.licenseText);
    p.language = app.Get("language").AsWString(p.language);

    const Json& th = j.Get("theme");
    p.theme.preset = th.Get("preset").AsWString(p.theme.preset);
    p.theme.layout = LayoutFrom(th.Get("layout").AsString());
    p.theme.progress = ProgressFrom(th.Get("progressStyle").AsString());
    p.theme.bgEffect = BgEffectFrom(th.Get("bgEffect").AsString("ambient-glow"));
    auto clampF = [](float v, float lo, float hi, float def) {
        if (!std::isfinite(v)) return def;
        return v < lo ? lo : (v > hi ? hi : v);
    };
    p.theme.bgEffectIntensity = clampF((float)th.Get("bgEffectIntensity").AsNumber(p.theme.bgEffectIntensity), 0.f, 1.f, p.theme.bgEffectIntensity);
    p.theme.cornerRadius = clampF((float)th.Get("cornerRadius").AsNumber(p.theme.cornerRadius), 0.f, 20.f, p.theme.cornerRadius);
    p.theme.backgroundDim = clampF((float)th.Get("backgroundDim").AsNumber(p.theme.backgroundDim), 0.f, 1.f, p.theme.backgroundDim);
    const Json& c = th.Get("colors");
    auto col = [&](const char* k, uint32_t& dst) { HexToColor(c.Get(k).AsString(ColorToHex(dst)), dst); };
    col("background", p.theme.colors.background);
    col("surface", p.theme.colors.surface);
    col("surface2", p.theme.colors.surface2);
    col("accent", p.theme.colors.accent);
    col("text", p.theme.colors.text);
    col("text2", p.theme.colors.text2);
    col("border", p.theme.colors.border);
    p.theme.colors.borderOpacity = clampF((float)c.Get("borderOpacity").AsNumber(p.theme.colors.borderOpacity), 0.f, 1.f, p.theme.colors.borderOpacity);

    const Json& st = j.Get("steps");
    p.steps.welcome = st.Get("welcome").AsBool(p.steps.welcome);
    p.steps.license = st.Get("license").AsBool(p.steps.license);
    p.steps.directory = st.Get("directory").AsBool(p.steps.directory);
    p.steps.components = st.Get("components").AsBool(p.steps.components);
    p.steps.progress = st.Get("progress").AsBool(p.steps.progress);
    p.steps.finish = st.Get("finish").AsBool(p.steps.finish);

    const Json& op = j.Get("options");
    p.options.desktopShortcut = op.Get("desktopShortcut").AsBool(p.options.desktopShortcut);
    p.options.startMenuShortcut = op.Get("startMenuShortcut").AsBool(p.options.startMenuShortcut);
    p.options.launchAfterInstall = op.Get("launchAfterInstall").AsBool(p.options.launchAfterInstall);
    p.options.registerUninstall = op.Get("registerUninstall").AsBool(p.options.registerUninstall);
    p.options.requireAdmin = op.Get("requireAdmin").AsBool(p.options.requireAdmin);

    const Json& s = j.Get("studio");
    if (s.IsObject()) {
        const Json& arr = s.Get("sources");
        for (size_t i = 0; i < arr.Size(); ++i) p.sources.push_back(arr.At(i).AsWString());
        p.iconPath = s.Get("iconPath").AsWString();
        p.logoPath = s.Get("logoPath").AsWString();
        p.backgroundPath = s.Get("backgroundPath").AsWString();
        p.outputPath = s.Get("outputPath").AsWString();
    }
    const Json& su = j.Get("setup");
    if (su.IsObject()) {
        p.logoAsset = AssetFrom(su.Get("logo"));
        p.backgroundAsset = AssetFrom(su.Get("background"));
        p.totalInstallSize = su.Get("totalInstallSize").AsU64();
        p.fileCount = (uint32_t)su.Get("fileCount").AsU64();
        p.uninstallerMode = su.Get("uninstallerMode").AsBool(false);
    }
    return p;
}

bool SaveProjectFile(const std::wstring& path, const ProjectConfig& p) {
    std::string s = ProjectToJson(p, true).Dump(true);
    return WriteWholeFile(path, s.data(), s.size());
}

bool LoadProjectFile(const std::wstring& path, ProjectConfig& p, std::wstring& error) {
    std::vector<uint8_t> buf;
    if (!ReadWholeFile(path, buf)) { error = L"Dosya okunamadı."; return false; }
    Json j; std::string e;
    if (!Json::Parse(std::string(buf.begin(), buf.end()), j, &e)) { error = L"JSON hatası: " + FromUtf8(e); return false; }
    if (j.Get("format").AsString() != "obelisk") { error = L"Bu bir .obelisk proje dosyası değil."; return false; }
    p = ProjectFromJson(j);
    return true;
}

// ================================================================== presets
const std::vector<ThemePreset>& ThemePresets() {
    static const std::vector<ThemePreset> presets = {
        {L"Noir Atelier",     {0x0B0C0F, 0x13151A, 0x1A1D24, 0xD4B475, 0xF0EEE9, 0x8D929E, 0xC8A96A, 0.22f}, 10.f, ProgressStyle::Glow},
        {L"Frost Glass",      {0xEEF1F5, 0xFFFFFF, 0xE3E7ED, 0x6E7B90, 0x1B1F27, 0x6B7280, 0x9AA3B2, 0.45f}, 14.f, ProgressStyle::Line},
        {L"Obsidian Crimson", {0x111113, 0x1A1A1E, 0x232328, 0xC8323C, 0xF2EFEF, 0x9A9AA3, 0xC8323C, 0.28f}, 8.f, ProgressStyle::Glow},
        {L"Emerald Vault",    {0x061C17, 0x0B2A22, 0x11362C, 0xE9DFC4, 0xF3EEDF, 0x9DB5AA, 0xE9DFC4, 0.20f}, 12.f, ProgressStyle::Segmented},
        {L"Brutalist Mono",   {0x000000, 0x0A0A0A, 0x161616, 0xFFFFFF, 0xFFFFFF, 0x9A9A9A, 0xFFFFFF, 0.90f}, 0.f, ProgressStyle::Segmented},
    };
    return presets;
}

bool ApplyPreset(ThemeConfig& t, const std::wstring& name) {
    for (auto& pr : ThemePresets()) {
        if (name == pr.name) {
            t.preset = pr.name;
            t.colors = pr.colors;
            t.cornerRadius = pr.radius;
            t.progress = pr.progress;
            return true;
        }
    }
    return false;
}

} // namespace obk
