#include "selftest.h"
#include "install_engine.h"
#include "i18n.h"
#include <wincodec.h>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <limits>

namespace obk {

namespace {

struct Reporter {
    std::wstring text;
    int passed = 0, failed = 0;
    HANDLE out = INVALID_HANDLE_VALUE;

    void Emit(const std::wstring& line) {
        text += line + L"\r\n";
        if (out != INVALID_HANDLE_VALUE && out) {
            DWORD w;
            if (GetFileType(out) == FILE_TYPE_CHAR) WriteConsoleW(out, (line + L"\r\n").c_str(), (DWORD)line.size() + 2, &w, nullptr);
            else { std::string u = ToUtf8(line + L"\r\n"); WriteFile(out, u.data(), (DWORD)u.size(), &w, nullptr); }
        }
    }
    void Info(const std::wstring& s) { Emit(L"        " + s); }
    void Section(const std::wstring& s) { Emit(L""); Emit(L"== " + s); }
    bool Check(bool ok, const std::wstring& what) {
        Emit((ok ? L"[PASS]  " : L"[FAIL]  ") + what);
        ok ? ++passed : ++failed;
        return ok;
    }
};

std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t buf[1024];
    va_list ap; va_start(ap, f);
    vswprintf(buf, 1024, f, ap);
    va_end(ap);
    return buf;
}

bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& d) {
    CreateDirectoryTree(PathParent(path));
    return WriteWholeFile(path, d.data(), d.size());
}

void DeleteTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(PathJoin(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            std::wstring p = PathJoin(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) DeleteTree(p);
            else { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

bool FilesEqual(const std::wstring& a, const std::wstring& b) {
    std::vector<uint8_t> x, y;
    return ReadWholeFile(a, x) && ReadWholeFile(b, y) && x == y;
}

// 64x64 PNG logo generated through WIC (exercises the encoder + later the in-RAM IWICStream decoder).
bool GeneratePng(const std::wstring& path) {
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    bool ok = false;
    IWICStream* st = nullptr; IWICBitmapEncoder* enc = nullptr; IWICBitmapFrameEncode* fr = nullptr;
    const UINT W = 64, H = 64;
    std::vector<uint8_t> px(W * H * 4);
    for (UINT y = 0; y < H; ++y)
        for (UINT x = 0; x < W; ++x) {
            uint8_t* p = &px[(y * W + x) * 4];
            bool inside = (x > 24 && x < 40 && y > 8 && y < 58) || (y >= 54 && y < 60 && x > 14 && x < 50);
            p[0] = (uint8_t)(0x75 * inside); p[1] = (uint8_t)(0xB4 * inside); p[2] = (uint8_t)(0xD4 * inside); p[3] = inside ? 255 : 0;
        }
    if (SUCCEEDED(wic->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(W, H))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        if (SUCCEEDED(fr->SetPixelFormat(&fmt)) && SUCCEEDED(fr->WritePixels(H, W * 4, (UINT)px.size(), px.data())) &&
            SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit()))
            ok = true;
    }
    if (fr) fr->Release();
    if (enc) enc->Release();
    if (st) st->Release();
    wic->Release();
    return ok;
}

bool DecodeImageFromMemory(const uint8_t* data, size_t size, UINT& w, UINT& h) {
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    bool ok = false;
    IWICStream* st = nullptr; IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr;
    if (SUCCEEDED(wic->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory(const_cast<BYTE*>(data), (DWORD)size)) &&
        SUCCEEDED(wic->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnLoad, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&w, &h)))
        ok = true;
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (st) st->Release();
    wic->Release();
    return ok;
}

// 32x32 32-bpp icon file.
std::vector<uint8_t> GenerateIco() {
    const int S = 32;
    std::vector<uint8_t> d;
    auto put16 = [&](uint16_t v) { d.push_back(v & 0xFF); d.push_back(v >> 8); };
    auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back((v >> (8 * i)) & 0xFF); };
    uint32_t imgSize = 40 + S * S * 4 + S * 4;
    put16(0); put16(1); put16(1);                                   // ICONDIR
    d.push_back(S); d.push_back(S); d.push_back(0); d.push_back(0);  // ICONDIRENTRY
    put16(1); put16(32); put32(imgSize); put32(6 + 16);
    put32(40); put32(S); put32(S * 2); put16(1); put16(32); put32(0); put32(S * S * 4); put32(0); put32(0); put32(0); put32(0);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            bool on = (x > 12 && x < 20 && y > 2 && y < 28) || (y < 6 && x > 8 && x < 24);
            d.push_back(on ? 0x75 : 0x0F); d.push_back(on ? 0xB4 : 0x0C); d.push_back(on ? 0xD4 : 0x0B); d.push_back(255);
        }
    for (int i = 0; i < S * 4; ++i) d.push_back(0);                 // AND mask
    return d;
}

