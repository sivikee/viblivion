// OblivionLauncher64: the original game's launcher, for Linux and macOS, with Play, Install from GOG and Exit.
//
//   OblivionLauncher64 [setup_*.exe]                    the launcher; given an installer (or one dropped on the
//                                                       window), it starts installing it
//   OblivionLauncher64 --install setup_*.exe [--dest DIR] [--force]
//   OblivionLauncher64 --check setup_*.exe             tests the installer's files against their checksums
//   OblivionLauncher64 --parts setup_*.exe             checks the .bin parts are beside it
//   OblivionLauncher64 --render out.bmp                draws the window into a file (CI's smoke test)
//
// It sits beside Oblivion64, and that folder is the game folder. Its art is the original launcher's, read at run time
// from the player's own OblivionLauncher.exe (its 640x480 background and button bitmaps) with LauncherMusic.wav, so
// none of the game's art is in this repository. Before the game is installed there is no such file: the launcher
// opens as a small dialog with Install from GOG and Exit, which, once the installer is picked, unpacks those two
// files first and then becomes the launcher, where the game itself unpacks. "Install from GOG" has no original
// bitmap and is drawn in Uncial Antiqua (toolchain/tools/get_deps.py), embedded at build time.
#include "GogInstall.h"

#include <SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

namespace fs = std::filesystem;

extern "C" const unsigned char kLauncherFont[];
extern "C" const unsigned int kLauncherFontSize;

namespace
{
const int kWidth = 640, kHeight = 480;
// The original launcher's colours (its button bitmaps): text, faded text, parchment.
const SDL_Color kInk = {81, 45, 23, 255}, kFaded = {175, 142, 101, 255}, kParchment = {233, 215, 179, 255};
// OblivionLauncher.exe's bitmap resources: background, and Play and Exit as normal, faded and boxed (selected),
// with where the original drew them: one column at x 302, a row every 40 pixels from Play at y 103 to Exit at 342.
const int kBackground = 257, kPlay[3] = {273, 274, 275}, kExit[3] = {266, 267, 268};
const int kColumnX = 302, kPlayY = 103, kExitY = 342;
// The three entries, in the middle of that column at the original's spacing.
const int kRowY[3] = {182, 222, 262};
// The dialog before the game is installed.
const int kDialogWidth = 460, kDialogHeight = 200;

std::string GameDir()
{
    char* p = SDL_GetBasePath();
    std::string k = p ? p : "./";
    SDL_free(p);
    while (k.size() > 1 && k.back() == '/')
        k.pop_back();
    return k;
}

std::string GameBinary(const std::string& akDir)
{
    std::string k = akDir + "/Oblivion64";
    return access(k.c_str(), X_OK) == 0 ? k : std::string();
}

// --- OblivionLauncher.exe's bitmaps --------------------------------------------------------------------------

uint32_t U32(const std::vector<uint8_t>& d, size_t o) { return o + 4 <= d.size() ? d[o] | d[o + 1] << 8 | d[o + 2] << 16 | (uint32_t)d[o + 3] << 24 : 0; }
uint16_t U16(const std::vector<uint8_t>& d, size_t o) { return o + 2 <= d.size() ? d[o] | d[o + 1] << 8 : 0; }

// RT_BITMAP resources of a PE file, each with a BITMAPFILEHEADER put in front so SDL_LoadBMP reads it.
std::map<int, SDL_Surface*> LoadBitmaps(const std::string& akPath)
{
    std::map<int, SDL_Surface*> kOut;
    FILE* f = fopen(akPath.c_str(), "rb");
    if (!f)
        return kOut;
    std::vector<uint8_t> d;
    uint8_t ac[65536];
    for (size_t n; (n = fread(ac, 1, sizeof(ac), f)) > 0;)
        d.insert(d.end(), ac, ac + n);
    fclose(f);
    if (d.size() < 0x40 || d[0] != 'M' || d[1] != 'Z')
        return kOut;
    uint32_t pe = U32(d, 0x3c);
    if (U32(d, pe) != 0x4550)
        return kOut;
    uint16_t uiSections = U16(d, pe + 6), uiOpt = U16(d, pe + 20);
    size_t opt = pe + 24;
    size_t dirs = opt + (U16(d, opt) == 0x20b ? 112 : 96);
    uint32_t uiResRva = U32(d, dirs + 2 * 8);
    struct Section { uint32_t va, size, raw; };
    std::vector<Section> kSections;
    for (int i = 0; i < uiSections; ++i)
    {
        size_t s = opt + uiOpt + i * 40;
        kSections.push_back({U32(d, s + 12), std::max(U32(d, s + 8), U32(d, s + 16)), U32(d, s + 20)});
    }
    auto Off = [&](uint32_t rva) -> size_t {
        for (const Section& s : kSections)
            if (rva >= s.va && rva < s.va + s.size)
                return rva - s.va + s.raw;
        return 0;
    };
    size_t base = Off(uiResRva);
    if (!base)
        return kOut;
    // Root -> type 2 (RT_BITMAP) -> id -> first language -> data entry.
    auto Entries = [&](size_t dir, auto&& fn) {
        uint16_t n = U16(d, dir + 12) + U16(d, dir + 14);
        for (int i = 0; i < n; ++i)
            fn(U32(d, dir + 16 + i * 8), U32(d, dir + 20 + i * 8));
    };
    Entries(base, [&](uint32_t uiType, uint32_t uiTypeOff) {
        if (uiType != 2 || !(uiTypeOff & 0x80000000))
            return;
        Entries(base + (uiTypeOff & 0x7fffffff), [&](uint32_t uiId, uint32_t uiIdOff) {
            if ((uiId & 0x80000000) || !(uiIdOff & 0x80000000))
                return;
            size_t lang = base + (uiIdOff & 0x7fffffff);
            uint32_t uiData = U32(d, lang + 20);
            if (uiData & 0x80000000)
                return;
            uint32_t uiRva = U32(d, base + uiData), uiSize = U32(d, base + uiData + 4);
            size_t o = Off(uiRva);
            if (!o || o + uiSize > d.size() || uiSize < 40)
                return;
            uint32_t uiHeader = U32(d, o), uiColours = U32(d, o + 32);
            uint16_t uiBpp = U16(d, o + 14);
            if (!uiColours && uiBpp <= 8)
                uiColours = 1u << uiBpp;
            std::vector<uint8_t> kBmp = {'B', 'M'};
            uint32_t uiFile = 14 + uiSize, uiPixels = 14 + uiHeader + uiColours * 4;
            for (uint32_t v : {uiFile, 0u, uiPixels})
                for (int b = 0; b < 4; ++b)
                    kBmp.push_back(v >> (8 * b) & 0xff);
            kBmp.insert(kBmp.end(), d.begin() + o, d.begin() + o + uiSize);
            if (SDL_Surface* s = SDL_LoadBMP_RW(SDL_RWFromConstMem(kBmp.data(), (int)kBmp.size()), 1))
                kOut[(int)uiId] = s;
        });
    });
    return kOut;
}

// --- Text ------------------------------------------------------------------------------------------------------

struct Font
{
    stbtt_fontinfo kInfo;
    bool bOk = false;
    Font() { bOk = stbtt_InitFont(&kInfo, kLauncherFont, stbtt_GetFontOffsetForIndex(kLauncherFont, 0)) != 0; }

