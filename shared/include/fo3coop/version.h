#pragma once
#include <cstdint>

namespace fo3coop {

// Bump on ANY change to what goes on the wire. Mismatched versions are refused at the handshake.
inline constexpr uint16_t kProtocolVersion = 13;  // 13: downed players (PlayerState kDowned), ActorDead carries where it fell, PropMotion
inline constexpr const char* kModVersion = FO3COOP_VERSION;

inline constexpr uint16_t kDefaultPort = 7850;
inline constexpr uint8_t kMaxPlayers = 8;

// Keep ENet datagrams under 1200 bytes so UDP relays and VPNs never fragment packets twice.
inline constexpr uint32_t kMtu = 1200;
inline constexpr uint32_t kSnapshotChunk = 1024;
inline constexpr uint32_t kMaxSnapshotBytes = 64u << 20;
inline constexpr uint32_t kMaxEventPayload = 4096;
inline constexpr uint32_t kMaxRecordBytes = 256u << 10;

// FOSE hands plugins the runtime as MAKE_FALLOUT_VERSION(1, 7, 3) and its own version the same way.
inline constexpr uint32_t kRuntime_1_7_0_3 = 0x01070030;
inline constexpr uint32_t kFoseMinVersion = 0x01030020;  // FOSE 1.3 beta 2

// Fallout3.exe SHA-1 (from c6-dev/FalloutAnniversaryPatcher, code/Patcher.cpp).
inline constexpr const char* kExeSha1Patched = "2E57141A77A5AEE21518755EB32245663036EEF4";
inline constexpr const char* kExeSha1Steam1704 = "6D09781426A5C61AED59ADDEC130A8009849E3C7";
inline constexpr const char* kExeSha1Gog1703 = "FEB875F0EEC87D2D4854C56DD9CF1F75EC07A3B3";

}  // namespace fo3coop
