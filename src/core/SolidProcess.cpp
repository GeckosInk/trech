#include "trech/core/SolidProcess.hpp"

#include "VectorMath.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace trech::solid {

using namespace trech::vec;
using nlohmann::json;

namespace {
[[noreturn]] void refuse(const std::string& what) { throw std::invalid_argument(what); }

double number(const json& o, const char* key) {
  if (!o.is_object() || !o.contains(key) || !o.at(key).is_number()) refuse(std::string("needs a numeric ") + key);
  return o.at(key).get<double>();
}

std::vector<double> numbers(const json& v, const std::string& what) {
  if (!v.is_array() || v.size() > 6000000) refuse(what + " must be a numeric array");
  std::vector<double> out;
  out.reserve(v.size());
  for (const auto& x : v) {
    if (!x.is_number()) refuse(what + " must hold finite numbers");
    out.push_back(x.get<double>());
  }
  return out;
}

V triple(const json& v, const std::string& what) {
  const auto n = numbers(v, what);
  if (n.size() != 3) refuse(what + " needs three numbers");
  return {n[0], n[1], n[2]};
}

template <std::size_t N>
std::vector<std::array<int, N>> rows(const json& v, const std::string& what) {
  if (!v.is_array()) refuse(what + " must be an array of index rows");
  std::vector<std::array<int, N>> out;
  out.reserve(v.size());
  for (const auto& row : v) {
    if (!row.is_array() || row.size() != N) refuse(what + " has a row of the wrong length");
    std::array<int, N> r{};
    for (std::size_t k = 0; k < N; ++k) {
      if (!row[k].is_number_integer()) refuse(what + " must hold whole vertex numbers");
      r[k] = row[k].get<int>();
    }
    out.push_back(r);
  }
  return out;
}

std::vector<V> points(const json& v, const std::string& what) {
  if (!v.is_array()) refuse(what + " must be an array of [x, y, z]");
  std::vector<V> out;
  out.reserve(v.size());
  for (const auto& row : v) out.push_back(scale(triple(row, what), 1e-3));
  return out;
}

// A number, or {temperature_k: [...], value: [...]}.
PropertyTable table(const json& p, const char* key, bool required) {
  PropertyTable t;
  if (!p.contains(key) || p.at(key).is_null()) {
    if (required) refuse(std::string("properties need ") + key);
    return t;
  }
  const auto& v = p.at(key);
  if (v.is_number()) {
    t.value = {v.get<double>()};
    return t;
  }
  if (!v.is_object() || !v.contains("temperature_k") || !v.contains("value")) refuse(std::string(key) + " must be a number or {temperature_k, value}");
  t.temperatureK = numbers(v.at("temperature_k"), std::string(key) + ".temperature_k");
  t.value = numbers(v.at("value"), std::string(key) + ".value");
  return t;
}

double rounded(double x, double unit) { return std::round(x / unit) * unit; }
json place(const V& x) { return {rounded(x[0] * 1e3, 1e-4), rounded(x[1] * 1e3, 1e-4), rounded(x[2] * 1e3, 1e-4)}; }
}  // namespace