    // akText at fPixels high in akColour, as a surface the size of the text (alpha from the glyph coverage).
    SDL_Surface* Render(const std::string& akText, float fPixels, SDL_Color akColour) const
    {
        if (!bOk)
            return nullptr;
        float fScale = stbtt_ScaleForPixelHeight(&kInfo, fPixels);
        int iAscent, iDescent, iGap;
        stbtt_GetFontVMetrics(&kInfo, &iAscent, &iDescent, &iGap);
        int iBase = (int)std::ceil(iAscent * fScale), iHeight = (int)std::ceil((iAscent - iDescent) * fScale) + 2;
        float fWidth = 0;
        for (size_t i = 0; i < akText.size(); ++i)
        {
            int iAdvance, iLsb;
            stbtt_GetCodepointHMetrics(&kInfo, (unsigned char)akText[i], &iAdvance, &iLsb);
            fWidth += iAdvance * fScale;
            if (i + 1 < akText.size())
                fWidth += fScale * stbtt_GetCodepointKernAdvance(&kInfo, (unsigned char)akText[i], (unsigned char)akText[i + 1]);
        }
        int iWidth = (int)std::ceil(fWidth) + 4;
        std::vector<uint8_t> kAlpha((size_t)iWidth * iHeight, 0);
        float x = 1;
        for (size_t i = 0; i < akText.size(); ++i)
        {
            int c = (unsigned char)akText[i], iAdvance, iLsb, x0, y0, x1, y1;
            stbtt_GetCodepointHMetrics(&kInfo, c, &iAdvance, &iLsb);
            stbtt_GetCodepointBitmapBoxSubpixel(&kInfo, c, fScale, fScale, x - std::floor(x), 0, &x0, &y0, &x1, &y1);
            int w = x1 - x0, h = y1 - y0, ox = (int)std::floor(x) + x0, oy = iBase + y0;
            if (w > 0 && h > 0)
            {
                std::vector<uint8_t> kGlyph((size_t)w * h);
                stbtt_MakeCodepointBitmapSubpixel(&kInfo, kGlyph.data(), w, h, w, fScale, fScale, x - std::floor(x), 0, c);
                for (int gy = 0; gy < h; ++gy)
                    for (int gx = 0; gx < w; ++gx)
                    {
                        int px = ox + gx, py = oy + gy;
                        if (px >= 0 && py >= 0 && px < iWidth && py < iHeight)
                        {
                            uint8_t& a = kAlpha[(size_t)py * iWidth + px];
                            a = (uint8_t)std::min(255, a + kGlyph[(size_t)gy * w + gx]);
                        }
                    }
            }
            x += iAdvance * fScale;
            if (i + 1 < akText.size())
                x += fScale * stbtt_GetCodepointKernAdvance(&kInfo, c, (unsigned char)akText[i + 1]);
        }
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, iWidth, iHeight, 32, SDL_PIXELFORMAT_RGBA32);
        if (!s)
            return nullptr;
        for (int y = 0; y < iHeight; ++y)
        {
            uint8_t* row = (uint8_t*)s->pixels + y * s->pitch;
            for (int px = 0; px < iWidth; ++px)
            {
                row[px * 4 + 0] = akColour.r;
                row[px * 4 + 1] = akColour.g;
                row[px * 4 + 2] = akColour.b;
                row[px * 4 + 3] = kAlpha[(size_t)y * iWidth + px];
            }
        }
        return s;
    }
};

