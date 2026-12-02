#pragma once
#include <cstdint>

// The part of FOSE 1.3 beta 2's plugin ABI we use, laid out exactly like its PluginAPI.h
// (src/fose/fose/PluginAPI.h). FOSE's own headers are not vendored; see docs/RE-NOTES.md.
namespace fose {

using PluginHandle = uint32_t;
inline constexpr PluginHandle kPluginHandle_Invalid = 0xFFFFFFFF;

enum : uint32_t {
  kInterface_Console = 0,
  kInterface_Serialization = 1,
  kInterface_StringVar = 2,
  kInterface_IO = 3,
  kInterface_Messaging = 4,
  kInterface_CommandTable = 5,
};

struct CommandInfo;

struct FOSEInterface {
  uint32_t foseVersion;
  uint32_t runtimeVersion;
  uint32_t editorVersion;
  uint32_t isEditor;
  bool (*RegisterCommand)(CommandInfo* info);
  void (*SetOpcodeBase)(uint32_t opcode);
  void* (*QueryInterface)(uint32_t id);
  PluginHandle (*GetPluginHandle)();
  bool (*RegisterTypedCommand)(CommandInfo* info, uint32_t returnType);
  const char* (*GetRuntimeDirectory)();
  uint32_t isNogore;
};

struct PluginInfo {
  enum { kInfoVersion = 1 };
  uint32_t infoVersion;
  const char* name;
  uint32_t version;
};

struct FOSEMessagingInterface {
  struct Message {
    const char* sender;
    uint32_t type;
    uint32_t dataLen;
    void* data;
  };
  using EventCallback = void (*)(Message* msg);

  enum { kVersion = 3 };
  enum : uint32_t {
    kMessage_PostLoad = 0,
    kMessage_ExitGame,
    kMessage_ExitToMainMenu,
    kMessage_LoadGame,
    kMessage_SaveGame,
    kMessage_Precompile,
    kMessage_PreLoadGame,
    kMessage_ExitGame_Console,
    kMessage_PostLoadGame,  // declared but never sent by FOSE 1.3b2 (nor PreLoadGame): use LoadGame
    kMessage_PostPostLoad,
    kMessage_RuntimeScriptError,
    kMessage_DeleteGame,
    kMessage_RenameGame,
    kMessage_RenameNewGame,
    kMessage_NewGame,
    kMessage_DeleteGameName,
    kMessage_RenameGameName,
    kMessage_RenameNewGameName,
  };

  uint32_t version;
  bool (*RegisterListener)(PluginHandle listener, const char* sender, EventCallback handler);
  bool (*Dispatch)(PluginHandle sender, uint32_t messageType, void* data, uint32_t dataLen, const char* receiver);
};

struct FOSEConsoleInterface {
  enum { kVersion = 1 };
  uint32_t version;
  void (*RunScriptLine)(const char* buf);
};

}  // namespace fose
