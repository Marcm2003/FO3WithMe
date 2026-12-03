#include "fo3coop/game_files.h"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#else
#include <cstdlib>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "fo3coop/crc32.h"

namespace fs = std::filesystem;

namespace fo3coop::files {

#ifdef _WIN32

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

#else

std::string narrow(const std::wstring& w) {
  std::string out;
  out.reserve(w.size());
  for (wchar_t ch : w) {
    const auto cp = static_cast<uint32_t>(ch);
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

std::wstring widen(const std::string& s) {
  std::wstring out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<uint8_t>(s[i]);
    uint32_t cp = c;
    if ((c & 0x80) == 0) {
      ++i;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
      cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3F);
      i += 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
      cp = ((c & 0x0F) << 12) | ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) | (static_cast<uint8_t>(s[i + 2]) & 0x3F);
      i += 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
      cp = ((c & 0x07) << 18) | ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) |
           ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) | (static_cast<uint8_t>(s[i + 3]) & 0x3F);
      i += 4;
    } else {
      ++i;
    }
    out.push_back(static_cast<wchar_t>(cp));
  }
  return out;
}

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string{};
}

#endif

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

void parseLibraryFoldersVdf(const fs::path& vdfPath, std::vector<fs::path>& roots) {
  std::ifstream vdf(vdfPath);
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
#ifdef _WIN32
    roots.push_back(fs::path(widen(unescaped)));
#else
    roots.push_back(fs::path(unescaped));
#endif
  }
}

#ifdef _WIN32

fs::path knownFolder(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  fs::path out;
  if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) out = p;
  CoTaskMemFree(p);
  return out;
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
  parseLibraryFoldersVdf(base / "steamapps" / "libraryfolders.vdf", roots);
  return roots;
}

fs::path executableDir() {
  wchar_t buf[MAX_PATH * 2] = {};
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
  if (n == 0 || n >= MAX_PATH * 2) return {};
  return fs::path(buf).parent_path();
}

#else

std::vector<fs::path> steamLibraries() {
  std::vector<fs::path> roots;
  const std::string home = env("HOME");
  if (home.empty()) return roots;
  const fs::path h(home);
  const fs::path candidates[] = {
      h / ".local" / "share" / "Steam",
      h / ".steam" / "steam",
      h / ".var" / "app" / "com.valvesoftware.Steam" / ".local" / "share" / "Steam",
  };
  std::error_code ec;
  for (const auto& base : candidates) {
    if (!fs::exists(base / "steamapps", ec)) continue;
    roots.push_back(base);
    parseLibraryFoldersVdf(base / "steamapps" / "libraryfolders.vdf", roots);
  }
  return roots;
}

std::optional<fs::path> findProtonPrefix() {
  std::error_code ec;
  if (auto compat = env("STEAM_COMPAT_DATA_PATH"); !compat.empty()) {
    const fs::path pfx = fs::path(compat) / "pfx";
    if (fs::exists(pfx / "drive_c", ec)) return pfx;
  }
  for (const auto& lib : steamLibraries()) {
    for (const char* appId : {"22370", "22300"}) {
      const fs::path pfx = lib / "steamapps" / "compatdata" / appId / "pfx";
      if (fs::exists(pfx / "drive_c", ec)) return pfx;
    }
  }
  return std::nullopt;
}

struct Sha1State {
  uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
  uint64_t totalBytes = 0;
  uint8_t buf[64] = {};
  size_t bufLen = 0;

  static uint32_t rol(uint32_t v, unsigned bits) { return (v << bits) | (v >> (32u - bits)); }

  void processBlock(const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) | (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(block[i * 4 + 2]) << 8) | static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
      uint32_t f = 0, k = 0;
      if (i < 20) {
        f = (b & c) | ((~b) & d);
        k = 0x5A827999u;
      } else if (i < 40) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1u;
      } else if (i < 60) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDCu;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6u;
      }
      const uint32_t tmp = rol(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = rol(b, 30);
      b = a;
      a = tmp;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
  }

  void update(const uint8_t* data, size_t len) {
    totalBytes += len;
    while (len > 0) {
      const size_t take = std::min(len, 64 - bufLen);
      std::memcpy(buf + bufLen, data, take);
      bufLen += take;
      data += take;
      len -= take;
      if (bufLen == 64) {
        processBlock(buf);
        bufLen = 0;
      }
    }
  }

  std::array<uint8_t, 20> finish() {
    const uint64_t totalBits = totalBytes * 8u;
    const uint8_t pad80 = 0x80;
    update(&pad80, 1);
    const uint8_t zero = 0;
    while (bufLen != 56) update(&zero, 1);
    uint8_t lenBe[8];
    for (int i = 0; i < 8; ++i) lenBe[i] = static_cast<uint8_t>((totalBits >> ((7 - i) * 8)) & 0xFFu);
    update(lenBe, 8);
    std::array<uint8_t, 20> out{};
    for (int i = 0; i < 5; ++i) {
      out[i * 4] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
      out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
      out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
      out[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
    }
    return out;
  }
};