// --- Window ----------------------------------------------------------------------------------------------------

struct Texture
{
    SDL_Texture* p = nullptr;
    int w = 0, h = 0;   // in pixels of the texture
    void Reset()
    {
        if (p)
            SDL_DestroyTexture(p);
        p = nullptr;
        w = h = 0;
    }
};

enum class Action { Play, Install, Exit, Cancel };

struct Button
{
    Action eAction;
    std::string kLabel;
    const int* pBitmaps;   // the original's normal, faded and boxed bitmaps, or null to draw kLabel
    SDL_Rect kRect;        // logical 640x480 coordinates
    bool bEnabled = true;
};

class Launcher
{
public:
    explicit Launcher(SDL_Renderer* apRenderer, float afScale) : pRenderer(apRenderer), fScale(afScale) {}
    ~Launcher()
    {
        if (kWorker.joinable())
        {
            kJob.Cancel();
            kWorker.join();
        }
        DropArt();
        for (auto& kv : kText)
            kv.second.Reset();
        if (uiAudio)
            SDL_CloseAudioDevice(uiAudio);
        if (pMusic)
            SDL_FreeWAV(pMusic);
        RemoveTemp();
    }

    std::string kGame = GameDir();
    bool bQuit = false;
    std::string kLaunch;   // Oblivion64 to start once the window is gone

    void Start()
    {
        LoadArt(kGame);
        StartMusic(kGame);
        Layout();
    }

    void StartInstall(const std::string& akInstaller) { BeginInstall(akInstaller); }

    // The dialog until OblivionLauncher.exe's art is in, then the launcher.
    bool Dialog() const { return kArt.count(kBackground) == 0; }
    int Width() const { return Dialog() ? kDialogWidth : kWidth; }
    int Height() const { return Dialog() ? kDialogHeight : kHeight; }

    void Layout()
    {
        kButtons.clear();
        const bool bArt = kArt.count(kBackground) != 0;
        const bool bWorking = eState == State::Working;
        Resize();
        if (Dialog())
        {
            if (bWorking)
                kButtons.push_back({Action::Cancel, "Cancel", nullptr, {150, 142, 160, 40}, !kJob.bCancel});
            else
            {
                kButtons.push_back({Action::Install, "Install from GOG", nullptr, {20, 118, 250, 40}, true});
                kButtons.push_back({Action::Exit, "Exit", nullptr, {290, 118, 150, 40}, true});
            }
        }
        else if (bWorking)
            kButtons.push_back({Action::Cancel, "Cancel", nullptr, {kColumnX, kRowY[2] + 40, 250, 40}, !kJob.bCancel});
        else
        {
            bool bPlayable = gog::IsGameFolder(kGame) && !GameBinary(kGame).empty();
            kButtons.push_back({Action::Play, "Play", bArt ? kPlay : nullptr, {kColumnX, kRowY[0], 250, 40}, bPlayable});
            kButtons.push_back({Action::Install, "Install from GOG", nullptr, {kColumnX, kRowY[1], 250, 40}, true});
            kButtons.push_back({Action::Exit, "Exit", bArt ? kExit : nullptr, {kColumnX, kRowY[2], 250, 40}, true});
        }
        if (iSelected < 0 || iSelected >= (int)kButtons.size() || !kButtons[iSelected].bEnabled)
            iSelected = FirstEnabled(0, 1);
    }

    void Draw()
    {
        SDL_SetRenderDrawColor(pRenderer, kParchment.r, kParchment.g, kParchment.b, 255);
        SDL_RenderClear(pRenderer);
        if (Dialog())
            DrawDialog();
        else
        {
            Blit(Art(kBackground), {0, 0, kWidth, kHeight});
            if (eState == State::Working)
                DrawProgress(427, kRowY[0] - 8, {kColumnX + 15, kRowY[1] + 6, 220, 18});
            else if (!kNote.empty())
                DrawText(kNote, 15, kInk, 427, kRowY[2] + 52, true);
        }
        for (size_t i = 0; i < kButtons.size(); ++i)
            DrawButton(kButtons[i], (int)i == iSelected);
        SDL_RenderPresent(pRenderer);
    }

