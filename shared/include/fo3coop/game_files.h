#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "fo3coop/compat.h"

// Where Fallout 3 and its files live on this PC, and what they are.
namespace fo3coop::files {

std::string narrow(const std::wstring& w);
std::wstring widen(const std::string& s);
// Value of an environment variable, empty when unset.
std::string env(const char* name);

std::filesystem::path documentsDir();
// Documents\My Games\Fallout3
std::filesystem::path myGamesDir();
// Documents\My Games\Fallout3\FO3Coop — our logs, worlds and character records.
std::filesystem::path coopDir();
// %LOCALAPPDATA%\Fallout3 — plugins.txt lives here.
std::filesystem::path localFallout3Dir();

// FO3COOP_GAME_DIR, then every Steam library, then Bethesda's registry key.
std::optional<std::filesystem::path> findGameDir();

bool crc32File(const std::filesystem::path& file, uint32_t& crc, uint32_t& size);
// SHA-1 as upper-case hex; empty if the file can't be read.
std::string sha1File(const std::filesystem::path& file);

// Active plugins in the order the engine loads them: plugins.txt entries (plus Fallout3.esm)
// that exist in Data\, masters (TES4 header flag) first, then by modification time.
std::vector<std::string> activePlugins(const std::filesystem::path& gameDir, std::string* error);

// The vanilla masters in release order — what `doctor --fix` stamps onto their timestamps so every
// PC loads them the same way.
const std::vector<std::string>& vanillaMasters();

std::optional<CompatProfile> buildCompatProfile(const std::filesystem::path& gameDir, uint32_t foseVersion, std::string* error);

}  // namespace fo3coop::files