#endif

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

#ifdef _WIN32
fs::path documentsDir() { return knownFolder(FOLDERID_Documents); }
fs::path myGamesDir() { return documentsDir() / "My Games" / "Fallout3"; }
fs::path coopDir() { return myGamesDir() / "FO3Coop"; }
fs::path localFallout3Dir() { return knownFolder(FOLDERID_LocalAppData) / "Fallout3"; }
#else
fs::path documentsDir() {
  if (auto pfx = findProtonPrefix()) return *pfx / "drive_c" / "users" / "steamuser" / "Documents";
  if (auto xdg = env("XDG_DATA_HOME"); !xdg.empty()) return fs::path(xdg);
  if (auto home = env("HOME"); !home.empty()) return fs::path(home) / ".local" / "share";
  return fs::current_path();
}
fs::path myGamesDir() {
  if (auto pfx = findProtonPrefix()) return *pfx / "drive_c" / "users" / "steamuser" / "Documents" / "My Games" / "Fallout3";
  return documentsDir() / "fo3coop";
}
fs::path coopDir() {
  if (auto pfx = findProtonPrefix()) return *pfx / "drive_c" / "users" / "steamuser" / "Documents" / "My Games" / "Fallout3" / "FO3Coop";
  return documentsDir() / "fo3coop";
}
fs::path localFallout3Dir() {
  if (auto pfx = findProtonPrefix()) return *pfx / "drive_c" / "users" / "steamuser" / "AppData" / "Local" / "Fallout3";
  return coopDir();
}
#endif

std::optional<fs::path> findGameDir() {
  if (auto e = env("FO3COOP_GAME_DIR"); !e.empty()) {
#ifdef _WIN32
    const fs::path p(widen(e));
#else
    const fs::path p(e);
#endif
    if (hasExe(p)) return p;
  }
  for (const auto& lib : steamLibraries()) {
    for (const char* name : {"Fallout 3 goty", "Fallout 3"}) {
      const fs::path dir = lib / "steamapps" / "common" / name;
      if (hasExe(dir)) return dir;
    }
  }
#ifdef _WIN32
  if (auto p = regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Bethesda Softworks\\Fallout3", L"Installed Path"); p && hasExe(*p))
    return fs::path(*p);
  // Proton / Vortex / portable fallback: walk up from the launcher directory (e.g. Data\FO3WithMe\)
  // and check the current working directory.
  if (fs::path probe = executableDir(); !probe.empty()) {
    for (int i = 0; i < 4; ++i) {
      if (hasExe(probe)) return probe;
      if (!probe.has_parent_path() || probe == probe.parent_path()) break;
      probe = probe.parent_path();
    }
  }
  std::error_code ec;
  if (const fs::path cwd = fs::current_path(ec); !ec && hasExe(cwd)) return cwd;
#endif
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
#ifdef _WIN32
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
#else
  Sha1State st;
  std::vector<char> buf(1 << 20);
  while (f) {
    f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const auto n = static_cast<size_t>(f.gcount());
    if (n > 0) st.update(reinterpret_cast<const uint8_t*>(buf.data()), n);
  }
  const auto digest = st.finish();
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(40);
  for (uint8_t b : digest) {
    out += hex[b >> 4];
    out += hex[b & 15];
  }
  return out;
#endif
}

const std::vector<std::string>& vanillaMasters() { return officialMasters(); }

std::vector<std::string> activePlugins(const fs::path& gameDir, std::string* error) {
  const fs::path data = gameDir / "Data";
  std::vector<std::string> names = {"Fallout3.esm"};
  std::ifstream txt(localFallout3Dir() / "plugins.txt");
  if (!txt && error) *error = "plugins.txt not found in Fallout3 AppData (start the game once from Steam)";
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
#ifdef _WIN32
    const fs::path p = data / widen(n);
#else
    const fs::path p = data / n;
#endif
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
#ifdef _WIN32
    const fs::path pluginPath = gameDir / "Data" / widen(name);
#else
    const fs::path pluginPath = gameDir / "Data" / name;
#endif
    if (!crc32File(pluginPath, f.crc, f.size)) {
      if (error) *error = "cannot read Data/" + name;
      return std::nullopt;
    }
    p.plugins.push_back(std::move(f));
  }
  return p;
}

}  // namespace fo3coop::files