    void Update()
    {
        for (const std::string& s : kJob.TakeLog())
            printf("%s\n", s.c_str());
        // The worker pulled the art out of the installer; the dialog stays a moment so "Unpacking the launcher" can
        // be read (it takes well under a second).
        if (bArtReady && SDL_GetTicks() - uiInstallStart >= 1200 && bArtReady.exchange(false))
        {
            bUnpackingArt = false;
            LoadArt(kTemp);
            StartMusic(kTemp);
            Layout();
        }
        if (eState == State::Working && bWorkerDone)
        {
            kWorker.join();
            eState = State::Menu;
            bUnpackingArt = false;
            bWorkerDone = false;
            if (kError.empty())
            {
                kNote = GameBinary(kGame).empty() ? "Installed. Put viblivion's files here to play."
                                                  : "Oblivion is installed.";
                if (!kArt.count(kBackground))
                    LoadArt(kGame);
                RemoveTemp();
            }
            else if (kError != "Cancelled")
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Installing failed", kError.c_str(), pWindow);
            else
                kNote = "Cancelled.";
            Layout();
            iSelected = FirstEnabled(0, 1);
        }
    }

    void Event(const SDL_Event& e)
    {
        switch (e.type)
        {
        case SDL_QUIT:
            bQuit = true;
            break;
        case SDL_MOUSEMOTION:
            if (int i = HitButton(e.motion.x, e.motion.y); i >= 0)
                iSelected = i;
            break;
        case SDL_MOUSEBUTTONUP:
            if (e.button.button == SDL_BUTTON_LEFT)
                if (int i = HitButton(e.button.x, e.button.y); i >= 0)
                    Activate(kButtons[i]);
            break;
        case SDL_KEYDOWN:
            switch (e.key.keysym.sym)
            {
            case SDLK_UP: Move(-1); break;
            case SDLK_DOWN:
            case SDLK_TAB: Move(1); break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
            case SDLK_SPACE: ActivateSelected(); break;
            case SDLK_ESCAPE: Back(); break;
            default: break;
            }
            break;
        case SDL_CONTROLLERDEVICEADDED:
            SDL_GameControllerOpen(e.cdevice.which);
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            switch (e.cbutton.button)
            {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: Move(-1); break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: Move(1); break;
            case SDL_CONTROLLER_BUTTON_A: ActivateSelected(); break;
            case SDL_CONTROLLER_BUTTON_B: Back(); break;
            default: break;
            }
            break;
        case SDL_DROPFILE:
            if (e.drop.file)
            {
                if (eState == State::Menu)
                    BeginInstall(e.drop.file);
                SDL_free(e.drop.file);
            }
            break;
        default:
            break;
        }
    }

    // Window drag: anywhere but a button moves the borderless window, as the original's frame does.
    static SDL_HitTestResult HitTest(SDL_Window*, const SDL_Point* p, void* user)
    {
        return static_cast<Launcher*>(user)->HitButton(p->x, p->y) >= 0 ? SDL_HITTEST_NORMAL : SDL_HITTEST_DRAGGABLE;
    }

    SDL_Window* pWindow = nullptr;

private:
    enum class State { Menu, Working };
    SDL_Renderer* pRenderer;
    float fScale;
    std::map<int, Texture> kArt;
    std::map<std::string, Texture> kText;
    std::vector<Button> kButtons;
    int iSelected = 0;
    State eState = State::Menu;
    int iShownWidth = 0, iShownHeight = 0;
    Uint32 uiInstallStart = 0;
    std::string kNote, kError, kTemp;
    gog::Job kJob;
    std::thread kWorker;
    std::atomic<bool> bWorkerDone{false}, bArtReady{false};
    std::atomic<bool> bUnpackingArt{false};   // the dialog's step: OblivionLauncher.exe out of the installer
    SDL_AudioDeviceID uiAudio = 0;
    Uint8* pMusic = nullptr;
    Uint32 uiMusicLen = 0;

    const Texture& Art(int iId) { return kArt[iId]; }

    void DropArt()
    {
        for (auto& kv : kArt)
            kv.second.Reset();
        kArt.clear();
    }

    void LoadArt(const std::string& akDir)
    {
        std::string kExe = gog::Child(akDir, "OblivionLauncher.exe");
        if (kExe.empty())
            return;
        std::map<int, SDL_Surface*> kBitmaps = LoadBitmaps(kExe);
        if (!kBitmaps.count(kBackground))
        {
            for (auto& kv : kBitmaps)
                SDL_FreeSurface(kv.second);
            return;
        }
        DropArt();
        // The button bitmaps carry the parchment from where the original drew them; keep only what differs from the
        // background there, so the lettering sits on the parchment wherever this launcher puts it.
        SDL_Surface* pBack = SDL_ConvertSurfaceFormat(kBitmaps[kBackground], SDL_PIXELFORMAT_RGBA32, 0);
        for (const auto& kSet : {std::make_pair(kPlay, kPlayY), std::make_pair(kExit, kExitY)})
            for (int i = 0; i < 3; ++i)
                if (kBitmaps.count(kSet.first[i]) && pBack)
                {
                    SDL_Surface*& s = kBitmaps[kSet.first[i]];
                    SDL_Surface* m = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_RGBA32, 0);
                    SDL_FreeSurface(s);
                    s = m;
                    if (m)
                        Matte(m, pBack, kColumnX, kSet.second);
                }
        SDL_FreeSurface(pBack);
        for (auto& kv : kBitmaps)
        {
            Texture t;
            t.p = SDL_CreateTextureFromSurface(pRenderer, kv.second);
            if (t.p)
                SDL_SetTextureBlendMode(t.p, kv.first == kBackground ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
            t.w = kv.second->w;
            t.h = kv.second->h;
            SDL_FreeSurface(kv.second);
            if (t.p)
                kArt[kv.first] = t;
        }
    }