SolidProcess::SolidProcess(const json& d) {
  const auto& body = d.at("body");
  const auto& p = d.at("properties");
  BrittleSolidSpec s;
  s.vertices = points(body.at("vertices_mm"), "body.vertices_mm");
  s.tetrahedra = rows<4>(body.at("tetrahedra"), "body.tetrahedra");
  if (body.contains("surfaces"))
    for (const auto& [name, faces] : body.at("surfaces").items()) s.surfaces.push_back({name, rows<3>(faces, "surface " + name)});
  s.youngModulusPa = number(p, "young_modulus_gpa") * 1e9;
  s.poissonRatio = number(p, "poisson_ratio");
  s.densityKgM3 = number(p, "density_g_cm3") * 1e3;
  s.expansionPerK = number(p, "expansion_per_k");
  s.toughnessPaSqrtM = number(p, "toughness_mpa_sqrt_m") * 1e6;
  s.conductivityWMK = table(p, "conductivity_w_mk", true);
  s.heatCapacityJKgK = table(p, "heat_capacity_j_kgk", true);
  s.log10ViscosityPaS = table(p, "log10_viscosity_pa_s", false);
  s.crackSpeedFraction = p.value("crack_speed_fraction", s.crackSpeedFraction);
  s.branchingRatio = p.value("branching_ratio", s.branchingRatio);
  if (d.contains("flaw_depth_um") && !d.at("flaw_depth_um").is_null()) {
    s.flawDepthM = numbers(d.at("flaw_depth_um"), "flaw_depth_um");
    for (double& a : s.flawDepthM) a *= 1e-6;
  }
  s.temperatureK.assign(s.vertices.size(), number(d, "temperature_k"));
  V low = s.vertices.at(0), high = low;
  for (const auto& v : s.vertices)
    for (int k = 0; k < 3; ++k) {
      low[k] = std::min(low[k], v[k]);
      high[k] = std::max(high[k], v[k]);
    }
  size_ = norm(sub(high, low));
  solid_ = std::make_unique<BrittleSolid>(std::move(s));

  if (d.contains("gravity_m_s2")) gravity_ = triple(d.at("gravity_m_s2"), "gravity_m_s2");
  friction_ = d.value("friction", friction_);
  if (d.contains("supports"))
    for (const auto& r : d.at("supports")) {
      DebrisSupport support;
      const std::string shape = r.value("shape", std::string("plane"));
      support.point = scale(triple(r.at("point_mm"), "support point_mm"), 1e-3);
      if (r.contains("axis")) support.axis = triple(r.at("axis"), "support axis");
      if (shape == "ring") {
        support.shape = DebrisSupport::Shape::Ring;
        support.innerM = r.value("inner_mm", 0.0) * 1e-3;
        support.outerM = number(r, "outer_mm") * 1e-3;
        support.heightM = number(r, "height_mm") * 1e-3;
      } else if (shape != "plane") {
        refuse("unknown support shape '" + shape + "'");
      }
      supports_.push_back(support);
    }
  if (d.contains("liquid") && !d.at("liquid").is_null()) {
    const auto& l = d.at("liquid");
    liquid_ = points(l.at("positions_mm"), "liquid.positions_mm");
    liquidSpacing_ = number(l, "spacing_mm") * 1e-3;
    liquidDensity_ = number(l, "density_g_cm3") * 1e3;
    if (!(liquidSpacing_ > 0) || !(liquidDensity_ > 0)) refuse("liquid needs a positive spacing and density");
  }
}

void SolidProcess::beginDebris() {
  const auto ids = solid_->fragmentOfTetrahedron(&pieces_);
  const auto lumps = solid_->lumps();
  DebrisSpec spec;
  std::vector<double> mass(static_cast<std::size_t>(pieces_), 0.0);
  for (std::size_t e = 0; e < lumps.size(); ++e) {
    spec.position.push_back(lumps[e].centre);
    spec.velocity.push_back(lumps[e].velocity);
    spec.massKg.push_back(lumps[e].massKg);
    spec.radiusM.push_back(0.5 * std::cbrt(lumps[e].massKg / solid_->spec().densityKgM3));
    spec.body.push_back(ids[e]);
    mass[ids[e]] += lumps[e].massKg;
  }
  largest_ = *std::max_element(mass.begin(), mass.end()) / solid_->massKg();
  firstLiquid_ = spec.position.size();
  for (const auto& x : liquid_) {
    spec.position.push_back(x);
    spec.velocity.push_back({0, 0, 0});
    spec.massKg.push_back(liquidDensity_ * liquidSpacing_ * liquidSpacing_ * liquidSpacing_);
    spec.radiusM.push_back(0.5 * liquidSpacing_);
    spec.body.push_back(-1);
  }
  spec.parcelSpacingM = liquidSpacing_;
  spec.friction = friction_;
  spec.gravity = gravity_;
  spec.supports = supports_;

  // Which piece each surface triangle belongs to: the piece of the element behind it.
  const auto skin = solid_->boundary();
  std::map<std::array<int, 3>, int> behind;
  const auto& tets = solid_->tetrahedra();
  auto key = [](std::array<int, 3> f) {
    std::sort(f.begin(), f.end());
    return f;
  };
  for (std::size_t e = 0; e < tets.size(); ++e)
    for (int skip = 0; skip < 4; ++skip) {
      std::array<int, 3> f{};
      for (int k = 0, at = 0; k < 4; ++k)
        if (k != skip) f[at++] = tets[e][k];
      behind[key(f)] = ids[e];
    }
  const auto where = solid_->positions();
  const auto warm = solid_->temperatures();
  std::map<std::pair<int, int>, int> local;
  skin_ = Skin{};
  for (std::size_t f = 0; f < skin.faces.size(); ++f) {
    const int piece = behind.at(key(skin.faces[f]));
    std::array<int, 3> face{};
    for (int k = 0; k < 3; ++k) {
      const int v = skin.faces[f][k];
      const auto [found, fresh] = local.emplace(std::pair<int, int>(piece, v), static_cast<int>(skin_.vertex.size()));
      if (fresh) {
        skin_.vertex.push_back(v);
        skin_.piece.push_back(piece);
        skin_.rest.push_back(where[v]);
        skin_.temperature.push_back(warm[v]);
      }
      face[k] = found->second;
    }
    skin_.faces.push_back(face);
    skin_.facePiece.push_back(piece);
    skin_.crack.push_back(skin.crack[f]);
  }
  debris_ = std::make_unique<DebrisDynamics>(std::move(spec));
  phase_ = Phase::Debris;
}

