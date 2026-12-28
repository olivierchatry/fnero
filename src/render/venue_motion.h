#pragma once
// Port of src/render/venueMotion.ts: animated venue instances (air traffic, wind turbines, drifting
// snow / embers / sand / sea foam).
//
// Contract:
// - buildVenueMotion(theme, towers, random) consumes `random` exactly like the TS (4 calls per item).
// - VenueMotion is the CPU side of the TS InstancedMesh (BoxGeometry, MeshBasicMaterial with
//   instance colours): update() rewrites `matrices` and sets `count`; colours are written on the first
//   update only (TS `initialized`), after which `colorsDirty` is false. The owner uploads them.
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <vector>

namespace fnero {

struct VenueTheme;

struct Tower {
  double x, y, z, sx, sy, sz;
};

class VenueMotion {
 public:
  VenueMotion(const VenueTheme& theme, const std::vector<Tower>& towers, const std::function<double()>& random);
  void update(double seconds, double px, double pz);

  std::vector<glm::mat4> matrices;  // capacity = TS InstancedMesh count
  std::vector<glm::vec3> colors;
  uint32_t count = 0;
  bool colorsDirty = false;

 private:
  struct Item {
    double x, y, z, phase;
  };
  void block(double x, double y, double z, double w, double h, double d, uint32_t hex, double angle = 0);
  int style_;
  uint32_t glowColor_;
  bool traffic_, wind_;
  std::vector<Item> items_;
  std::vector<Tower> pylons_;
  uint32_t index_ = 0;
  bool initialized_ = false;
};

inline VenueMotion buildVenueMotion(const VenueTheme& theme, const std::vector<Tower>& towers,
                                    const std::function<double()>& random) {
  return VenueMotion(theme, towers, random);
}

}  // namespace fnero
