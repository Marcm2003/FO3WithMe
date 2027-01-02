#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace dk {

struct ScenarioStep {
  enum class Target { All, Host, Guests, Wait } target;
  std::string command;
  float seconds = 0;
};

struct Scenario {
  std::string name, about;
  std::vector<ScenarioStep> steps;
};

// Format: devkit/scenarios.txt. Lines it cannot read are reported in `problems`.
std::vector<Scenario> loadScenarios(const std::filesystem::path& file, std::vector<std::string>& problems);

}  // namespace dk