    static void Matte(SDL_Surface* s, SDL_Surface* back, int x0, int y0)
    {
        for (int y = 0; y < s->h; ++y)
        {
            uint8_t* p = (uint8_t*)s->pixels + y * s->pitch;
            const uint8_t* b = (const uint8_t*)back->pixels + std::min(back->h - 1, y0 + y) * back->pitch;
            for (int x = 0; x < s->w; ++x)
            {
                const uint8_t* q = b + std::min(back->w - 1, x0 + x) * 4;
                int d = std::max({std::abs(p[x * 4] - q[0]), std::abs(p[x * 4 + 1] - q[1]), std::abs(p[x * 4 + 2] - q[2])});
                p[x * 4 + 3] = (uint8_t)std::min(255, d * 255 / 40);
            }
        }
    }

    void StartMusic(const std::string& akDir)
    {
        if (uiAudio || getenv("VIBLIVION_LAUNCHER_MUTE"))
            return;
        std::string kWav = gog::Child(akDir, "LauncherMusic.wav");
        SDL_AudioSpec kSpec;
        if (kWav.empty() || !SDL_LoadWAV(kWav.c_str(), &kSpec, &pMusic, &uiMusicLen))
            return;
        uiAudio = SDL_OpenAudioDevice(nullptr, 0, &kSpec, nullptr, 0);
        if (!uiAudio)
            return;
        SDL_QueueAudio(uiAudio, pMusic, uiMusicLen);
        SDL_PauseAudioDevice(uiAudio, 0);
    }

public:
    void LoopMusic()
    {
        if (uiAudio && SDL_GetQueuedAudioSize(uiAudio) == 0)
            SDL_QueueAudio(uiAudio, pMusic, uiMusicLen);
    }

private:
    void RemoveTemp()
    {
        if (kTemp.empty())
            return;
        std::error_code ec;
        fs::remove_all(kTemp, ec);
        kTemp.clear();
    }

    void Blit(const Texture& t, SDL_Rect r)
    {
        if (t.p)
            SDL_RenderCopy(pRenderer, t.p, nullptr, &r);
    }

    // Text at fPx logical pixels, rendered at the display's scale; centred on x when abCentre, else from x.
    void DrawText(const std::string& akText, float fPx, SDL_Color c, int x, int y, bool abCentre)
    {
        char acKey[64];
        snprintf(acKey, sizeof(acKey), "|%.1f|%02x%02x%02x", fPx, c.r, c.g, c.b);
        std::string kKey = akText + acKey;
        Texture& t = kText[kKey];
        if (!t.p)
        {
            static const Font s_kFont;
            SDL_Surface* s = s_kFont.Render(akText, fPx * fScale, c);
            if (!s)
                return;
            t.p = SDL_CreateTextureFromSurface(pRenderer, s);
            SDL_SetTextureBlendMode(t.p, SDL_BLENDMODE_BLEND);
            t.w = s->w;
            t.h = s->h;
            SDL_FreeSurface(s);
        }
        int w = (int)std::lround(t.w / fScale), h = (int)std::lround(t.h / fScale);
        Blit(t, {abCentre ? x - w / 2 : x, y, w, h});
    }

    void Fill(SDL_Rect r, SDL_Color c)
    {
        SDL_SetRenderDrawColor(pRenderer, c.r, c.g, c.b, c.a);
        SDL_RenderFillRect(pRenderer, &r);
    }

    // Before the game (and its OblivionLauncher.exe) is in: parchment with a thin dark edge.
    void DrawDialog()
    {
        Fill({0, 0, kDialogWidth, kDialogHeight}, {81, 45, 23, 255});
        Fill({2, 2, kDialogWidth - 4, kDialogHeight - 4}, kParchment);
        if (eState == State::Working)
        {
            DrawProgress(kDialogWidth / 2, 34, {50, 86, kDialogWidth - 100, 18},
                         bUnpackingArt ? "Unpacking the launcher..." : nullptr);
            return;
        }
        DrawText("Oblivion is not installed here", 24, kInk, kDialogWidth / 2, 30, true);
        DrawText(kNote.empty() ? "Install it from GOG's offline installer." : kNote, 15, kFaded, kDialogWidth / 2, 70,
                 true);
    }

