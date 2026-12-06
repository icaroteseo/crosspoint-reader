#pragma once

#include <WeatherData.h>

class GfxRenderer;

// Weather symbols drawn from shapes, so one routine serves every size
// (24 px rows, 96 px current conditions) with no bitmap in flash.
namespace weathericons {

// Draws `kind` inside the square at (x, y) with side `size`. Black on white.
void draw(const GfxRenderer& renderer, weather::IconKind kind, int x, int y, int size);

}  // namespace weathericons
