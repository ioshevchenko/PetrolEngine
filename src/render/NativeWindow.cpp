#include "NativeWindow.hpp"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace render {
    Diligent::NativeWindow getNativeWindow(SDL_Window *window) {
        auto props = SDL_GetWindowProperties(window);

#ifdef _WIN32
        HWND hwnd = (HWND) SDL_GetPointerProperty(
            props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        return Diligent::Win32NativeWindow{hwnd};

#elif defined(__linux__)
        // X11
        auto display = SDL_GetPointerProperty(
            props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
        auto xwin = SDL_GetNumberProperty(
            props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        Diligent::LinuxNativeWindow nw;
        nw.WindowId = static_cast<uint32_t>(xwin);
        nw.pDisplay = display;
        return nw;

#elif defined(__APPLE__)
        void *layer = SDL_GetPointerProperty(
            props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
        return Diligent::MacOSNativeWindow{layer};
#endif
    }
}