    // The window's size follows the mode: the dialog, or the launcher at the original's 640x480.
    void Resize()
    {
        if (iShownWidth == Width() && iShownHeight == Height())
            return;
        iShownWidth = Width();
        iShownHeight = Height();
        if (!pWindow)
            return;
        SDL_SetWindowSize(pWindow, iShownWidth, iShownHeight);
        SDL_SetWindowPosition(pWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        SDL_RenderSetLogicalSize(pRenderer, iShownWidth, iShownHeight);
    }

    // The original's boxed (selected) look: a white box with a thin top edge, a dark border and a brown shadow.
    void DrawBox(int cx, int cy, int w, int h)
    {
        SDL_Rect r = {cx - w / 2, cy - h / 2, w, h};
        Fill({r.x + 2, r.y + 2, r.w, r.h}, {152, 129, 91, 255});
        Fill({r.x, r.y, r.w, r.h}, {62, 41, 14, 255});
        Fill({r.x + 1, r.y + 1, r.w - 2, r.h - 3}, {255, 255, 255, 255});
        Fill({r.x + 1, r.y, r.w - 2, 1}, {147, 124, 93, 255});
    }

    void DrawButton(const Button& b, bool abSelected)
    {
        const bool bBoxed = abSelected && b.bEnabled;
        if (b.pBitmaps)
        {
            int iId = b.pBitmaps[!b.bEnabled ? 1 : bBoxed ? 2 : 0];
            Blit(Art(iId), b.kRect);
            return;
        }
        const float fPx = 26;
        static const Font s_kMeasure;
        int cx = b.kRect.x + b.kRect.w / 2, cy = b.kRect.y + b.kRect.h / 2;
        if (bBoxed)
        {
            // Width of the label at fPx, for the box (the font's advance widths at that size).
            SDL_Surface* s = s_kMeasure.Render(b.kLabel, fPx, kInk);
            int w = s ? s->w : 200;
            SDL_FreeSurface(s);
            DrawBox(cx, cy, w + 16, 33);
        }
        DrawText(b.kLabel, fPx, b.bEnabled ? kInk : kFaded, cx, cy - 18, true);
    }

    // The job's stage and progress, or apStage with a bar that only moves.
    void DrawProgress(int cx, int iStageY, SDL_Rect kBar, const char* apStage = nullptr)
    {
        float f = apStage ? -1.f : kJob.fProgress.load();
        std::string kStage = apStage ? apStage : kJob.Stage();
        DrawText(kStage.empty() ? "Starting..." : kStage, 16, kInk, cx, iStageY, true);
        Fill({kBar.x - 2, kBar.y - 2, kBar.w + 4, kBar.h + 4}, {62, 41, 14, 255});
        Fill(kBar, {214, 194, 156, 255});
        if (f >= 0)
        {
            int w = (int)std::lround(kBar.w * std::min(1.f, f));
            Fill({kBar.x, kBar.y, w, kBar.h}, {150, 52, 22, 255});            // the sigil's ember red
            Fill({kBar.x, kBar.y, w, kBar.h / 3}, {196, 92, 38, 255});
            char ac[16];
            snprintf(ac, sizeof(ac), "%d%%", (int)(std::min(1.f, f) * 100));
            DrawText(ac, 22, kInk, cx, kBar.y + 24, true);
        }
        else
        {
            int iPhase = (int)(SDL_GetTicks() / 8 % (kBar.w * 2));
            int x = iPhase < kBar.w ? iPhase : kBar.w * 2 - iPhase;
            Fill({kBar.x + std::max(0, x - 40), kBar.y, std::min(60, kBar.w - std::max(0, x - 40)), kBar.h},
                 {150, 52, 22, 255});
        }
    }

    int HitButton(int x, int y) const
    {
        SDL_Point p = {x, y};
        for (size_t i = 0; i < kButtons.size(); ++i)
            if (kButtons[i].bEnabled && SDL_PointInRect(&p, &kButtons[i].kRect))
                return (int)i;
        return -1;
    }

    int FirstEnabled(int iFrom, int iStep) const
    {
        int n = (int)kButtons.size();
        for (int k = 0; k < n; ++k)
        {
            int i = ((iFrom + k * iStep) % n + n) % n;
            if (kButtons[i].bEnabled)
                return i;
        }
        return 0;
    }

    void Move(int iStep) { iSelected = FirstEnabled(iSelected + iStep, iStep); }
    void ActivateSelected()
    {
        if (iSelected >= 0 && iSelected < (int)kButtons.size() && kButtons[iSelected].bEnabled)
            Activate(kButtons[iSelected]);
    }
    void Back()
    {
        if (eState == State::Working)
            Activate(kButtons[0]);
        else
            bQuit = true;
    }

    void Activate(const Button& b)
    {
        switch (b.eAction)
        {
        case Action::Play:
            kLaunch = GameBinary(kGame);
            bQuit = !kLaunch.empty();
            break;
        case Action::Exit:
            bQuit = true;
            break;
        case Action::Cancel:
            kJob.Cancel();
            kJob.SetStage("Cancelling...");
            Layout();
            break;
        case Action::Install:
            if (std::string k = PickInstaller(); !k.empty())
                BeginInstall(k);
            break;
        }
    }

    void BeginInstall(const std::string& akInstaller)
    {
        try
        {
            gog::FindParts(akInstaller);
            gog::FindInnoextract();
        }
        catch (const gog::Failure& e)
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Install from GOG", e.what(), pWindow);
            return;
        }
        if (gog::IsGameFolder(kGame))
        {
            const SDL_MessageBoxButtonData kChoice[] = {{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
                                                        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Install"}};
            std::string kMsg = "Oblivion is already in " + kGame + ". Install again? Files already there are kept.";
            SDL_MessageBoxData kData = {SDL_MESSAGEBOX_INFORMATION, pWindow, "Install from GOG", kMsg.c_str(), 2,
                                        kChoice, nullptr};
            int iPressed = 0;
            if (SDL_ShowMessageBox(&kData, &iPressed) || iPressed != 1)
                return;
        }
        kJob.bCancel = false;
        kJob.fProgress = -1.f;
        kJob.SetStage("Opening the installer...");
        kNote.clear();
        kError.clear();
        bool bNeedArt = !kArt.count(kBackground);
        if (bNeedArt)
        {
            const char* pTmp = getenv("TMPDIR");
            std::string kTemplate = std::string(pTmp && *pTmp ? pTmp : "/tmp") + "/viblivion-launcher-XXXXXX";
            std::vector<char> ac(kTemplate.begin(), kTemplate.end());
            ac.push_back(0);
            if (const char* t = mkdtemp(ac.data()))
                kTemp = t;
            else
                bNeedArt = false;
        }
        eState = State::Working;
        Layout();
        iSelected = 0;
        uiInstallStart = SDL_GetTicks();
        bUnpackingArt = bNeedArt;
        if (bNeedArt)
            kJob.SetStage("Unpacking the launcher...");
        kWorker = std::thread([this, akInstaller, bNeedArt] {
            try
            {
                if (bNeedArt)
                {
                    try
                    {
                        gog::ExtractLauncherFiles(akInstaller, kTemp, kJob);
                        bArtReady = true;
                        kJob.fProgress = -1.f;
                        kJob.SetStage("Opening the installer...");
                    }
                    catch (const gog::Failure& e)
                    {
                        bUnpackingArt = false;   // the game installs in the dialog, then
                        if (kJob.bCancel)
                            throw;
                        kJob.Log(std::string("No launcher art from the installer: ") + e.what());
                    }
                }
                gog::Install(akInstaller, kGame, false, kJob);
            }
            catch (const std::exception& e)
            {
                kError = kJob.bCancel ? "Cancelled" : e.what();
            }
            bWorkerDone = true;
        });
    }

    // The system's file picker: AppleScript on macOS, zenity or kdialog elsewhere.
    std::string PickInstaller()
    {
        std::string kStart = std::string(getenv("HOME") ? getenv("HOME") : "") + "/Downloads";
        std::string kCmd;
#ifdef __APPLE__
        kCmd = "osascript -e 'activate' -e 'POSIX path of (choose file with prompt \"Pick the GOG Oblivion installer "
               "(setup_*.exe). Its .bin parts must be in the same folder.\")' 2>/dev/null";
#else
        if (system("command -v zenity >/dev/null 2>&1") == 0)
            kCmd = "zenity --file-selection --title='GOG Oblivion installer (setup_*.exe)' "
                   "--file-filter='GOG installer | *.exe *.EXE' --filename=\"$HOME/Downloads/\" 2>/dev/null";
        else if (system("command -v kdialog >/dev/null 2>&1") == 0)
            kCmd = "kdialog --title 'GOG Oblivion installer' --getopenfilename \"$HOME/Downloads\" "
                   "'*.exe *.EXE|GOG installer' 2>/dev/null";
        else
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Install from GOG",
                                     "Drag the GOG installer's setup_*.exe onto this window (no file picker here: "
                                     "zenity or kdialog would add one).",
                                     pWindow);
            return std::string();
        }
#endif
        (void)kStart;
        std::string kOut;
        if (FILE* p = popen(kCmd.c_str(), "r"))
        {
            char ac[4096];
            while (fgets(ac, sizeof(ac), p))
                kOut += ac;
            pclose(p);
        }
        while (!kOut.empty() && (kOut.back() == '\n' || kOut.back() == '\r'))
            kOut.pop_back();
        return kOut;
    }
};

