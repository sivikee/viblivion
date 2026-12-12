// POSIX entry point: indexes Data and runs WinMain with the command line joined as Windows passes it.
#ifndef _WIN32

#include "Port/Win32Compat.h"
#include "Port/Platform.h"
#include "RHI/RHI.h"
#include "Port/Switch/SwitchPort.h"
#include <string>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#if TARGET_OS_IOS
#include <SDL.h>
#include <SDL_main.h>   // main becomes SDL_main: SDL2main starts UIKit, then runs it
#include "Port/iOS/IosPort.h"
#endif

int WinMain(HINSTANCE hInInstance, HINSTANCE hPrevInstance, LPSTR pCmdLine, int nCmdShow);

#if TARGET_OS_IOS
// The first run's Oblivion.ini: Oblivion_default.ini with the app's preset.txt over it ("Section:Key=value" lines,
// '#' comments), for a phone's GPU and memory. Later runs keep the player's settings.
static void PrepareIosIni()
{
    const char kIni[] = "My Games\\Oblivion\\Oblivion.ini";
    struct stat kStat;
    if (!stat("My Games/Oblivion/Oblivion.ini", &kStat))
        return;
    mkdir("My Games", 0755);
    mkdir("My Games/Oblivion", 0755);
    if (FILE* pIn = fopen("Oblivion_default.ini", "rb"))
    {
        if (FILE* pOut = fopen("My Games/Oblivion/Oblivion.ini", "wb"))
        {
            char ac[65536];
            for (size_t n; (n = fread(ac, 1, sizeof(ac), pIn)) > 0;)
                fwrite(ac, 1, n, pOut);
            fclose(pOut);
        }
        fclose(pIn);
    }
    FILE* f = fopen((port::ios::BundleFolder() + "/preset.txt").c_str(), "r");
    if (!f)
        return;
    char acLine[512];
    while (fgets(acLine, sizeof(acLine), f))
    {
        acLine[strcspn(acLine, "\r\n")] = 0;
        char* pColon = strchr(acLine, ':');
        char* pEq = pColon ? strchr(pColon, '=') : 0;
        if (acLine[0] == '#' || !pEq)
            continue;
        *pColon = *pEq = 0;
        WritePrivateProfileStringA(acLine, pColon + 1, pEq + 1, kIni);
    }
    fclose(f);
}
#endif

int main(int argc, char** argv)
{
#if TARGET_OS_IOS
    // The app's Documents folder is the game folder, as the Switch's SD card folder is: Data, Oblivion_default.ini,
    // and the ini, saves and Plugins.txt where a GOG install keeps them (My Games/Oblivion, Local/Oblivion).
    std::string kDocs = port::ios::DocumentsFolder();
    setenv("TES4_USER_DIR", kDocs.c_str(), 0);
    chdir(kDocs.c_str());
    struct stat kData;
    if (stat("Data/Oblivion.esm", &kData))
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Oblivion",
            "The game files aren't here yet. Install from your Mac or PC with ViblivionEverywhere (Install to iPhone), "
            "or copy your Oblivion folder's contents (Data, Oblivion_default.ini) into Oblivion's folder in the Files "
            "app or in Finder.", 0);
        return 1;
    }
    PrepareIosIni();
#elif !defined(__SWITCH__)
    // Started from Finder or a file manager the working folder is home: use the executable's if it holds Data.
    struct stat kStat;
    char acExe[4096];
    if (stat("Data", &kStat) && GetModuleFileNameA(0, acExe, sizeof(acExe)))
    {
        if (char* p = strrchr(acExe, '/'))
        {
            *p = 0;
            if (!stat((std::string(acExe) + "/Data").c_str(), &kStat))
                chdir(acExe);
        }
    }
#endif
    std::string kCmd;
    for (int i = 1; i < argc; ++i)
    {
        if (i > 1)
            kCmd += ' ';
        kCmd += argv[i];
    }
#ifdef __SWITCH__
    port::nx::PrepareIni();   // userAppInit (Horizon.cpp) already moved to the SD card home
    // nxlink arguments for testing without the SD card: NAME=value sets the environment, Section:Key=value the ini.
    // +Section:Key=value applies for this run only; %20 in a value is a space, %22 a quote.
    for (int i = 1; i < argc; ++i)
    {
        std::string kArg = argv[i];
        bool bSession = !kArg.empty() && kArg[0] == '+';
        if (bSession)
            kArg.erase(0, 1);
        for (size_t p; (p = kArg.find("%20")) != std::string::npos;)
            kArg.replace(p, 3, " ");
        for (size_t p; (p = kArg.find("%22")) != std::string::npos;)
            kArg.replace(p, 3, "\"");
        size_t uiEq = kArg.find('=');
        if (uiEq == std::string::npos || !uiEq)
            continue;
        size_t uiColon = kArg.find(':');
        if (uiColon != std::string::npos && uiColon < uiEq && bSession)
            port::SetSessionIni(kArg.substr(0, uiColon).c_str(), kArg.substr(uiColon + 1, uiEq - uiColon - 1).c_str(),
                kArg.substr(uiEq + 1).c_str());
        else if (uiColon != std::string::npos && uiColon < uiEq)
            WritePrivateProfileStringA(kArg.substr(0, uiColon).c_str(), kArg.substr(uiColon + 1, uiEq - uiColon - 1).c_str(),
                kArg.substr(uiEq + 1).c_str(), "Oblivion.ini");
        else
            setenv(kArg.substr(0, uiEq).c_str(), kArg.substr(uiEq + 1).c_str(), 1);
        fprintf(stderr, "Switch: override %s%s\n", kArg.c_str(), bSession ? " (this run)" : "");
    }
    port::nx::ApplyDockProfile();
    port::nx::ProfilerStart();
    port::nx::GpuClockOverride();
#endif
    port::IndexDataFolder();
    int iResult = WinMain(0, 0, &kCmd[0], 1);
    port::ShutdownThreads();
    rhi::ShutdownForExit();
    port::ShutdownPlatform();
    return iResult;
}

#endif