std::vector<uint8_t> Text(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

} // namespace

int RunSelfTest(const std::wstring& outputDirArg) {
    AttachConsole(ATTACH_PARENT_PROCESS);
    Reporter rep;
    rep.out = GetStdHandle(STD_OUTPUT_HANDLE);
    std::wstring outDir = outputDirArg.empty() ? PathParent(GetSelfPath()) : ResolveInstallDir(outputDirArg);
    CreateDirectoryTree(outDir);
    std::wstring tmp = PathJoin(GetTempDir(), Fmt(L"obelisk_selftest_%lu", GetTickCount()));
    std::wstring src = PathJoin(tmp, L"src");
    rep.Emit(L"OBELISK self-test");
    rep.Info(L"Çalışma dizini: " + tmp);
    rep.Info(L"Çıktı dizini : " + outDir);

    // -------------------------------------------------------------- primitives
    rep.Section(L"1. Primitifler");
    rep.Check(sizeof(ObeliskFooter) == 40, L"ObeliskFooter boyutu = 40 byte");
    rep.Check(Crc32("123456789", 9) == 0xCBF43926u, L"CRC32 test vektörü (CBF43926)");
    rep.Check(Lznt1::Instance().Available(), L"ntdll RtlCompressBuffer / RtlDecompressBuffer bulundu");
    {
        std::string s;
        for (int i = 0; i < 4000; ++i) s += "OBELISK Noir Atelier şampanya altın ";
        std::vector<uint8_t> comp; uint32_t clen = 0; bool zero = false;
        bool ok = Lznt1::Instance().Compress((const uint8_t*)s.data(), (uint32_t)s.size(), comp, clen, zero);
        std::vector<uint8_t> back(s.size());
        ok = ok && Lznt1::Instance().Decompress(comp.data(), clen, back.data(), (uint32_t)back.size()) && memcmp(back.data(), s.data(), s.size()) == 0;
        rep.Check(ok, Fmt(L"LZNT1 gidiş-dönüş (%u -> %u byte)", (unsigned)s.size(), clen));
    }
    {
        ProjectConfig p;
        p.appName = L"Çağrı Ğüşİö \"Test\"\n";
        p.licenseText = L"Satır1\r\nSatır2\t✓";
        ApplyPreset(p.theme, L"Obsidian Crimson");
        p.theme.layout = LayoutKind::HeroBanner;
        p.options.requireAdmin = true;
        p.sources = {L"C:\\a\\b", L"D:\\ç"};
        Json j; std::string err;
        bool ok = Json::Parse(ProjectToJson(p, true).Dump(true), j, &err);
        ProjectConfig q = ProjectFromJson(j);
        ok = ok && q.appName == p.appName && q.licenseText == p.licenseText && q.theme.colors.accent == 0xC8323C &&
             q.theme.layout == LayoutKind::HeroBanner && q.sources == p.sources && q.theme.preset == L"Obsidian Crimson" &&
             q.options.requireAdmin;
        rep.Check(ok, L"JSON manifest serileştirme/ayrıştırma (Unicode + kaçış + requireAdmin)");
        Json bad;
        rep.Check(!Json::Parse("{\"a\": [1, 2,}", bad), L"Bozuk JSON reddediliyor");
        rep.Check(!Json::Parse("\"\\uD800\\u0041\"", bad) && !Json::Parse("\"\\uD800\"", bad) && !Json::Parse("\"\\uDC00\"", bad),
                  L"Geçersiz/eşleşmemiş UTF-16 vekil çifti reddediliyor");
        rep.Check(!Json::Parse("1e999", bad), L"Taşan JSON sayısı (Inf) reddediliyor");
        Json bigNum(1e30);
        rep.Check(bigNum.AsU64(42) == 42 && bigNum.AsInt(7) == 7, L"Aralık dışı sayı dönüşümünde varsayılan değer korunuyor");
        Json nanObj = Json::Object();
        nanObj["v"] = std::numeric_limits<double>::quiet_NaN();
        rep.Check(Json::Parse(nanObj.Dump(false), bad) && bad["v"].AsNumber(-1) == 0.0, L"NaN sayısı geçerli JSON'a (0) dönüştürülüyor");
        uint32_t col = 0;
        bool hexOk = HexToColor("#D4B475", col) && col == 0xD4B475u &&
                     HexToColor("#ABC", col) && col == 0xAABBCCu &&
                     !HexToColor("-12345", col) && !HexToColor(" 0x123", col) && !HexToColor("#12345G", col);
        rep.Check(hexOk, L"HexToColor katı hex doğrulaması");
        float nanF = std::numeric_limits<float>::quiet_NaN();
        rep.Check(ClampUiScale(nanF) == 1.0f && ClampUiScale(0.2f) == 0.80f && ClampUiScale(3.0f) == 1.30f,
                  L"ClampUiScale NaN ve sınır koruması");
        rep.Check(SanitizeName(L"CON") == L"_CON" && SanitizeName(L"  ..App.. ") == L"App",
                  L"SanitizeName rezerve aygıt adları ve kenar boşlukları koruması");
        rep.Check(!IsValidInstallTarget(L"") && !IsValidInstallTarget(L"   ") && !IsValidInstallTarget(L".") &&
                  !IsValidInstallTarget(L"MyApp") && !IsValidInstallTarget(L"C:\\") && !IsValidInstallTarget(L"C:\\MyApp\\..") &&
                  IsValidInstallTarget(L"%LOCALAPPDATA%\\ObeliskApp") && IsValidInstallTarget(L"\\\\srv\\share\\app"),
                  L"IsValidInstallTarget göreli/kök/geçersiz yol koruması");
        rep.Check(DirectoryNeedsElevation(L"%ProgramFiles%\\ObeliskTest") && !DirectoryNeedsElevation(L"%LOCALAPPDATA%\\ObeliskTest"),
                  L"DirectoryNeedsElevation Program Files / LOCALAPPDATA ayrımı");
    }

    // -------------------------------------------------------------- sample package
    rep.Section(L"2. Örnek paket oluşturma");
    std::wstring payload = PathJoin(src, L"Payload");
    std::string readme;
    for (int i = 0; i < 2000; ++i) readme += "OBELISK self-test readme line " + std::to_string(i) + "\r\n";
    std::vector<uint8_t> rnd(3 * 1024 * 1024 + 12345);
    uint32_t x = 0x12345678;
    for (auto& b : rnd) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; b = (uint8_t)x; }
    bool made = WriteBytes(PathJoin(payload, L"readme.txt"), Text(readme)) &&
                WriteBytes(PathJoin(payload, L"bin\\app.exe"), Text("MZ fake main executable for shortcut tests")) &&
                WriteBytes(PathJoin(payload, L"data\\random.bin"), rnd) &&
                WriteBytes(PathJoin(payload, L"data\\zeros.bin"), std::vector<uint8_t>(2621440 + 7, 0)) &&
                WriteBytes(PathJoin(payload, L"empty.txt"), {}) &&
                WriteBytes(PathJoin(payload, L"çalışma_ğüşİÖ.txt"), Text("T\xC3\xBCrk\xC3\xA7" "e i\xC3\xA7" "erik")) &&
                WriteBytes(PathJoin(payload, L"deep\\a\\b\\c\\nested.json"), Text("{\"deep\": true}"));
    rep.Check(made, L"Kaynak klasör ağacı oluşturuldu (metin, rastgele 3 MB, sıfır 2.5 MB, boş, Türkçe ad, iç içe)");
    std::wstring logo = PathJoin(tmp, L"logo.png"), ico = PathJoin(tmp, L"icon.ico");
    rep.Check(GeneratePng(logo), L"WIC ile PNG logo üretildi");
    rep.Check(WriteBytes(ico, GenerateIco()), L".ico dosyası üretildi");

    ProjectConfig cfg;
    cfg.appName = L"ObeliskSelfTestApp";
    cfg.version = L"9.8.7";
    cfg.publisher = L"OBELISK QA";
    cfg.installDir = L"%LOCALAPPDATA%\\ObeliskSelfTestApp";
    cfg.mainExe = L"Payload\\bin\\app.exe";
    cfg.sources = {payload};
    cfg.iconPath = ico;
    cfg.logoPath = logo;
    ApplyPreset(cfg.theme, L"Emerald Vault");
    cfg.theme.layout = LayoutKind::MinimalCard;
    cfg.theme.bgEffect = BgEffect::Aurora;
    cfg.theme.bgEffectIntensity = 0.8f;
    cfg.theme.cornerRadius = 16;
    cfg.language = L"en";
    cfg.options.desktopShortcut = false;     // do not touch the user's desktop
    cfg.options.startMenuShortcut = true;    // removed again by the uninstall test
    cfg.options.registerUninstall = true;

    std::wstring setupExe = PathJoin(outDir, L"test_setup.exe");
    BuildResult br;
    uint64_t lastDone = 0; int callbacks = 0;
    bool built = BuildSetup(cfg, GetSelfPath(), setupExe, br,
        [&](BuildPhase ph, uint64_t d, uint64_t, const std::wstring&) { if (ph == BuildPhase::Archive) { lastDone = d; ++callbacks; } }, nullptr);
    if (!rep.Check(built, L"BuildSetup -> test_setup.exe")) rep.Info(L"Hata: " + br.error);
    rep.Info(Fmt(L"%u dosya, orijinal %ls -> arşiv %ls (oran %.1f%%), setup %ls, %d ilerleme bildirimi",
                 br.fileCount, FormatBytes(br.originalBytes).c_str(), FormatBytes(br.archiveBytes).c_str(), br.ratio * 100,
                 FormatBytes(br.finalSize).c_str(), callbacks));
    rep.Check(lastDone == br.originalBytes && callbacks > 3, L"İlerleme geri bildirimi tutarlı");

    // -------------------------------------------------------------- overlay verification
    rep.Section(L"3. İmza ve bütünlük");
    OverlayInfo oi;
    ReadOverlayInfo(setupExe, oi);
    rep.Check(oi.present && memcmp(oi.footer.magic, "OBLK0001", 8) == 0, L"Footer magic = OBLK0001");
    rep.Check(oi.footer.payloadOffset + oi.footer.archiveSize + oi.footer.assetsSize + oi.footer.manifestSize + 40 == oi.fileSize,
              L"Bölümler dosyayı birebir kaplıyor (stub + arşiv + asset + manifest + footer)");
    OverlayInfo selfInfo;
    ReadOverlayInfo(GetSelfPath(), selfInfo);
    rep.Check(!selfInfo.present, L"OBELISK.exe overlay içermiyor (Studio modu)");
    {
        HMODULE m = LoadLibraryExW(setupExe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        bool hasIcon = m && FindResourceW(m, MAKEINTRESOURCEW(1), RT_GROUP_ICON) != nullptr;
        if (m) FreeLibrary(m);
        rep.Check(hasIcon, L"Özel ikon PE kaynağına yazıldı (RT_GROUP_ICON #1), PE hâlâ yüklenebilir");
    }
    LoadedSetup ls;
    std::wstring err;
    bool loaded = LoadSetup(setupExe, ls, err);
    if (!rep.Check(loaded, L"Manifest + asset RAM'e yüklendi")) rep.Info(err);
    rep.Check(ls.config.appName == cfg.appName && ls.config.version == cfg.version && ls.config.theme.preset == L"Emerald Vault" &&
              ls.config.theme.layout == LayoutKind::MinimalCard && ls.config.theme.bgEffect == BgEffect::Aurora &&
              ls.config.theme.colors.accent == 0xE9DFC4 && ls.config.language == L"en" &&
              ls.config.theme.cornerRadius == 16.f && ls.config.mainExe == cfg.mainExe && ls.config.sources.empty() && ls.config.iconPath.empty(),
              L"Manifest alanları (tema, layout, efekt, dil, renk, köşe, ana exe) eşleşiyor; Studio yolları sızmıyor");
    {
        std::vector<uint8_t> png;
        ReadWholeFile(logo, png);
        const uint8_t* a = ls.AssetData(ls.config.logoAsset);
        UINT w = 0, h = 0;
        bool ok = a && ls.config.logoAsset.size == png.size() && memcmp(a, png.data(), png.size()) == 0 &&
                  DecodeImageFromMemory(a, (size_t)ls.config.logoAsset.size, w, h) && w == 64 && h == 64;
        rep.Check(ok, L"Gömülü logo birebir ve IWICStream ile RAM'den çözülebiliyor (64x64)");
        AssetRef ovf{UINT64_MAX - 8, 16};
        rep.Check(ls.AssetData(ovf) == nullptr, L"AssetData tamsayı taşması koruması");
    }

    // -------------------------------------------------------------- extraction
    rep.Section(L"4. Çıkarma ve CRC32 doğrulama");
    std::vector<ArchiveSource> srcFiles;
    CollectSources(cfg.sources, srcFiles);
    {
        FileHandle f;
        std::vector<ArchiveEntryInfo> entries; uint64_t tot = 0;
        bool ok = OpenSetupArchive(ls, f, err) && ListArchive(f, ls.footer.archiveSize, entries, tot, err);
        rep.Check(ok && entries.size() == srcFiles.size() && tot == br.originalBytes, Fmt(L"Arşiv içeriği listelendi (%u girdi)", (unsigned)entries.size()));
    }
    std::wstring ext = PathJoin(tmp, L"extract");
    {
        FileHandle f;
        bool ok = OpenSetupArchive(ls, f, err) && ExtractArchive(f, ls.footer.archiveSize, ext, nullptr, nullptr, nullptr, err);
        if (!rep.Check(ok, L"Geçici dizine çıkarıldı")) rep.Info(err);
    }
    int matched = 0;
    for (auto& s : srcFiles) {
        std::wstring outPath = PathJoin(ext, s.relativePath);
        uint32_t c1 = 0, c2 = 1;
        if (Crc32File(s.absolutePath, c1) && Crc32File(outPath, c2) && c1 == c2 && FilesEqual(s.absolutePath, outPath)) ++matched;
        else rep.Info(L"Eşleşmeyen: " + s.relativePath);
    }
    rep.Check(matched == (int)srcFiles.size() && matched > 0, Fmt(L"Tüm dosyalar CRC32 + bayt bayt eşleşiyor (%d/%d)", matched, (int)srcFiles.size()));
    {
        std::wstring corrupt = PathJoin(tmp, L"corrupt_setup.exe");
        CopyFileW(setupExe.c_str(), corrupt.c_str(), FALSE);
        {
            FileHandle f = FileHandle::OpenAppend(corrupt);
            uint64_t pos = oi.footer.payloadOffset + oi.footer.archiveSize / 2;
            uint8_t b = 0;
            f.Seek(pos); f.ReadT(b); b ^= 0x5A; f.Seek(pos); f.WriteT(b);
        }
        LoadedSetup cs; FileHandle f; std::wstring e2;
        bool extracted = LoadSetup(corrupt, cs, e2) && OpenSetupArchive(cs, f, e2) &&
                         ExtractArchive(f, cs.footer.archiveSize, PathJoin(tmp, L"corrupt_out"), nullptr, nullptr, nullptr, e2);
        rep.Check(!extracted, L"Bozulmuş arşiv tespit edildi: " + e2);
    }

    // -------------------------------------------------------------- end-to-end install / uninstall
    rep.Section(L"5. Uçtan uca sessiz kurulum ve kaldırma (gerçek test_setup.exe süreci)");
    std::wstring inst = PathJoin(tmp, L"install\\ObeliskSelfTestApp");
    RemoveUninstallRegistration(cfg.appName);
    DWORD code = 99;
    bool ran = RunProcess(setupExe, L"--silent --dir=\"" + inst + L"\"", true, &code, 120000);
    rep.Check(ran && code == 0, Fmt(L"test_setup.exe --silent çıkış kodu %lu", code));
    int instMatched = 0;
    for (auto& s : srcFiles) if (FilesEqual(s.absolutePath, PathJoin(inst, s.relativePath))) ++instMatched;
    rep.Check(instMatched == (int)srcFiles.size(), Fmt(L"Kurulan dosyalar kaynakla eşleşiyor (%d/%d)", instMatched, (int)srcFiles.size()));
    std::wstring lnk = PathJoin(PathJoin(GetStartMenuProgramsDir(), cfg.appName), cfg.appName + L".lnk");
    rep.Check(FileExists(PathJoin(inst, L"uninstall.exe")) && FileExists(InstallLogPath(inst)), L"uninstall.exe + kaldırma günlüğü yazıldı");
    rep.Check(UninstallRegistrationExists(cfg.appName), L"HKCU ...\\Uninstall\\ObeliskSelfTestApp kaydı oluşturuldu");
    rep.Check(FileExists(lnk), L"Başlat menüsü kısayolu (.lnk) oluşturuldu");
    {
        OverlayInfo ui;
        ReadOverlayInfo(PathJoin(inst, L"uninstall.exe"), ui);
        rep.Check(ui.present && ui.footer.archiveSize == 0 && ui.footer.assetsSize == 0,
                  Fmt(L"uninstall.exe kompakt (arşivsiz/görselsiz, %ls)", FormatBytes(ui.fileSize).c_str()));
    }

    code = 99;
    ran = RunProcess(PathJoin(inst, L"uninstall.exe"), L"--uninstall --silent", true, &code, 60000);
    rep.Check(ran && code == 0, Fmt(L"uninstall.exe --uninstall --silent çıkış kodu %lu", code));
    bool gone = false;
    for (int i = 0; i < 100 && !gone; ++i) {
        gone = !DirExists(inst) && !UninstallRegistrationExists(cfg.appName) && !FileExists(lnk);
        if (!gone) Sleep(200);
    }
    rep.Check(gone, L"Kaldırma: dosyalar, klasör, kısayol ve kayıt defteri girdisi temizlendi");
    {
        InstallOptions badOpt;
        badOpt.targetDir = L"C:\\";
        InstallLog badLog;
        std::wstring badErr;
        bool okRoot = RunInstall(ls, badOpt, nullptr, nullptr, badLog, badErr);
        rep.Check(!okRoot && !badErr.empty(), L"Kök sürücüye (C:\\) kurulum güvenlik koruması ile engellendi");

        // Verify PerformUninstall rejects '..' path traversal entries inside tampered logs.
        std::wstring victim = PathJoin(tmp, L"victim_keep.txt");
        WriteBytes(victim, Text("keep"));
        InstallLog trav;
        trav.installDir = PathJoin(tmp, L"appdir");
        CreateDirectoryTree(trav.installDir);
        trav.files.push_back(PathJoin(trav.installDir, L"..\\victim_keep.txt"));
        std::wstring uerr;
        PerformUninstall(trav, L"", nullptr, uerr);
        rep.Check(FileExists(victim), L"PerformUninstall '..' dizin atlama (path traversal) girişimini reddetti");

        // End-to-end headless CLI --build test
        std::wstring projFile = PathJoin(tmp, L"cli_test.obelisk");
        std::wstring cliOut = PathJoin(tmp, L"cli_built_setup.exe");
        bool savedProj = SaveProjectFile(projFile, cfg);
        DWORD cliCode = 99;
        bool cliRan = savedProj && RunProcess(GetSelfPath(), L"--build \"" + projFile + L"\" --out \"" + cliOut + L"\"", true, &cliCode, 120000, true);
        LoadedSetup cliLs; std::wstring cliErr;
        bool cliOk = cliRan && cliCode == 0 && LoadSetup(cliOut, cliLs, cliErr) && cliLs.config.appName == cfg.appName;
        rep.Check(cliOk, Fmt(L"Headless CLI --build --out uçtan uca derleme (çıkış kodu %lu)", cliCode));
    }

    // -------------------------------------------------------------- summary
    DeleteTree(tmp);
    rep.Section(L"SONUÇ");
    rep.Emit(Fmt(L"%d başarılı, %d başarısız  ->  %ls", rep.passed, rep.failed, rep.failed ? L"BAŞARISIZ" : L"TÜM TESTLER GEÇTİ"));
    std::string u = "\xEF\xBB\xBF" + ToUtf8(rep.text);
    WriteWholeFile(PathJoin(outDir, L"selftest_report.txt"), u.data(), u.size());
    return rep.failed ? 1 : 0;
}

} // namespace obk
