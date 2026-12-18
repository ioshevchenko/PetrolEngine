#ifndef PETROLENGINE_NATIVEWINDOW_HPP
#define PETROLENGINE_NATIVEWINDOW_HPP

#pragma once
#include <SDL3/SDL.h>
#include <NativeWindow.h>

namespace render {
    Diligent::NativeWindow getNativeWindow(SDL_Window* window);
}

#endif