// Starts Oblivion64 in its folder, detached from the launcher.
void LaunchGame(const std::string& akExe)
{
    pid_t pid = fork();
    if (pid == 0)
    {
        setsid();
        std::string kDir = akExe.substr(0, akExe.find_last_of('/'));
        if (chdir(kDir.c_str()) == 0)
            execl(akExe.c_str(), akExe.c_str(), (char*)nullptr);
        _exit(127);
    }
}

int RunWindow(const std::string& akInstaller)
{
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "best");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0)
    {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* pWindow = SDL_CreateWindow("Oblivion", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, kWidth, kHeight,
                                           SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_HIDDEN);
    SDL_Renderer* pRenderer = pWindow ? SDL_CreateRenderer(pWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC)
                                      : nullptr;
    if (!pRenderer && pWindow)
        pRenderer = SDL_CreateRenderer(pWindow, -1, 0);
    if (!pRenderer)
    {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    int iPixels = kWidth;
    SDL_GetRendererOutputSize(pRenderer, &iPixels, nullptr);
    SDL_RenderSetLogicalSize(pRenderer, kWidth, kHeight);
    std::string kLaunch;
    {
        Launcher kLauncher(pRenderer, std::max(1.f, (float)iPixels / kWidth));
        kLauncher.pWindow = pWindow;
        SDL_SetWindowHitTest(pWindow, &Launcher::HitTest, &kLauncher);
        kLauncher.Start();   // sizes the window: the dialog or the launcher
        kLauncher.Draw();
        SDL_ShowWindow(pWindow);
        SDL_RaiseWindow(pWindow);   // in front even when started from a terminal
        if (!akInstaller.empty())
        {
            kLauncher.Draw();
            kLauncher.StartInstall(akInstaller);
        }
        while (!kLauncher.bQuit)
        {
            SDL_Event e;
            if (SDL_WaitEventTimeout(&e, 33))
                do
                    kLauncher.Event(e);
                while (!kLauncher.bQuit && SDL_PollEvent(&e));
            kLauncher.Update();
            kLauncher.LoopMusic();
            kLauncher.Draw();
        }
        kLaunch = kLauncher.kLaunch;
        SDL_SetWindowHitTest(pWindow, nullptr, nullptr);
    }
    SDL_DestroyRenderer(pRenderer);
    SDL_DestroyWindow(pWindow);
    SDL_Quit();
    if (!kLaunch.empty())
        LaunchGame(kLaunch);
    return 0;
}

// Draws the window (the dialog or the launcher) into a BMP with SDL's software renderer: no display needed.
int Render(const std::string& akOut)
{
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, kWidth, kHeight, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer* r = s ? SDL_CreateSoftwareRenderer(s) : nullptr;
    if (!r)
    {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    int w = kWidth, h = kHeight;
    {
        Launcher kLauncher(r, 1.f);
        setenv("VIBLIVION_LAUNCHER_MUTE", "1", 0);
        kLauncher.Start();
        kLauncher.Draw();
        w = kLauncher.Width();
        h = kLauncher.Height();
    }
    SDL_DestroyRenderer(r);
    SDL_Surface* kOut = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Rect kArea = {0, 0, w, h};
    int iResult = kOut ? SDL_BlitSurface(s, &kArea, kOut, nullptr) : -1;
    if (!iResult)
        iResult = SDL_SaveBMP(kOut, akOut.c_str());
    SDL_FreeSurface(kOut);
    SDL_FreeSurface(s);
    if (iResult)
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
    return iResult ? 1 : 0;
}

int Usage()
{
    fprintf(stderr, "usage: OblivionLauncher64 [--install setup_*.exe [--dest DIR] [--force] | --check setup_*.exe |\n"
                    "                           --parts setup_*.exe | --render out.bmp]\n");
    return 2;
}
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);   // its log reaches a file or pipe line by line
    std::vector<std::string> kArgs(argv + 1, argv + argc);
    if (kArgs.empty() || kArgs[0].compare(0, 4, "-psn") == 0)   // -psn_*: macOS Finder's process serial number
        return RunWindow(std::string());
    if (kArgs.size() == 1 && kArgs[0].compare(0, 2, "--") != 0)
        return RunWindow(kArgs[0]);
    std::string kMode = kArgs[0], kInstaller, kDest = GameDir();
    bool bForce = false;
    for (size_t i = 1; i < kArgs.size(); ++i)
    {
        if (kArgs[i] == "--dest" && i + 1 < kArgs.size())
            kDest = kArgs[++i];
        else if (kArgs[i] == "--force")
            bForce = true;
        else if (kInstaller.empty())
            kInstaller = kArgs[i];
        else
            return Usage();
    }
    if (kInstaller.empty())
        return Usage();
    if (kMode == "--render")
        return Render(kInstaller);
    gog::Job kJob;
    kJob.bEcho = true;
    try
    {
        if (kMode == "--parts")
            printf("%s\n", gog::Describe(gog::FindParts(kInstaller)).c_str());
        else if (kMode == "--check")
            printf("%s\n", gog::Check(kInstaller, kJob).c_str());
        else if (kMode == "--install")
        {
            gog::Install(kInstaller, kDest, bForce, kJob);
            printf("Oblivion is ready in %s.%s\n", kDest.c_str(),
                   GameBinary(kDest).empty() ? " Put viblivion's files there, then run Oblivion64." : " Run Oblivion64 there to play.");
        }
        else
            return Usage();
    }
    catch (const gog::Failure& e)
    {
        fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    catch (const std::exception& e)
    {
        fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
