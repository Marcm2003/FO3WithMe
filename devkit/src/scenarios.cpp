#include "scenarios.h"

#include <cstdlib>
#include <fstream>

namespace dk {

static std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<Scenario> loadScenarios(const std::filesystem::path& file, std::vector<std::string>& problems) {
  std::vector<Scenario> out;
  std::ifstream in(file);
  if (!in) problems.push_back("cannot read " + file.string());
  int number = 0;
  for (std::string raw; std::getline(in, raw);) {
    ++number;
    const std::string line = trim(raw);
    if (line.empty() || line[0] == '#') continue;
    if (line.front() == '[' && line.back() == ']') {
      out.push_back({line.substr(1, line.size() - 2), {}, {}});
      continue;
    }
    const size_t colon = line.find(':');
    const std::string key = trim(line.substr(0, colon));
    const std::string value = colon == std::string::npos ? "" : trim(line.substr(colon + 1));
    using T = ScenarioStep::Target;
    if (out.empty() || value.empty()) problems.push_back("scenarios, line " + std::to_string(number) + ": " + line);
    else if (key == "about") out.back().about = value;
    else if (key == "all") out.back().steps.push_back({T::All, value});
    else if (key == "host") out.back().steps.push_back({T::Host, value});
    else if (key == "guests") out.back().steps.push_back({T::Guests, value});
    else if (key == "wait") out.back().steps.push_back({T::Wait, {}, static_cast<float>(std::atof(value.c_str()))});
    else problems.push_back("scenarios, line " + std::to_string(number) + ": unknown \"" + key + "\"");
  }
  return out;
}

}  // namespace dk