json SolidProcess::surfaceJson(bool stress) const {
  json vertices = json::array(), faces = json::array(), crack = json::array(), kelvin = json::array(), pressure = json::array();
  if (phase_ == Phase::Debris) {
    const auto& poses = debris_->poses();
    for (std::size_t i = 0; i < skin_.rest.size(); ++i) {
      const auto& pose = poses[skin_.piece[i]];
      const V r = sub(skin_.rest[i], pose.restCentre), u{pose.rotation[1], pose.rotation[2], pose.rotation[3]};
      const V t = scale(cross(u, r), 2.0);
      vertices.push_back(place(add(pose.centre, add(add(r, scale(t, pose.rotation[0])), cross(u, t)))));
      kelvin.push_back(rounded(skin_.temperature[i], 0.1));
    }
    for (std::size_t f = 0; f < skin_.faces.size(); ++f) {
      faces.push_back(skin_.faces[f]);
      crack.push_back(skin_.crack[f]);
    }
  } else {
    const auto skin = solid_->boundary();
    const auto where = solid_->positions();
    const auto warm = solid_->temperatures();
    const auto tension = stress ? solid_->principalStress() : std::vector<double>();
    std::vector<int> local(where.size(), -1);
    for (std::size_t f = 0; f < skin.faces.size(); ++f) {
      std::array<int, 3> face{};
      for (int k = 0; k < 3; ++k) {
        int& id = local[skin.faces[f][k]];
        if (id < 0) {
          id = static_cast<int>(vertices.size());
          const int v = skin.faces[f][k];
          vertices.push_back(place(where[v]));
          kelvin.push_back(rounded(warm[v], 0.1));
          if (stress) pressure.push_back(rounded(tension[v] * 1e-6, 0.01));
        }
        face[k] = id;
      }
      faces.push_back(face);
      crack.push_back(skin.crack[f]);
    }
  }
  json out{{"vertices_mm", std::move(vertices)}, {"faces", std::move(faces)}, {"crack", std::move(crack)}, {"temperature_k", std::move(kelvin)}};
  if (!pressure.empty()) out["principal_stress_mpa"] = std::move(pressure);
  return out;
}

// The pressures of this call: a surface that is not named, or a call without `loads`, has none.
void SolidProcess::setPressure(const json& r) {
  std::vector<SurfacePressure> loads;
  if (r.contains("loads"))
    for (const auto& x : r.at("loads")) {
      if (!x.contains("pressure_mpa")) refuse("a load needs pressure_mpa");
      const auto& p = x.at("pressure_mpa");
      loads.push_back({x.value("surface", std::string()), p.is_number() ? std::vector<double>{p.get<double>()} : numbers(p, "pressure_mpa")});
      for (double& v : loads.back().pressurePa) v *= 1e6;
    }
  if (loads.empty() && !pressed_) return;
  solid_->setPressure(loads);
  pressed_ = true;
}

