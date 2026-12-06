#include "WeatherIcons.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace weathericons {

namespace {

// One icon being drawn. Shape coordinates are hundredths of the icon side.
struct Canvas {
  const GfxRenderer& renderer;
  int x;
  int y;
  int size;
  int stroke;

  int px(const int hundredths) const { return x + hundredths * size / 100; }
  int py(const int hundredths) const { return y + hundredths * size / 100; }
  int len(const int hundredths) const { return hundredths * size / 100; }
};

void disc(const Canvas& c, const int cx, const int cy, const int radius, const bool black) {
  if (radius <= 0) return;
  for (int dy = -radius; dy <= radius; ++dy) {
    const int half = static_cast<int>(sqrtf(static_cast<float>(radius * radius - dy * dy)));
    c.renderer.fillRect(cx - half, cy + dy, 2 * half + 1, 1, black);
  }
}

// A line with round ends, `c.stroke` wide.
void stroke(const Canvas& c, const int x1, const int y1, const int x2, const int y2) {
  const int radius = std::max(1, c.stroke / 2);
  const int steps = std::max({abs(x2 - x1), abs(y2 - y1), 1});
  for (int i = 0; i <= steps; ++i) {
    disc(c, x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps, radius, true);
  }
}

// The cloud outline is a pill with two bumps. `grow` widens every part, which
// gives the three passes of cloud(): white halo, black body, white inside.
void cloudShape(const Canvas& c, const int x, const int y, const int width, const int grow, const bool black) {
  const int pillRadius = width * 20 / 100;
  const int pillCentreY = y + width * 42 / 100;
  const int left = x + pillRadius;
  const int right = x + width - pillRadius;
  disc(c, left, pillCentreY, pillRadius + grow, black);
  disc(c, right, pillCentreY, pillRadius + grow, black);
  c.renderer.fillRect(left, pillCentreY - pillRadius - grow, right - left, 2 * (pillRadius + grow) + 1, black);
  disc(c, x + width * 45 / 100, y + width * 27 / 100, width * 26 / 100 + grow, black);
  disc(c, x + width * 70 / 100, y + width * 31 / 100, width * 17 / 100 + grow, black);
}

// Outlined cloud in a box `width` wide and 0.62 * width tall. The halo keeps
// whatever is behind it (sun, moon) from touching the outline.
void cloud(const Canvas& c, const int x, const int y, const int width) {
  cloudShape(c, x, y, width, c.stroke, false);
  cloudShape(c, x, y, width, 0, true);
  cloudShape(c, x, y, width, -c.stroke, false);
}

void sun(const Canvas& c, const int cx, const int cy, const int radius, const int rayLength) {
  disc(c, cx, cy, radius, true);
  disc(c, cx, cy, radius - c.stroke, false);
  // Unit vectors for the eight rays, scaled by 1000.
  static constexpr int DIRECTIONS[8][2] = {{1000, 0},  {707, 707},   {0, 1000},  {-707, 707},
                                           {-1000, 0}, {-707, -707}, {0, -1000}, {707, -707}};
  const int inner = radius + c.stroke + 1;
  const int outer = inner + rayLength;
  for (const auto& direction : DIRECTIONS) {
    stroke(c, cx + direction[0] * inner / 1000, cy + direction[1] * inner / 1000, cx + direction[0] * outer / 1000,
           cy + direction[1] * outer / 1000);
  }
}

// Crescent: a disc with a bite taken from its upper right.
void moon(const Canvas& c, const int cx, const int cy, const int radius) {
  disc(c, cx, cy, radius, true);
  disc(c, cx + radius * 45 / 100, cy - radius * 35 / 100, radius * 85 / 100, false);
}

// The cloud used above rain, snow, lightning and fog.
void upperCloud(const Canvas& c) { cloud(c, c.px(8), c.py(4), c.len(84)); }

void rain(const Canvas& c, const int top, const int bottom) {
  for (const int column : {30, 50, 70}) {
    stroke(c, c.px(column), c.py(top), c.px(column - (bottom - top) / 4), c.py(bottom));
  }
}

void snowflake(const Canvas& c, const int cx, const int cy, const int radius) {
  if (radius < 4) {
    disc(c, cx, cy, std::max(1, c.stroke * 3 / 4), true);
    return;
  }
  stroke(c, cx - radius, cy, cx + radius, cy);
  stroke(c, cx - radius / 2, cy - radius * 87 / 100, cx + radius / 2, cy + radius * 87 / 100);
  stroke(c, cx - radius / 2, cy + radius * 87 / 100, cx + radius / 2, cy - radius * 87 / 100);
}

void lightning(const Canvas& c) {
  const int xs[] = {c.px(52), c.px(34), c.px(47), c.px(40), c.px(66), c.px(53), c.px(62)};
  const int ys[] = {c.py(60), c.py(80), c.py(80), c.py(99), c.py(73), c.py(73), c.py(60)};
  c.renderer.fillPolygon(xs, ys, 7, true);
}

}  // namespace

void draw(const GfxRenderer& renderer, const weather::IconKind kind, const int x, const int y, const int size) {
  const Canvas c{renderer, x, y, size, std::max(2, size / 12)};
  switch (kind) {
    case weather::IconKind::SUN:
      sun(c, c.px(50), c.py(50), c.len(22), c.len(13));
      break;
    case weather::IconKind::MOON:
      moon(c, c.px(46), c.py(52), c.len(36));
      break;
    case weather::IconKind::PARTLY_DAY:
      sun(c, c.px(66), c.py(34), c.len(14), c.len(8));
      cloud(c, c.px(4), c.py(38), c.len(74));
      break;
    case weather::IconKind::PARTLY_NIGHT:
      moon(c, c.px(64), c.py(32), c.len(24));
      cloud(c, c.px(4), c.py(38), c.len(74));
      break;
    case weather::IconKind::CLOUD:
      cloud(c, c.px(5), c.py(19), c.len(90));
      break;
    case weather::IconKind::FOG:
      upperCloud(c);
      stroke(c, c.px(14), c.py(72), c.px(86), c.py(72));
      stroke(c, c.px(26), c.py(90), c.px(74), c.py(90));
      break;
    case weather::IconKind::DRIZZLE:
      upperCloud(c);
      rain(c, 70, 80);
      break;
    case weather::IconKind::RAIN:
      upperCloud(c);
      rain(c, 68, 94);
      break;
    case weather::IconKind::SNOW:
      upperCloud(c);
      snowflake(c, c.px(30), c.py(74), c.len(8));
      snowflake(c, c.px(70), c.py(74), c.len(8));
      snowflake(c, c.px(50), c.py(90), c.len(8));
      break;
    case weather::IconKind::STORM:
      upperCloud(c);
      lightning(c);
      break;
  }
}

}  // namespace weathericons
