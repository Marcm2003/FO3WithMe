#include "fo3coop/game_files.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>

#include "fo3coop/crc32.h"

namespace fs = std::filesystem;

namespace fo3coop::files {

std::string narrow(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::string env(const char* name) {
  wchar_t buf[1024];
  const DWORD n = GetEnvironmentVariableW(widen(name).c_str(), buf, 1024);
  if (n == 0 || n >= 1024) return {};
  return narrow(std::wstring(buf, n));
}

namespace {

fs::path knownFolder(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  fs::path out;
  if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = p;
  CoTaskMemFree(p);
  return out;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::optional<std::wstring> regString(HKEY root, const wchar_t* key, const wchar_t* value) {
  wchar_t buf[MAX_PATH * 2];
  DWORD size = sizeof buf;
  if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return std::nullopt;
  return std::wstring(buf);
}

// Steam library roots from libraryfolders.vdf ("path"  "C:\\Games\\Steam").
std::vector<fs::path> steamLibraries() {
  std::vector<fs::path> roots;
  auto steam = regString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
  if (!steam) steam = regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
  if (!steam) return roots;
  const fs::path base = fs::path(*steam).make_preferred();
  roots.push_back(base);
  std::ifstream vdf(base / "steamapps" / "libraryfolders.vdf");
  std::string line;
  while (std::getline(vdf, line)) {
    const auto key = line.find("\"path\"");
    if (key == std::string::npos) continue;
    const auto a = line.find('"', key + 6);
    const auto b = line.rfind('"');
    if (a == std::string::npos || b <= a) continue;
    std::string p = line.substr(a + 1, b - a - 1);
    std::string unescaped;
    for (size_t i = 0; i < p.size(); ++i) {
      if (p[i] == '\\' && i + 1 < p.size() && p[i + 1] == '\\') ++i;
      unescaped += p[i];
    }
    roots.push_back(fs::path(widen(unescaped)));
  }
  return roots;
}

bool hasExe(const fs::path& dir) {
  std::error_code ec;
  return fs::exists(dir / "Fallout3.exe", ec);
}

// TES4 record header: "TES4", u32 data size, u32 flags; flag 0x1 = master file.
bool isMasterFile(const fs::path& file) {
  std::ifstream f(file, std::ios::binary);
  char head[12] = {};
  if (!f.read(head, sizeof head) || std::memcmp(head, "TES4", 4) != 0) return false;
  uint32_t flags = 0;
  std::memcpy(&flags, head + 8, 4);
  return (flags & 1) != 0;
}

}  // namespace

fs::path documentsDir() { return knownFolder(FOLDERID_Documents); }
fs::path myGamesDir() { return documentsDir() / "My Games" / "Fallout3"; }
fs::path coopDir() { return myGamesDir() / "FO3Coop"; }
fs::path localFallout3Dir() { return knownFolder(FOLDERID_LocalAppData) / "Fallout3"; }

std::optional<fs::path> findGameDir() {
  if (auto e = env("FO3COOP_GAME_DIR"); !e.empty() && hasExe(widen(e))) return fs::path(widen(e));
  for (const auto& lib : steamLibraries()) {
    for (const wchar_t* name : {L"Fallout 3 goty", L"Fallout 3"}) {
      const fs::path dir = lib / "steamapps" / "common" / name;
      if (hasExe(dir)) return dir;
    }
  }
  if (auto p = regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Bethesda Softworks\\Fallout3", L"Installed Path"); p && hasExe(*p))
    return fs::path(*p);
  return std::nullopt;
}

bool crc32File(const fs::path& file, uint32_t& crc, uint32_t& size) {
  std::ifstream f(file, std::ios::binary);
  if (!f) return false;
  std::vector<char> buf(1 << 20);
  uint32_t c = 0;
  uint64_t total = 0;
  while (f) {
    f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const auto n = static_cast<size_t>(f.gcount());
    c = crc32(buf.data(), n, c);
    total += n;
  }
  crc = c;
  size = static_cast<uint32_t>(total);
  return true;
}

std::string sha1File(const fs::path& file) {
  std::ifstream f(file, std::ios::binary);
  if (!f) return {};
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) != 0) return {};
  std::string out;
  if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
    std::vector<char> buf(1 << 20);
    bool ok = true;
    while (f && ok) {
      f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
      ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(buf.data()), static_cast<ULONG>(f.gcount()), 0) == 0;
    }
    UCHAR digest[20];
    if (ok && BCryptFinishHash(hash, digest, sizeof digest, 0) == 0) {
      static const char* hex = "0123456789ABCDEF";
      for (UCHAR b : digest) {
        out += hex[b >> 4];
        out += hex[b & 15];
      }
    }
    BCryptDestroyHash(hash);
  }
  BCryptCloseAlgorithmProvider(alg, 0);
  return out;
}

const std::vector<std::string>& vanillaMasters() {
  static const std::vector<std::string> v = {"Fallout3.esm", "Anchorage.esm", "ThePitt.esm", "BrokenSteel.esm", "PointLookout.esm", "Zeta.esm"};
  return v;
}

std::vector<std::string> activePlugins(const fs::path& gameDir, std::string* error) {
  const fs::path data = gameDir / "Data";
  std::vector<std::string> names = {"Fallout3.esm"};
  std::ifstream txt(localFallout3Dir() / "plugins.txt");
  if (!txt && error) *error = "plugins.txt not found in %LOCALAPPDATA%\\Fallout3 (start the game once from Steam)";
  std::string line;
  while (std::getline(txt, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    if (std::none_of(names.begin(), names.end(), [&](const std::string& n) { return lower(n) == lower(line); })) names.push_back(line);
  }

  struct Entry {
    std::string name;
    bool master;
    fs::file_time_type mtime;
  };
  std::vector<Entry> entries;
  for (const auto& n : names) {
    const fs::path p = data / widen(n);
    std::error_code ec;
    if (!fs::exists(p, ec)) continue;
    entries.push_back({n, isMasterFile(p), fs::last_write_time(p, ec)});
  }
  // Ties on the timestamp fall back to the name, so equal stamps at least sort the same everywhere;
  // `doctor` still flags them, because the engine's own tie-break is not ours to assume.
  std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
    if (a.master != b.master) return a.master;
    if (a.mtime != b.mtime) return a.mtime < b.mtime;
    return lower(a.name) < lower(b.name);
  });
  std::vector<std::string> out;
  for (auto& e : entries) out.push_back(std::move(e.name));
  return out;
}

std::optional<CompatProfile> buildCompatProfile(const fs::path& gameDir, uint32_t foseVersion, std::string* error) {
  CompatProfile p;
  p.foseVersion = foseVersion;
  if (!crc32File(gameDir / "Fallout3.exe", p.exeCrc, p.exeSize)) {
    if (error) *error = "cannot read Fallout3.exe";
    return std::nullopt;
  }
  for (const auto& name : activePlugins(gameDir, error)) {
    PluginFile f{name, 0, 0};
    if (!crc32File(gameDir / "Data" / widen(name), f.crc, f.size)) {
      if (error) *error = "cannot read Data\\" + name;
      return std::nullopt;
    }
    p.plugins.push_back(std::move(f));
  }
  return p;
}

}  // namespace fo3coop::files