json SolidProcess::advance(const json& r) {
  // The observation interval: one number, or one per phase.
  auto interval = [&](const char* phase) {
    const auto& v = r.at("dt_s");
    const double dt = v.is_object() ? number(v, phase) : v.is_number() ? v.get<double>() : -1.0;
    if (!(dt > 0) || !std::isfinite(dt)) refuse(std::string("dt_s needs a positive number for the ") + phase + " phase");
    return dt;
  };
  json out;
  double advanced = 0;
  bool changed = false;
  if (solid_ && phase_ == Phase::Intact && r.contains("flaw_depth_um") && r.at("flaw_depth_um").is_array()) {
    auto flaws = numbers(r.at("flaw_depth_um"), "flaw_depth_um");
    for (double& a : flaws) a *= 1e-6;
    solid_->setFlaws(std::move(flaws));
  }
  if (r.at("dt_s").is_number() && r.at("dt_s").get<double>() == 0.0) {
    // Look without advancing. A pressure would have nothing to act over: say so rather than drop it.
    if (r.contains("loads") && !r.at("loads").empty()) refuse("loads need a dt_s above 0 to act over");
  } else if (phase_ == Phase::Intact) {
    advanced = interval("intact");
    std::vector<SurfaceExchange> exchanges;
    if (r.contains("exchanges"))
      for (const auto& x : r.at("exchanges")) {
        auto values = [&](const char* key) {
          if (!x.contains(key)) refuse(std::string("an exchange needs ") + key);
          return x.at(key).is_number() ? std::vector<double>{x.at(key).get<double>()} : numbers(x.at(key), key);
        };
        exchanges.push_back({x.value("surface", std::string()), values("film_w_m2k"), values("ambient_k")});
      }
    setPressure(r);
    const auto heat = solid_->heat(advanced, exchanges);
    const auto solve = solid_->equilibrate();
    if (!solve.converged) throw std::runtime_error("the static stress did not converge");
    const auto worst = solid_->failure();
    json in = json::array();
    for (double q : heat.heatInJ) in.push_back(q);
    const auto warm = solid_->temperatures();
    const auto [cold, hot] = std::minmax_element(warm.begin(), warm.end());
    out["heat_in_j"] = std::move(in);
    out["stored_j"] = heat.storedJ;
    out["temperature_min_k"] = *cold;
    out["temperature_max_k"] = *hot;
    out["failure_index"] = worst.index;
    out["principal_stress_mpa"] = worst.stressPa * 1e-6;
    if (worst.vertex >= 0) out["weakest_mm"] = place(solid_->positions()[worst.vertex]);
    if (worst.index >= 1.0) {
      broke_ = worst;
      brokeAt_ = solid_->positions()[worst.vertex];
      solid_->beginFracture();
      phase_ = Phase::Fracturing;
      changed = true;
    } else {
      out["relaxed_fraction"] = solid_->relax(advanced);
    }
  } else if (phase_ == Phase::Fracturing) {
    advanced = interval("fracturing");
    setPressure(r);
    last_ = solid_->fracture(advanced);
    const double shear = std::sqrt(solid_->spec().youngModulusPa / (2.0 * (1.0 + solid_->spec().poissonRatio) * solid_->spec().densityKgM3));
    if (last_.sinceLastCutS > size_ / shear || last_.timeS > 20.0 * size_ / shear) {
      beginDebris();
      changed = true;
    }
  } else {
    advanced = interval("debris");
    const int steps = std::max(1, static_cast<int>(std::ceil(advanced / 5e-4 - 1e-9)));
    debris_->step(advanced / steps, steps);
  }
  timeS_ += advanced;
  static constexpr const char* kNames[] = {"intact", "fracturing", "debris"};
  out["phase"] = kNames[static_cast<int>(phase_)];
  out["phase_changed"] = changed;
  out["advanced_s"] = advanced;
  out["time_s"] = timeS_;
  if (phase_ != Phase::Intact) {
    out["failure"] = {{"position_mm", place(brokeAt_)}, {"stress_mpa", broke_.stressPa * 1e-6}, {"strength_mpa", broke_.strengthPa * 1e-6}};
    out["fracture"] = {{"time_s", last_.timeS}, {"cuts", last_.cuts}, {"cracks_started", last_.nucleations}, {"pieces", last_.fragments},
                       {"stored_j", last_.initialElasticJ}, {"elastic_j", last_.elasticJ}, {"kinetic_j", last_.kineticJ},
                       {"cohesion_j", last_.cohesionJ}, {"contact_j", last_.contactJ}, {"damping_j", last_.dampingJ},
                       {"surface_j", last_.surfaceEnergyJ}, {"crack_area_cm2", last_.crackAreaM2 * 1e4}, {"max_speed_m_s", last_.maxSpeedMS}};
    if (pressed_) {
      json swept = json::object();
      for (std::size_t s = 0; s < last_.sweptM3.size(); ++s)
        if (last_.sweptM3[s] != 0) swept[solid_->spec().surfaces[s].name] = last_.sweptM3[s] * 1e6;
      out["fracture"]["pressure_work_j"] = last_.pressureJ;
      out["fracture"]["swept_cm3"] = std::move(swept);
    }
  }
  if (phase_ == Phase::Debris) {
    out["pieces"] = pieces_;
    out["largest_piece"] = largest_;
    out["debris"] = {{"time_s", debris_->timeS()}, {"kinetic_j", debris_->kineticJ()}};
  }
  if (r.contains("report"))
    for (const auto& what : r.at("report")) {
      const std::string name = what.is_string() ? what.get<std::string>() : std::string();
      if (name == "surface") out["surface"] = surfaceJson(true);
      else if (name == "liquid") {
        json where = json::array();
        if (phase_ == Phase::Debris)
          for (std::size_t i = firstLiquid_; i < debris_->positions().size(); ++i) where.push_back(place(debris_->positions()[i]));
        else
          for (const auto& x : liquid_) where.push_back(place(x));
        out["liquid_mm"] = std::move(where);
      } else if (name == "vertices") {
        json temperature = json::array(), stress = json::array(), least = json::array();
        for (double t : solid_->temperatures()) temperature.push_back(t);
        for (double t : solid_->principalStress()) stress.push_back(t * 1e-6);
        for (double t : solid_->principalStress(true)) least.push_back(t * 1e-6);
        out["vertices"] = {{"temperature_k", std::move(temperature)}, {"principal_stress_mpa", std::move(stress)},
                           {"least_principal_stress_mpa", std::move(least)}};
      } else {
        refuse("unknown report '" + name + "' (surface, liquid, vertices)");
      }
    }
  return out;
}

}  // namespace trech::solid
