#pragma once

#include "trech/core/BrittleSolid.hpp"
#include "trech/core/DebrisDynamics.hpp"

#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace trech::solid {

// The life of one declared solid body, behind ctx.evolveSolid: the caller declares the body, its
// properties, what surrounds it and how often it wants to look. The engine decides what happens and
// which of its methods applies, from the body's own state:
//
//   intact      heat, viscous relaxation and static stress, with the pressures the caller declares on
//               its surfaces (BrittleSolid), until a flaw fails;
//   fracturing  the dynamic crack stage, until no crack has moved for the time a shear wave needs
//               to cross the body;
//   debris      rigid pieces and the liquid the body held (DebrisDynamics).
//
// Physical units in the names of the fields: millimetres, kelvin, seconds, megapascal. The field
// reference is docs/engine/scenario_hooks.md. Throws std::invalid_argument on a bad declaration.
class SolidProcess {
 public:
  explicit SolidProcess(const nlohmann::json& declaration);
  nlohmann::json advance(const nlohmann::json& request);

 private:
  nlohmann::json surfaceJson(bool stress) const;
  void setPressure(const nlohmann::json& request);
  void beginDebris();

  enum class Phase { Intact, Fracturing, Debris } phase_ = Phase::Intact;
  std::unique_ptr<BrittleSolid> solid_;
  std::unique_ptr<DebrisDynamics> debris_;
  std::vector<DebrisSupport> supports_;
  std::vector<std::array<double, 3>> liquid_;
  double liquidSpacing_ = 0.0, liquidDensity_ = 0.0, friction_ = 0.4;
  std::array<double, 3> gravity_{0, 0, -9.80665};
  double timeS_ = 0.0, size_ = 0.0;
  BrittleSolid::Failure broke_;
  std::array<double, 3> brokeAt_{0, 0, 0};
  BrittleSolid::FractureReport last_;
  bool pressed_ = false;                     // some call has put a pressure on a surface
  // The broken surface as separate pieces: a vertex shared by two pieces appears once in each.
  struct Skin {
    std::vector<std::array<int, 3>> faces;
    std::vector<int> vertex, piece, facePiece;
    std::vector<std::uint8_t> crack;
    std::vector<std::array<double, 3>> rest;
    std::vector<double> temperature;
  } skin_;
  std::size_t firstLiquid_ = 0;
  int pieces_ = 1;
  double largest_ = 1.0;
};

}  // namespace trech::solid
