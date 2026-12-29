#pragma once

#include <SDL.h>
#include "_start.hpp"

namespace macos
{
  void InitRenderer();
  void ExitRenderer();
  bool PumpEvents(bool forwardInput);
  extern SDL_Window *Window;
}
