#include "render/venue_motion.h"

#include <cmath>
#include <numbers>

#include "gfx/math.h"
#include "render/voxel_environment.h"
#include "rom/js_math.h"

namespace fnero {

namespace {
constexpr double PI = std::numbers::pi;

// Only move an instance to the opposite edge when it leaves the visible area.
// This preserves parallax even when reversing direction or changing cameras.
double wrap(double value, double center, double span) { return value - span * jsRound((value - center) / span); }
}  // namespace

VenueMotion::VenueMotion(const VenueTheme& theme, const std::vector<Tower>& towers,
                         const std::function<double()>& random)
    : style_(int(theme.style)), glowColor_(theme.glowColor) {
  const VenueStyle style = theme.style;
  traffic_ = style == VenueStyle::city || style == VenueStyle::port || style == VenueStyle::silence;
  wind_ = style == VenueStyle::wind;
  const int count = traffic_ ? 72 : wind_ ? 56 : 440;
  items_.reserve(count);
  for (int i = 0; i < count; i++) {
    Item item;
    item.x = random();
    item.y = random();
    item.z = random();
    item.phase = random() * PI * 2;
    items_.push_back(item);
  }
  const size_t capacity = size_t(count) * (traffic_ ? 5 : wind_ ? 8 : 1);
  matrices.assign(capacity, glm::mat4(1.0f));
  colors.assign(capacity, glm::vec3(1.0f));
  if (wind_) {
    for (const Tower& p : towers) {
      if (pylons_.size() >= size_t(count)) break;
      if (p.y + p.sy / 2 > 0) pylons_.push_back(p);
    }
  }
}

// matrix.makeRotationZ(angle); matrix.scale(w, h, d); matrix.setPosition(x, y, z)
void VenueMotion::block(double x, double y, double z, double w, double h, double d, uint32_t hex, double angle) {
  const double c = std::cos(angle), s = std::sin(angle);
  glm::mat4 m(1.0f);
  m[0] = glm::vec4(float(c * w), float(s * w), 0, 0);
  m[1] = glm::vec4(float(-s * h), float(c * h), 0, 0);
  m[2] = glm::vec4(0, 0, float(d), 0);
  m[3] = glm::vec4(float(x), float(y), float(z), 1);
  matrices[index_] = m;
  if (!initialized_) colors[index_] = gfx::hexColor(hex);
  index_++;
}

void VenueMotion::update(double seconds, double px, double pz) {
  const VenueStyle style = VenueStyle(style_);
  index_ = 0;
  for (size_t i = 0; i < items_.size(); i++) {
    const Item& item = items_[i];
    if (traffic_) {
      const double dir = i % 2 ? 1 : -1;
      const bool across = i % 4 < 2;
      const bool cargo = style == VenueStyle::port;
      const double scale = cargo ? 1.65 : style == VenueStyle::silence ? 0.75 : 1;
      const double dist = seconds * dir * (41 + item.y * 24) / scale;
      const double x = wrap(item.x * 1400 + (across ? 0 : dist), px, 1400);
      const double z = wrap(item.z * 1400 + (across ? dist : 0), pz, 1400);
      const double y = (cargo ? 38 : 88) + item.y * 38 + 1.2 * std::sin(seconds + item.phase);
      const double trail = 7 + 1.5 * std::sin(6 * seconds + item.phase);
      auto vehicle = [&](double offset, double lift, double w, double h, double length, uint32_t c) {
        const double delta = dir * offset * scale;
        block(x + (across ? 0 : delta), y + lift * scale, z + (across ? delta : 0), (across ? w : length) * scale,
              h * scale, (across ? length : w) * scale, c);
      };
      vehicle(0, 0, 3.2, 1.7, 9, cargo ? 0xce5834 : 0x34304e);
      vehicle(1, 1.2, 2.7, 1.1, 5, i % 3 ? 0xffc15d : 0xa2faff);
      vehicle(0, 0, 6, 0.68, 3, 0x7474ae);
      vehicle(4.6, 0, 2.5, 0.8, 0.65, 0xfffbc1);
      vehicle(-4.5 - trail / 2, 0, 1.15, 0.65, trail, i % 3 ? glowColor_ : 0xff698d);
    } else if (wind_) {
      if (i >= pylons_.size()) break;
      const Tower& tower = pylons_[i];
      const double base = tower.y + tower.sy / 2;
      const double z = tower.z + 2;
      block(tower.x, base + 12, tower.z, 1.6, 25, 1.6, 0xa1c7d0);
      block(tower.x, base + 24, z - 1, 3.6, 3.6, 4, 0xff9057);
      for (int blade = 0; blade < 3; blade++) {
        const double a = item.phase + seconds * 1.65 + blade * PI * 2 / 3;
        for (const double radius : {9.0, 17.0}) {
          const bool tip = radius == 17;
          block(tower.x + std::cos(a) * radius, base + 24 + std::sin(a) * radius, z + 1.3, tip ? 2 : 14,
                tip ? 1.2 : 1.6, 1, tip ? 0xff6542 : 0xe7fbff, a);
        }
      }
    } else {
      const bool snow = style == VenueStyle::ice, fire = style == VenueStyle::fire, ocean = style == VenueStyle::ocean;
      const double drift = ocean ? 3 : snow ? 4 : fire ? 2 : 22;
      const double x = wrap(item.x * 235 + seconds * drift, px, 235);
      const double z = wrap(item.z * 235 + std::sin(item.phase + seconds) * 2, pz, 235);
      const double rise = fire ? 7 : snow ? -5 : 0;
      const double y = wrap(item.y * 42 + seconds * rise, 16, 42);
      const double s = 0.07 + 0.21 * item.y;
      if (ocean) {
        block(x, -35.6 + std::sin(item.phase + seconds * 2) * 0.35, z, 3 + s * 12, 0.18, 0.7, 0x8aefff);
      } else if (fire || snow) {
        block(x, y, z, s, fire ? s * 2 : s, s, snow ? 0xffffff : i % 2 ? 0xffca4e : 0xff5d20);
      } else {
        block(x, y * 0.4 + std::sin(item.phase + seconds * 2), z, s * 4, s * 0.65, s,
              style == VenueStyle::desert ? 0xffda8c : 0xff915f);
      }
    }
  }
  count = index_;
  colorsDirty = !initialized_;
  initialized_ = true;
}

}  // namespace fnero
