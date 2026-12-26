#include "TemporaryDirectory.hpp"

// The learned refractive index (atomic_refraction_v1): the engine must evaluate the committed model as
// the Python that trained it does, say how wrong it may be, and refuse what it cannot judge.

#include "trech/ml/OpticsSurrogate.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

int failures = 0;

void expect(bool condition, const std::string& message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message.c_str());
    ++failures;
  }
}

using Fractions = std::vector<std::pair<std::string, double>>;

std::string write(const nlohmann::json& model, const std::string& name) {
  static const trech::test::TemporaryDirectory directory;
  const std::string path = (directory.path() / name).string();
  std::ofstream(path) << model.dump();
  return path;
}

}  // namespace

int main() {
  const std::string committed = std::string(TRECH_SOURCE_DIR) + "/data/optics_refraction.json";
  trech::ml::OpticsSurrogate surrogate;
  expect(surrogate.load(committed), "the committed model loads: " + surrogate.note());
  expect(surrogate.loaded() && surrogate.refractionModel(), "it is a refraction model");
  if (failures) return 1;

  // Values from scripts/refraction_model.py on the same file. n-pentane is not in its training set.
  struct Case { const char* name; Fractions fractions; double density, n, error; };
  const std::vector<Case> cases = {
      {"n-pentane", {{"C", 0.832356}, {"H", 0.167644}}, 0.6262, 1.3508064829950202, 0.013783361665664334},
      {"dry air", {{"N", 0.755268}, {"O", 0.231781}, {"Ar", 0.012827}, {"C", 0.000124}}, 0.001205,
       1.000292162760315, 2.7654814492206966e-05},
      {"water at half density", {{"H", 0.111898}, {"O", 0.888102}}, 0.5, 1.159294314554856,
       0.011983166621564992}};
  for (const auto& c : cases) {
    const auto p = surrogate.predictIndex(c.fractions, c.density);
    expect(p.usable, std::string(c.name) + " is usable: " + p.reason);
    expect(std::abs(p.refractiveIndex - c.n) < 1e-9 && std::abs(p.standardError - c.error) < 1e-9,
           std::string(c.name) + " matches the trainer");
  }
  const auto pentane = surrogate.predictIndex(cases[0].fractions, cases[0].density);
  expect(std::abs(pentane.refractiveIndex - 1.3575) < 2 * pentane.standardError,
         "n-pentane's measured index lies within two standard errors");
  Fractions reversed(cases[0].fractions.rbegin(), cases[0].fractions.rend());
  for (auto& part : reversed) part.second *= 0.5;
  expect(std::abs(surrogate.predictIndex(reversed, 0.6262).refractiveIndex - pentane.refractiveIndex) < 1e-12,
         "neither the order nor the scale of the mass fractions matters");

  const auto iron = surrogate.predictIndex({{"Fe", 0.7}, {"O", 0.3}}, 5.2);
  expect(!iron.usable && iron.reason.find("Fe") != std::string::npos, "an element without data is refused by name");
  expect(!surrogate.predictIndex({}, 1.0).usable, "an empty composition is refused");
  expect(!surrogate.predictIndex(cases[0].fractions, 0.0).usable, "a material without density is refused");

  // Trained on two hydrocarbons only, the model must not claim to know a fluoride.
  nlohmann::json file = nlohmann::json::parse(std::ifstream(committed));
  auto narrow = file;
  narrow["materials"] = nlohmann::json::array();
  for (const auto& m : file["materials"]) {
    if (m["name"] == "hexane" || m["name"] == "benzene") narrow["materials"].push_back(m);
  }
  trech::ml::OpticsSurrogate small;
  expect(small.load(write(narrow, "narrow.json")) && small.refractionModel()->materialCount() == 2,
         "a two-material model loads");
  const auto unseen = small.predictIndex({{"Li", 0.268}, {"F", 0.732}}, 2.635);
  expect(!unseen.usable && unseen.standardError > 0.2, "elements it never saw make its error too large to use");
  expect(small.predictIndex(cases[0].fractions, 0.6262).usable, "a hydrocarbon stays usable");

  // The vector interface of the older models has nothing to say here, and they state no error.
  std::array<float, 3> out{};
  expect(!surrogate.predict(std::vector<float>(trech::ml::OpticsSurrogate::kInputFeatureCount, 0.0f), &out),
         "a refraction model does not answer predict()");
  trech::ml::OpticsSurrogate ridge;
  expect(ridge.load(std::string(TRECH_SOURCE_DIR) + "/data/optics_surrogate_ridge.json") &&
         !ridge.refractionModel() && !ridge.predictIndex(cases[0].fractions, 0.6262).usable,
         "the ridge does not answer predictIndex()");

  // Broken files fail to load and leave nothing behind.
  const auto refuses = [&](const char* what, auto change) {
    auto broken = file;
    change(broken);
    trech::ml::OpticsSurrogate model;
    model.load(committed);
    expect(!model.load(write(broken, "broken.json")) && !model.loaded() && !model.refractionModel() &&
           model.contentSha256().empty() && !model.note().empty(), std::string("refused: ") + what);
  };
  refuses("no materials", [](auto& f) { f["materials"] = nlohmann::json::array(); });
  refuses("a missing kernel", [](auto& f) { f.erase("kernel"); });
  refuses("zero noise", [](auto& f) { f["noise"] = 0.0; });
  refuses("an element without a mass", [](auto& f) { f["atomic_masses"].erase(0); });
  refuses("a short composition", [](auto& f) { f["materials"][0]["mass_fractions"].erase(0); });

  if (failures) {
    std::fprintf(stderr, "test_refraction_model: %d check(s) failed\n", failures);
    return 1;
  }
  std::printf("test_refraction_model: all checks passed\n");
  return 0;
}
