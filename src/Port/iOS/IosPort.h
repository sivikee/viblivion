// The iOS port's UIKit side (Objective-C++ in this folder, built apart from Win32Compat.h): the app's folders and the
// on-screen touch controls. Plain C++ here, so the engine side can include it.
#pragma once
#include <TargetConditionals.h>
#if TARGET_OS_IOS

#include <string>

struct SDL_Window;

namespace port
{
namespace ios
{
    // The app's Documents folder: the game folder (Data, the ini, saves), which the Files app and Finder show.
    std::string DocumentsFolder();
    // The .app's own folder (read-only): preset.txt, Glyphs.
    std::string BundleFolder();
    // On-screen controls over the game's view, feeding a virtual game controller; shown only while no other game
    // controller is connected.
    void AttachTouchControls(SDL_Window* apWindow);
    // The game controller as on-screen buttons wants it (the menu tells it what to show); false: hidden.
    bool TouchControlsVisible();
}
}

#endif
