# Reverse-engineering notes — Fallout3.exe 1.7.0.3

Every address the plugin uses is listed here with its source. "FOSE" means it comes from FOSE
1.3 beta 2's sources (`src/fose/fose/*.cpp`, the `FALLOUT_VERSION_1_7` blocks); "RE" means we
found it ourselves, with how. An address without a row here does not go in the code.

The runtime is the one the Fallout Anniversary Patcher produces from Steam's 1.7.0.4
(FOSE `runtimeVersion` = `0x01070030`). Image base `0x00400000`.

## In use

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `g_thePlayer` (`PlayerCharacter**`) | `0x0107A104` | data | FOSE GameObjects.cpp |
| `QueueUIMessage(msg, emotion, dds, sound, seconds)` | `0x0061B850` | cdecl | FOSE GameInterface.cpp |
| `LookupFormByID(id)` | `0x00455190` | cdecl | FOSE GameAPI.cpp |

### Single instance (dev-multi, `client/src/dev_multi.cpp`)

RE, 2026-12-02: the second copy said "There is already an instance of Fallout 3 running". The
message string (`0x00E11488`) is pushed once, in the WinMain-level function at `0x006EE300`:

| Address | Code | Meaning |
|---|---|---|
| `0x006EE31F` | `push 0x00E114BC` ("Fallout3GameMutex"); `call [CreateMutexA]` | the only `CreateMutexA` call in the exe |
| `0x006EE32E` | `call [GetLastError]`; `cmp eax, 0xB7` | `ERROR_ALREADY_EXISTS` → `MessageBoxA(…, "Error")` and exit |
| `0x006EE40C` | `call [FindWindowA]` with class `[0x00F6DD88]` ("Fallout3"), title NULL | the only `FindWindowA` call: if found, focuses that window and exits silently |

Both calls go through the import table, so the plugin patches the two IAT entries (matched by
name) instead of the code: no address of ours is involved. FOSE loads plugins before this code
runs (the log shows the mutex renamed ~18 ms after `FOSEPlugin_Load`). Only with
`FO3COOP_DEV_MULTI=1`; two instances on one PC share `My Games\Fallout3` (INIs, saves), which is
fine for testing and not something players do.

Two windows played at once (`--input keyboard|gamepad`, RE 2027-01-02). With `bBackground
Keyboard=1` (`Fallout.ini`, `[Controls]`) the keyboard reaches both windows, which is why both
used to move together; `scripts\two-instances.ps1 -Gamepad` sets it to 0.

| Address | Code | Meaning |
|---|---|---|
| `0x00D9B368` / `0x00D9B364` | IAT, `XINPUT1_3.dll` ordinals 2 / 3 | `XInputGetState` / `XInputSetState`, imported by ordinal; reached through the thunks `0x007F3746` (`jmp [0x00D9B368]`) and `0x00C21CE0` |
| `0x00BE8FD0` | `OSInputGlobals` poll | saves the last pad state, then `XInputGetState(0, 0x011795A0)`; `0x011795C0` = 1 when a pad answered. No check of the window's focus: the window in the background reads the pad too |
| `0x00D9B02C` | IAT, `DINPUT8.dll!DirectInput8Create` | keyboard and mouse |

The keyboard window's plugin points both XInput entries at functions that answer
`ERROR_DEVICE_NOT_CONNECTED`, so only the other window plays with the pad (and takes its rumble).

### DevKit: console lines, hostility, main loop (`client/src/devkit.cpp`, `client/src/game.cpp`)

RE, 2027-01-02. FOSE 1.3b2 has no console interface for plugins (`RunScriptLine` is compiled out), so a
line is run as the game's own console does it, in the function around `0x0062C783`:

| Address | What |
|---|---|
| `0x0062B5D0` | `ConsoleManager` singleton, `(bool create)` |
| `0x00517010` / `0x00519960` | `Script` constructor / destructor |
| `0x004553B0` | marks the script temporary |
| `0x00517450` | `Script::SetText` |
| `0x00518D30` | compile and run: `(script, *console, 1, ref)`; `ref` is the picked reference, `[0x01075B24]+0xF0` |
| `0x006195D0` | console print (variadic), not hooked yet |
| `0x0050FF60` | `GetShouldAttack` evaluation, cdecl `(self, target, unused, double* result)` |
| `0x006EEAE1` | main loop: with another window active and `bAlwaysActive` (`0x0107A550`) 0, it stops drawing and sleeps 50 ms |

Not yet run in the game: the console sequence and `GetShouldAttack` called from the plugin.

### FOSE 1.3b2 load messages (verified in game and in FOSE's sources)

- `kMessage_PreLoadGame` and `kMessage_PostLoadGame` are declared but **never sent**:
  `Serialization::HandlePreLoadGame`/`HandlePostLoadGame` have no callers.
- Loading a save: FOSE's hook at `0x006D113A` (after the game has read the save) sends
  `kMessage_LoadGame` with the `.fos` path, then `kMessage_NewGame` as well when the save has no
  `.fose` cosave (saves made before FOSE was installed).
- New game: `kMessage_NewGame` only (hook `0x00680E17`).
- So there is no "load started" signal: M2 (snapshot loading) needs its own hook before the load
  begins.

### Frame and save hooks (`client/src/plugin.cpp`, `client/src/patch.cpp`)

RE, 2026-12-02, dumpbin on the patched exe. Both hooks rewrite the `rel32` of one `E8` call and
chain to whatever the call went to before (logged if it is not the game's function: another mod
got there first). Each target has exactly one caller, so the hook sees every call.

| Call site | Target | What | Found by |
|---|---|---|---|
| `0x006EEC86` | `0x006EDBE0` | Main loop body, once per frame on the main thread; `thiscall`, `ecx = [0x0107A0D4]` (`g_OSGlobals`) | the main loop in WinMain (`0x006EE300`). While the D3D device is lost (the call before returns < 0) the loop sleeps 50 ms at `0x006EEC76` instead, so there are no frames then |
| `0x006D60C3` | `0x006CE8A0` | `BGSSaveLoadGame::SaveGame(name)`; `thiscall`, 1 arg, `ret 4` | the only call into the function that writes the `.fos`; runs before anything is written |

FOSE's own `kMessage_SaveGame` comes from a hook *after* the save is written, too late to
keep puppets out of it: hence our own hook. The M0 50 ms timer stays as a fallback that ticks
only when no frame has run for 250 ms (device lost, long loads), so the network never stalls.

### Puppets (`client/src/game.cpp`, `client/src/puppets.cpp`)

RE, 2026-12-02. The console commands are the map: the command table (`0x00F54B78`..`0x00F5A438`,
`0x28` bytes per entry, dumped by `tools/re/cmdtable.py`) gives each command's `Execute`, and
the native it calls after `ExtractArgs` is the function we want.

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `PlaceAtMe(target, form, count, distance, direction, health)` → `TESObjectREFR*` | `0x00539280` | cdecl | RE: called by `Cmd_PlaceAtMe_Execute` |
| `SetPosAxis(ref, axis 'X'/'Y'/'Z', value)` | `0x00522910` | cdecl | RE: called by `Cmd_SetPos_Execute` |
| `SetAngleAxis(ref, axis, degrees)` | `0x00522B50` | cdecl | RE: called by `Cmd_SetAngle_Execute` |
| `Actor::SetRestrained(bool)` | `0x007010B0` | thiscall | RE: `Cmd_SetRestrained_Execute` |
| `Actor::StopMoving()` | `0x006F4D30` | thiscall | RE: `Cmd_SetRestrained_Execute` calls it right after `SetRestrained(1)` |
| `Actor::SetGhost(bool)` | `0x006F7BD0` | thiscall | RE: `Cmd_SetGhost_Execute` |
| `DisableRef(ref, fadeOut)` | `0x00518F70` | cdecl | RE: `Cmd_Disable_Execute`. **Deferred**: queues the ref (list at `0x01071BAC`, `0x01071BF0` with fade) unless already queued; the disable happens later |
| `Cmd_MarkForDelete_Execute` | `0x00539E80` | cdecl, command signature | RE: uses only `thisObj` (arg 2). Skips the player and refs already flagged `0x20`; otherwise `vtbl[0xC4/4](1)` (sets deleted) and queues the ref at `0x01071BC8` |
| `Fallout_DynamicCast` (`__RTDynamicCast`) | `0x00C0050A` | cdecl | FOSE GameAPI.cpp (1.7 block) |
| RTTI `TESForm` / `TESObjectREFR` / `Actor` / `MobileObject` / `Character` | `0x00F46078` / `0x00F47AA8` / `0x00F47AC4` / `0x00F47C40` / `0x00F6BAB4` | data | FOSE GameRTTI_1_7_3.inl |

The puppet's base form is `CGPresetCaucasianM06` (`0x000568DF`, Fallout3.esm): a chargen preset
NPC with no script, no AI packages and no placed reference anywhere (`tools/re/esm.py`). It has no
outfit, so the puppet is in underwear until M1 mirrors equipment. Puppets are restrained (no AI
movement) and teleported every frame with `SetPosAxis` / `SetAngleAxis`. Until 0.1.9 they were
also ghosted (no collision, no hits); since 0.2.0 they are solid, so enemies fight them, and the
hit filter (see "Combat & health") turns hits on them into messages or nothing.

Not available: FOSE 1.3b2's `RunScriptLine` console interface is `#if 0` in its sources, so
there is no "run this console command" shortcut; every call above is native.

Open questions (check in game):

- Whether a puppet that was disabled + marked for delete in the save hook still ends up in the
  `.fos` (the disable is queued). The purge after every load logs any that did.
- `TESForm` flag `0x4000` is named `kFormFlags_DontSaveForm` in FOSE GameForms.h ("TODO:
  investigate"). If it does what it says, it would keep puppets out of saves without removing
  them first.
- Whether `SetPos` across exterior cell borders moves the ref to the new parent cell.

### Appearance, equipment, animations & teammate (`client/src/game.cpp`, `client/src/puppets.cpp`)

RE & FOSE, 2026-12-02. Per-player puppets clone `kBaseForm` (`CGPresetCaucasianM06`, `0x000568DF`)
via FOSE's temp-clone pattern (`CreateFormInstance(0x2A)` → `CopyFrom` → `DataHandler::AddForm`,
not added to `TESSaveLoadGame::AddCreatedForm`, plus `kFormFlags_DontSaveForm` `0x4000`).

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `FormHeap_Allocate(size)` / `FormHeap_Free(ptr)` | `0x00401000` / `0x00401010` | cdecl | FOSE GameAPI.cpp |
| `CreateFormInstance(typeID)` | `0x0043CDA0` | cdecl | FOSE GameAPI.cpp |
| `DataHandler::AddForm(TESForm*)` | `0x00444630` | thiscall | FOSE GameData.h (`1_7`) |
| `TESNPC::CopyFrom(const TESForm*)` | `0x00558520` (`vtbl[0x42]`) | thiscall | RE: `TESNPC` vtable `0x00DE4DE4` |
| `BSStringT::Set(const char*, int)` | `0x004019C0` | thiscall | RE: `Cmd_SetActorFullName_Execute` (`0x00539D9C`) |
| `FaceGenData::Resize(size_t count, float fill)` | `0x0055A0A0` | thiscall | RE: `TESNPC::LoadForm` (`0x0055C3DF`) |
| `ExtraDataList::GetExtraContainerChanges()` | `0x0040AB00` | thiscall | RE: returns `ExtraContainerChanges::Data*` directly (`+0x00` = `objList`) |
| `TESObjectREFR::SetScale(float)` | `0x004EBB30` | thiscall | RE: `Cmd_SetScale_Execute` (`0x00532DF9`), followed by `vtbl[0xC8/4](1)`; `scale` float at `ref + 0x38` |
| `g_hudMainMenu` (`HUDMainMenu**`) | `0x010762B4` | data | RE: `0x0064F38D`; `tileHitPoints` at `+0x118`, `compass_npc_icon_group` at `+0x3C`, `compHalfW` (`int`) at `+0x1E4`, `compHalfDeg` (`int`) at `+0x1E8`; `_Heading` trait ID at `0x01076838`; `Tile::GetFloat`=`0x00BECF40`, `Tile::SetFloat`=`0x00BEE190`, `Tile::SetString`=`0x00BF11A0`, `Tile::ReadXML`=`0x00BF37B0`, `Menu::AddTileFromTemplate`=`0x00BFD250` |
| `g_mapMenu` (`MapMenu**`) & Pip-Boy `Online` tab | `0x01076BB8`, `0x006622FC` (`BuildTabline` `0x0061D340`), `vtbl[3]` `0x00E06F50` (`HandleClick` `0x00667730`) | call/vtable | RE: `MapMenu::Create` (`0x006621C0`); `tileTabline` at `+0x6C`, `currentTabBtnId` at `+0x70`, `_CurrentTab` trait ID at `0x01076BB0`; tabs start at id `0x1C` (28..32 vanilla, 33 = `Online`) |
| `MapMenu::HandleSpecialInputCode` tab cycling bounds | `0x0065FAB0` (`vtbl[14]`), `0x0065FF42` (`cmp eax, 0x20`), `0x0065FF54` (`mov eax, 0x20`) | byte patch | RE: gamepad/keyboard D-Pad Left/Right tab cycle (`0x0065FF30..0x0065FF68`) clamps `currentTabBtnId` to `0x1C..0x20`; patching `0x20` → `0x21` enables cycling to `Online` (33) |
| `IsControllerMode()` & `InterfaceManager::SetActiveTile` | `0x00477B00` (cdecl `bool`), `0x00623D70` (thiscall `void(Tile*, u32 trait, bool playSound)`) | cdecl/thiscall | RE: `0x0062667A`; `InterfaceManager::activeTile` at `+0xBC`, `mouseover` trait `0x0FC3`; used to focus/clear `MM_OnlineRect` controls in controller mode |
| `LoadingMenu::ApplyLoadScreen` slide path | `0x00658A01` (`BSStringT::Format` `0x00403A00`) | call | RE: `0x006589D8..0x00658A22`; formats `"%s\\%s"` with `"Textures"` and `TESLoadScreen` relative DDS path; `LoadingMenu` menuType = `0x03EF` (`loading_plateno_text2`, `loading_info_text`) |
| `GetTileMenu(menuType)` / `FindChildByName(tile, name)` | `0x00BEAF00` / `0x00BEB8C0` | cdecl | RE: `0x0064F37F`, `0x0064F388`; locates live menu tiles (Pip-Boy, `StartMenu` Display options) |
| `g_startMenu` (`StartMenu**`), `flags` (`+0x1A0`) & `HandleClick` | `0x010770AC`, `sm+0x1A0`, `vtbl[3]` `0x00E081D0` (`0x00682FD0`) | data/field/vtable | RE: `StartMenu` vtable `0x00E081C4`; `flags` (`+0x1A0`) bit `0x01` is `0` at Main Menu and `1` in the in-game Pause Menu (`0x006815CD`, `0x006ED434`, `0x006ED713`, `0x006F3A10`, `0x006F4042`); `options_brightness_gradient` & `options_container` on Settings → Display; `FO3Coop_StartBadge` injected into `NOGLOW_BRANCH` (Discord button id `550`) |
| `GameHeap_Alloc(size)` (`g_gameHeap` `0x01090A78`) | `0x0086B930` | thiscall | RE: `MoveTo` (`0x00528827`), `TESNPC::SaveForm` (`0x00558355`) |
| `TeleportRequest::ctor()` | `0x00432E50` | thiscall | RE: `MoveTo` (`0x00528832`); `0x34` bytes: `+0x00` worldspace, `+0x04` interior cell, `+0x08` pos[3], `+0x14` rotX, `+0x1C` rotZ, `+0x20` u8=1 |
| `PlayerCharacter::QueueTeleport(TeleportRequest*)` | `0x007882F0` | thiscall | RE: `MoveTo` (`0x00528881`) & vanilla `MapMenu` fast travel (`0x0065D303`); handles same-cell, cross-cell and cross-worldspace player teleport |
| `InterfaceManager::ClosePipboy(onClosedCb)` & `pipboyState` | `0x0061E080`, `iface+0x4BC`, `iface+0x4C0`, `iface+0x0C` (`menuMode`) | thiscall/field | RE: vanilla `MapMenu` fast travel: its MessageBox callback (`0x0065E180`) passes `0x0065D2C0` (alloc `TeleportRequest`, `+0x30` = map marker, `QueueTeleport`) as `onClosedCb`. `pipboyState` `0` (closed) → runs the callback at once; `3` (open) → state `4` (closing) and stores it at `+0x4C0`; any other state → ignored. The engine calls `[iface+0x4C0]` (`void __cdecl()`) after setting the state back to `0` (`0x006228AA`, `0x00622A26`) and clears it. `PipBoyManager+0x28` stays `1` after a close, so it is no "closed" signal; setting `PipBoyManager+0x16C` (ResetPipboyManager) re-opens the Pip-Boy. Calling `CloseAllMenus` (`0x006194F0`) while the Pip-Boy is open leaves `pipboyState=3` stuck and breaks Pip-Boy + NPC activation |
| `Cmd_ResetPipboyManager` (`PipBoyManager+0x16C`) | `0x0052FB00`, `0x0061E0B0` (`ResetPipboyManager`) | field | RE: `Cmd_ResetPipboyManager_Execute` sets `byte [pipboy+0x16C] = 1` for deferred Pip-Boy manager rebuild |
| `TESQuest::currentStage` | `quest + 0x60` (`uint8_t`) | field | RE: `TESQuest::SetStage` (`0x0055CA09`: `cmp bl, [edi+0x60]`); note `SetStage` always runs the stage result script (`0x0055E8A0`) even when `stage <= currentStage`, so sync must reject non-advancing stages |
| `Actor::AddItem(item, extraData, count)` | `vtbl[0x190/4]` (`0x64`) | thiscall | RE: `0x00453378` (called from `Cmd_AddItem_Execute`) |
| `Actor::RemoveItem(item, xData, count, ...)` | `vtbl[0x17C/4]` (`0x5F`) | thiscall | RE: `Cmd_RemoveItem_Execute` (`0x0053A6D2`); 10 args (`item, nullptr, count, 0, 0, nullptr, nullptr, nullptr, 1, 0`) |
| `Actor::RestoreActorValue(avIndex, amount)` | `0x006F6120` | thiscall | RE: `Cmd_RestoreActorValue_Execute` (`0x00521EE0`); `avIndex = 0x10` (Health) |
| `GetFormFullName(TESForm*)` | `0x004526E0` | cdecl | RE: `Cmd_RemoveItem_Execute` (`0x0053A72F`); RTTI cast to `TESFullName`, returns display name or `""` |
| `ShowMessageBox` & `GetMessageBoxResult` | `0x00619700` / `0x00619750` | cdecl | RE: `Cmd_ShowMessage_Execute` (`0x0053DF47`) & callback `0x0051E270`; varargs buttons null-terminated, result at `ifaceMgr+0xE4` |
| `OpenBarterMenu(Actor*, int)` & `g_barterMenu` | `0x00619B10` (`0x00634870`), `0x01075E6C` | cdecl/data | RE: `Cmd_ShowBarterMenu_Execute` (`0x0052A2D7`); `TESNPC::aiForm.servicesFlags` at `+0x9C` (`0xFFFFFFFF` enables all item categories) |
| `PlayerCharacter::disabledControlsMask` | `player + 0x5DC` (`uint8_t`) | field | RE: `Cmd_GetPlayerControlsDisabled_Execute` (`0x00510C72`, bit table `0x00F50B00`); `0x01` Movement, `0x02` Looking, `0x04` Pipboy, `0x08` Fighting, `0x10` POV Switch, `0x20` Rollover Text, `0x40` Sneaking. Bit `0x01` (Movement) marks real cutscenes (Metro ride, VR pod, abductions); Vault 101 intro only disables Fighting/Sneaking/Pipboy while allowing free walking. |
| `Actor::EquipItem(item, count, xData, unk1, lock, unk2)` | `0x007198E0` | thiscall | RE: `Cmd_EquipItem_Execute` (`0x0053D094`) |
| `Actor::UnequipItem(item, count, xData, unk1, lock, unk2)` | `0x007133E0` | thiscall | RE: `Cmd_UnequipItem_Execute` (`0x0053D276`) |
| `Actor::GetMovementFlags()` | `0x006F58B0` | thiscall | RE: `IsSneaking` eval (`0x00515299`); calls `ActorMover::GetMovementFlags` (`vtbl[0x20/4]` at `0x00E1E784` → `0x007DDAD0`, reads `ActorMover+0x3C`); `0x1` Fwd, `0x2` Back, `0x4` Left, `0x8` Right, `0x100` Walk, `0x200` Run, `0x400` Sneak, `0x800` Swim |
| `Actor::IsWeaponOut()` / `HighProcess::SetWeaponOut(actor, bool)` | `0x006F6C70` / `0x007526F0` (`vtbl[0x454/4]`) | thiscall | RE: `HighProcess` vtable `0x00E15224`; sets `proc+0x135`; for a non-player with a weapon entry (`proc+0x114`, form at `+0x08`) calls `actor->vtbl[0x3E4/4]` (`0x006FFC60`), which equips the weapon's ammo — it does **not** put the weapon 3D in the hand — then clears anim flags (`0x006F5B30`). A puppet shows its weapon through the `Equip` group (24) with `SetAnimAction(0, weaponSequence)`, as an NPC drawing does |
| Anim group table: sequence type | `0x00F5ACA0 + group*0x24 + 0x08` | data | 183 groups (`Idle` … `JumpLandRight`); type `0` idle (`Idle`), `1` movement (`Forward`…`FastRight`, `JumpStart`), `3` (`Talking`), `4` weapon (`Aim`, `Equip`, `Unequip`, attacks, `ReloadA`), `0x14` death (slot 1), `0x15` (slot 4). RE: `AnimData::ApplySequence` `0x0045F4A1`. The byte at `+0x04` is another field (1 for most attacks): the plugin read it as the type until 2026-12-08, so draws handed the idle's sequence to the equip action and no weapon action was ever noted. The slot's sequence state is `seq+0x44` (`0x0045F4E2`) |
| `AnimData` sequence per type | `animData + 0xE0 + 4*type` (`BSAnimGroupSequence*`) | field | RE: `Cmd_PlayGroup_Execute` hands `animData+0xE4` (movement) to `SetAnimAction`; when the slot no longer holds the sequence we played, the engine replaced or cut it |
| `AnimData::actor`, current anim id per type | `animData + 0x04` (`Actor*`), `animData + 0x4C + 2*type` (`u16`) | field | RE: `0x0045F487` compares `+0x04` with `g_thePlayer`; `0x0045F79A` stores the anim id next to the sequence (`+0xE0`). Anim ids: low byte = group index (`0x0054B780`), high byte the weapon/hand variant |
| `AnimData::ApplySequence(seq, u16 animId, i32)` | `0x0045F400`; calls `0x0045FC92`, `0x0045FD16`, `0x00460B69`, `0x00460B89` | thiscall, `ret 0xC` | RE: the only four callers (`0x00460AF0` is what `PlayAnim` and the AI use). The plugin hooks the four calls to note each actor's last weapon-type action (fire, reload, jam, throw, aim) for the NPC stream and `PlayerState` |
| `g_uHUDColor` / `g_uPipboyColor` (`Setting`) | `0x01075B74` (`+4` data) / `0x01075B84` (`+4` data) | data | RE: `0x00CE6D87`, `0x00CE6DA3`; live RGBA HUD & Pip-Boy colors chosen in Settings → Display |
| `HUDMainMenu::compassNpcIconGroup` | `hud + 0x3C` (`Tile*`) | field | RE: `0x0064F64B..0x0064F6D8`; `compass_npc_icon_group` (`Y=10.0`, `depth=2.0`) parent for `compass_npc_icon` (`Y=-10`, `depth=-10`, effective `Y=0`, `depth=-8` behind compass lines) |
| `InterfaceManager` cursor pixel X / Y & Pip-Boy open | `iface+0x38` / `+0x40` (`float`), `0x00F4CC4C`/`50` (`int` W/H), `pipboy+0x28` (`u8`) | field | RE: `0x0061FC27`, `0x0061FC66`, `0x0061B19D`; tracks Fallout 3's DirectInput menu cursor |
| `Bip01 Head` world position (`FindNodeByName`) | `g_sBip01Head` `0x0106E7CC`, `ref->vtbl[0x1D0/4]`, `0x00470700` (cdecl), `node+0x8C..0x94` | cdecl/field | RE: `0x00708CD5`, `0x006FDF25`; live 3D head bone world coords (works for child/teen/adult/sneak) |
| `Actor::SetAlert(bool)` | `0x006F6F90` | thiscall | RE: `Cmd_SetAlert_Execute` (`0x0052670B`) |
| `Actor::SetForceSneak` | `actor + 0x119` (`u8`) | field | RE: `Cmd_SetForceSneak_Execute` (`0x00529DC7`) |
| `Actor::GetAnimGroupID(groupId, 0, 0, 0)` | `0x006FCB20` | thiscall | RE: `Cmd_PlayGroup_Execute` (`0x00532779`) |
| `AnimData::PlayAnim(animId, flags, -1, -1)` | `0x00461690` | thiscall | RE: `Cmd_PlayGroup_Execute` (`0x0053278D`); `animData` via `ref->vtbl[0x1E4/4]` |
| `Actor::GetAnimAction()` / `Actor::SetAnimAction(action, anim)` | `0x006F7370` / `0x006FF040` | thiscall | RE: `Cmd_PlayGroup_Execute` (`0x005327B0`, `0x005327BC`) |
| `Actor::SetPlayerTeammate(bool)` | `0x006F9C20` | thiscall | RE: `Cmd_SetPlayerTeammate_Execute` (`0x0052E8C0`); adjusts `player+0x91C` count — always unset before despawn |
| `Actor::AddToFaction(TESFaction*, int8_t rank)` | `0x006F8FB0` | thiscall | RE: `Cmd_AddToFaction_Execute` (`0x0052CB75`); `PlayerFaction` = `0x0001B2A4` (Fallout3.esm) |
| `Actor::Look(target)` / `StopLook` | `process->vtbl[0x624/4]`, `vtbl[0x640/4]` | thiscall | RE: `Cmd_Look_Execute` (`0x0052684A`), `Cmd_StopLook_Execute` (`0x005268F9`) |

### Combat & health (`client/src/combat.cpp`, `client/src/npcs.cpp`)

RE, 2026-12-05. Vtables found by RTTI type descriptor: `Character` `0x00E1447C` (TD `0x00F6BAB4`), `PlayerCharacter` `0x00E18114` (TD `0x00F4E4D4`), `Creature` `0x00E14A7C` (TD `0x00F6BC74`).

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `Actor::DamageHealthAndFatigue(float health, float fatigue, Actor* attacker)` | `0x006FD240`, slot `vtbl+0x338` in all three vtables | thiscall, `ret 0xC`, bool | RE: 35 call sites (projectiles, melee, explosions, falls); returns early when `this+0x8C`'s `vtbl[0x10]()` is true; scales by difficulty (`0x00585150` with `player+0x704`), then `vtbl[0x3A8](0x10, -health, attacker)` and fatigue (`0x16`). The co-op hit filter hooks the three slots; dealing a forwarded hit calls `0x006FD240` itself, past the hook |
| `Actor::ModActorValue(av, delta, Actor* attacker)` | `vtbl+0x3A8`: `0x006F5330` (`Character`), `0x0076EAB0` (`PlayerCharacter`), `0x0072A010` (`Creature`) | thiscall | RE: `RestoreActorValue` (`0x006F6120`, heals with `delta > 0`), `Cmd_DamageActorValue_Execute` (`0x00521CE0`, `-amount`); for health calls `vtbl+0x4A8` |
| `Actor::OnHealthDamage(Actor* attacker, float amount)` | `vtbl+0x4A8`: `0x0071C320` (`0x0076CC80` player) | thiscall | RE: kills when health drops below 1, crediting `attacker` (XP, karma) |
| `Actor::IsDead(bool dyingOnly)` | `vtbl+0x22C` (`0x0070C940`) | thiscall | RE: reads `actor+0xFC` life state (`1`, `2` dead/dying; `6` counts only when the arg is 0); `GetDead` passes `1` |
| `Actor::GetHealthPercentage()` | `0x006F65E0` | thiscall, float | RE: `ActorValueOwner` at `actor+0x9C`: `vtbl[3](0x10)` (current, float) / `vtbl[0](0x10)` (maximum, int); `vtbl[5]` (`+0x14`) is the damage modifier |
| `Actor::IsInCombat` | `actor + 0xF8` (`u8`) | field | RE: `IsInCombat` eval (`0x005154E0`) |
| `Actor::Kill(Actor* killer, float)` | `0x0071AC50` | thiscall | RE: `Cmd_KillActor_Execute` (`0x00522030`) calls it directly unless `0x00724400()` (must queue: worker thread or busy) says to queue through `0x006F2910` on `[0x0107A79C]`; the plugin kills through `ModActorValue` instead, the path a killing blow takes |
| Hit application (`HitData*` in `edi`) | `0x0071C930` | thiscall, `ret` | RE: calls `DamageHealthAndFatigue` at `0x0071CD00` and then, whatever it returned, the limb damage: `ModActorValue(limb AV, -HitData+0x20, HitData+0x00 attacker)` (`0x0071D010`). `HitData`: `+0x00` attacker, `+0x10` hit location, `+0x20` limb damage (scaled by `fCombatPlayerLimbDamageMult` at `0x007C3E7B`). So a hit the filter drops still cripples locally: the plugin reads limb damage off puppets and guest-side NPCs afterwards |
| Limb conditions | AV `0x19` `PerceptionCondition` … `0x1F` `BrainCondition` (head, torso, left/right arm, left/right leg, brain) | AV | RE: actor value registration `0x005A3000` (index pushed before each `0x005A2F20` call); `Health` `0x10`, `Fatigue` `0x16` |
| `Actor::Resurrect(1, bool attach3D, bool animate)` (not used: a death stands) | `vtbl+0x324` | thiscall | RE: `Cmd_ResurrectActor_Execute` (`0x00531AA0`): `attach3D` = `ref+0x5C` (loaded data) non-null with its 3D at `+0x14` |
| `Actor::isPlayerTeammate` | `actor + 0x181` (`u8`) | field | RE: `GetPlayerTeammate` eval (`0x005135E0`) |
| `g_TES` & the loaded exterior grid | `0x0107A0D8` (`TES**`); `tes+0x08` `GridCellArray*`: `+0x0C` size (`uGridsToLoad`), `+0x10` `TESObjectCELL*[size*size]` | data/field | RE: `GridCellArray::GetCell(x, y)` `0x0047B220` (`cells[x*size + y]`), called by `TES` `0x004332E0` (`ecx` from `[0x0107A0D8]` at `0x006E7E97`) |
| `TESWorldSpace::persistentCell` | `worldspace + 0x34` (`TESObjectCELL*`), made on first use by `0x005013B0` | field | RE: `0x00501FE0(ws, ref)` puts a persistent ref of an exterior cell there (`0x004E6B78`: cell → `0x004D3780` its worldspace → `0x00501FE0`). So outside, persistent refs (patrolling eyebots, travelling NPCs, load doors) are in that cell's object list, not in the grid cells; the plugin walks it too, keeping the refs with their 3D |
| `ProcessManager` (actors with AI around the player) | `0x0107C0A0`: `+0x08` `MobileObject**` (an `NiTArray`'s data), `+0x14` `uint32_t[4]` first index of the high, middle-high, middle-low and low process actors, `+0x24` `uint32_t[4]` one past the last | data | RE: `Cmd_KillAllActors_Execute` (`0x00531A10`) kills `data[0 .. end[0])` that pass `vtbl+0x100` (is an actor); `0x00647A46` walks `begin[0]..end[0]`, `0x006B8A41` `begin[1]..end[1]`. The plugin walks the high and middle-high ranges before the cells: the Megaton eyebot (`0002F006`, persistent, `CrEyebotEnclave`) died in 0.2.2 without either world seeing it in the cell lists |
| `Cmd_StartCombat` | `0x00522FC0` | command | RE: no single native: `process->vtbl[0x338]` with 13 args, after in-conversation (`0x00766EF0`) and already-targeting (`0x00798820`) checks. Not used: a dealt hit with an attacker already starts combat |

`TESNPC` layout (`FOSE GameForms.h` + RE `TESNPC::SaveForm` `0x005582A0..0x005584B1`):
- `baseData.flags` (`+0x34`, bit 0 = Female)
- `fullName.name` (`+0xD4`, `BSStringT`)
- `race.race` (`+0x110`, `TESRace*`)
- FaceGen vectors (`+0x134` FGGS, `+0x14C` FGGA, `+0x164` FGTS; each `0x18` bytes: `+0x04` begin, `+0x08` end, `+0x10` count, `+0x14` stride)
- `hair` (`+0x198`, `TESHair*`), `hairLength` (`+0x19C`, `float`), `eyes` (`+0x1A0`, `TESEyes*`), `hairColor` (`+0x1B8`, `uint32_t` RGBA)
- `headParts` (`+0x1BC`, `tList<BGSHeadPart>`), `height` (`+0x1D4`, `float`), `weight` (`+0x1D8`, `float`)

### Overlay, WorldToScreen & D3D9 (`client/src/overlay.cpp`)

RE, 2026-12-02:

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `g_niRenderer` (`NiDX9Renderer**`) | `0x0108F048` | data | RE: `NiRenderer::ctor` (`0x00828522`) |
| `NiDX9Renderer::m_pkD3DDevice9` (`IDirect3DDevice9*`) | `renderer + 0x288` | field | RE: `NiDX9Renderer::Do_EndFrame` (`0x0086E76C`) |
| `NiDX9Renderer::Do_EndFrame` vtable slot | `0x00E29184` (`vtbl+0x180`, target `0x0086E760`) | vtable | RE: calls `IDirect3DDevice9::EndScene` (`+0xA8`); hooking this runs right before `EndScene` |
| `g_worldSceneGraph` (`SceneGraph**`) | `0x0107A224` | data | RE: `0x0077B958`; `NiCamera*` at `sceneGraph + 0xAC`, `fCurrentFOV` at `+0xBC` |
| `NiCamera::WorldPtToScreenPt(pt, &x, &y, zeroTol)` | `0x0083A030` | thiscall | RE: `0x0077B970`, `0x00689475`; uses `m_aafWorldToCam` (`cam + 0x9C`, 4x4 row-major) & `m_kViewFrustum.top` (`+0xE4`, `= 0.75 * tan(fov/2)` via `SceneGraph::SetCameraFOV` `0x00AAEAF0`) |
| `PlayerCharacter::fWorldFOV` / `f1stPersonFOV` & `g_vatsCameraMode` | `player + 0x5D0` / `+0x5D4` (`float`), `0x0108D0A0` (`u32`, `4`=VATS) | field/data | RE: `0x0077B100` (`fDefaultWorldFOV` `0x0116DA00` → `+0x5D0`, `fDefault1stPersonFOV` `0x0116DA0C` → `+0x5D4`); `Main::DrawFirstPersonGeometry` (`0x006E6A40` → `0x006E71BD`) leaves `g_worldSceneGraph->camera` at 1st-person FOV (`55°`) before `Do_EndFrame`, so world projection rescales NDC by `cam->frustum.top / (0.75 * tan(fWorldFOV/2))` |

### Shared Quests (`client/src/quests.cpp`)

RE, 2026-12-02. Call-site hooks via `patch::hookCall` / `patch::hookJmp`:

| Symbol | Address | Call sites hooked | Source |
|---|---|---|---|
| `TESQuest::SetStage(uint16_t stage)` | `0x0055C9C0` | `0x00524FE3` (`call`, `Cmd_SetStage`), `0x00546221` (`jmp`) | RE: all callers of `0x0055C9C0` |
| `TESQuest::SetRunning(bool)` | `0x0055C690` | `0x00525047` (`Cmd_StartQuest`), `0x00525097` (`Cmd_StopQuest`), `0x00547891` | RE: callers of `0x0055C690` |
| `TESQuest::SetCompleted(bool)` | `0x0055C6B0` | `0x005250E7` (`Cmd_CompleteQuest`), `0x0055E76E` | RE: all callers of `0x0055C6B0` |
| `TESQuest::GetObjective(uint32_t index)` | `0x0055C7D0` | (called directly) | RE: `Cmd_SetObjectiveDisplayed` (`0x0052DC51`) |
| `BGSQuestObjective::SetStatus(uint32_t status)` | `0x00547860` | `0x0052DB8D`, `0x0052DB9A`, `0x0052DC74`, `0x0052DC81` | RE: `Cmd_SetObjectiveCompleted`/`Displayed`; `objectiveId` at `+0x04`, `quest` at `+0x10`, `status` at `+0x20` (bit 0 displayed, bit 1 completed) |

### Shared / Spectated Dialogue (`client/src/dialogue.cpp`)

RE, 2026-12-02:

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `g_dialogMenu` (`DialogMenu**`) | `0x01076138` | data | RE: `DialogMenu::Create` (`0x0063E9F9`), `DialogMenu::dtor` (`0x0063E3B9`); speaker `Actor*` at `+0x80`, stage at `+0x28` (`4` = closing) |
| `OpenDialogMenu(speaker, ...)` | `0x00619B60` (caller `0x0061CB17`) | cdecl | RE: jumps to `DialogMenu::Create` (`0x0063E9A0`); returning `nullptr` cleanly aborts opening dialogue when NPC is busy |
| `DialogMenu::SelectTopic(MenuTopic*)` | `0x0063D290` (caller `0x0063F002`) | thiscall | RE: `DialogMenu::HandleClick` (`0x0063F002`); `*(const char**)menuTopic` (`+0x00`) is the displayed prompt string |
| `Tile::SetString(traitId, str, propagate)` | `0x00BF11A0` (caller `0x0063E88C`) | thiscall | RE: `DialogMenu::ShowResponse` (`0x0063E88C`) sets subtitle tile (`[dialog+0x38]`, trait `0xFC4`) to exact NPC line |
| `DialogMenu::Close` helper | `0x0063D0A0` | cdecl | RE: `DialogMenu::Update` (`0x0063F09E`), followed by `dialog->stage = 4` |

### Shared doors (`client/src/doors.cpp`)

RE, 2026-12-05. `GetOpenState` eval `0x00511BD0` and `Cmd_SetOpenState_Execute` `0x0052A0F0` (from the command table, `tools/re/cmdtable.py`).

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `GetOpenState(TESObjectREFR*)` | `0x0044DF30` | cdecl, `u32` | RE: the eval's only call. `0` unless the base has an open state (`0x0044DBA0`: `ACTI` `0x15`, `TERM` `0x17`, `CONT` `0x1B`, `DOOR` `0x1C`); else `1` open or `3` closed from extra flag `4` (`ref+0x40`, `0x0040BAF0`), and `2` opening or `4` closing while the 3D plays its `Open` or `Close` sequence |
| `TESObjectREFR::Activate(actionRef, u32, u32, u32)` | `0x004EE000` | thiscall, `ret 0x10`, bool | RE: `SetOpenState` calls it with `(nullptr, 0, 0, 1)`. With no action ref the player checks are skipped; the ref's script runs its `OnActivate` block, then the base's `vtbl+0x124` activates it (`TESObjectDOOR` `0x004B92B0`, `TESObjectACTI` `0x004B3AA0`) |
| Open/close toggle | `0x0044E120` | cdecl `(ref, actionRef)` | RE: called by `TESObjectACTI::Activate` (`0x004B3D65`); does nothing unless the 3D has both `Open` and `Close` sequences, so a plain activator's open state never leaves `3` |
| `SetOpenState` body | `0x0052A131..0x0052A1A2` | code | RE: `GetOpenState`; to open, `Activate` when it is `> 2`; to close, when it is `< 3`; then `0x004E8E80(ref, "Open"` `0x00DB379C` / `"Close"` `0x00DBB710)` (thiscall, `ret 4`: the sequence it loads in) and `0x0040DF20(ref+0x40)` (thiscall: removes extra `0x42`). The plugin does the same without the script argument |
| `TESObjectDOOR` / `TESObjectACTI` type descriptors | `0x00F49650` / `0x00F496C0` | RTTI | RE: vtables `0x00DCA1FC` / `0x00DC900C` |

The Vault 101 gear door is an activator (`VaultGearDoor` `0x000201E6`, model `VGearDoor01.NIF`, script `VaultDoorSCRIPT` `0x000685E6`: `Activate` unless the action ref is the player), so it has an open state and `SetOpenState` opens it.

### Shared locks (`client/src/locks.cpp`)

RE, 2026-12-08. `GetLocked` eval `0x0050F380`, `GetLockLevel` eval `0x0050F430` and `Cmd_UnLock_Execute` `0x00527FB0` (from the command table, `tools/re/cmdtable.py`).

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `TESObjectREFR::GetLockData` | `0x004E75F0` | thiscall, `LockData*` | RE: extra `0x2A` (`0x0040A9F0`, `ExtraLock`, data at `+0x0C`); without one, the same on the door at the other end of extra `0x2B` (`0x0040AAC0`, `ExtraTeleport`, its data's `+0x00` is that door). So a load door can carry its lock on the far side |
| `LockData` | | layout | RE: `+0x00` `u8` level (`0x0041CCC0` adds the leveled bonus when flag `4` is set, at most 99), `+0x04` key (FOSE), `+0x08` flags (`1` locked, `4` leveled), `+0x0C` forced attempts (`0x0041CD50`: broken once it reaches 1, or 2 with the perk entry point `0x20`) |
| `LockData::SetLocked(bool)` | `0x0041CD30` | thiscall, `ret 4` | RE: true sets flag `1`; false clears it and the forced attempts |
| Lock changed | `0x004E8E10` | thiscall `(ref)` | RE: `MarkAsModified(0x1000)` (`vtbl+0x48`) on whichever ref holds the lock, this one or the teleport door |
| `TESObjectREFR` `vtbl+0xC8` | `0x004E6730` | thiscall `(ref, bool)` | RE: `UnLock` and `SetScale` call it with `1` after the change; it passes it on to the ref's parent and to `0x00455C50` |
| `BGSTerminal` unlocked | `0x004A85A0` | thiscall `(terminal, ref)`, bool | RE: the ref's terminal state byte (`0x0040BC20`): `0xFE` unlocked, `0xFF` as the base says (flag `2` at `+0x99`), anything else locked |
| `BGSTerminal` unlock | `0x004A85E0` | thiscall `(terminal, ref)` | RE: writes `0xFF` (when the base is unlocked) or `0xFE` through `0x004112D0`; `UnLock` follows it with `0x004A8460(ref, 0)` (cdecl: clears the hacking tries, `MarkAsModified(0x80000000)`) |
| `UnLock` body | `0x00527FF5..0x00528053` | code | RE: `GetLockData`; with one, `SetLocked(false)`, `0x004E8E10`, the owner part when its argument is set, and `vtbl+0xC8(1)`; without one, a terminal (`TERM` `0x17`) is unlocked as above. The plugin does the same without the owner part |

`GetLocked` also reads a broken lock as locked and, for a terminal, a lockout (`0x00774660(player, ref) == 2`). The plugin only shares the lock flag and the terminal's unlocked state: a lockout or a broken lock stays each player's own.

### Leveled actors (`client/src/leveled.cpp`)

RE, 2026-12-09. From the vtable of `ExtraLeveledCreature` (RTTI type descriptor `0x00F47E0C` → vtable `0x00DB6F6C`), the one constructor that uses it (`0x0041CF10`) and its callers.

In `Fallout3.esm` no placed actor has a leveled base: the 3069 leveled ones (878 `ACHR`, 2191 `ACRE`) are an `NPC_` or `CREA` whose template (`TPLT`) is an `LVLN` or `LVLC` (raiders, super mutants, mole rats). The game levels such an actor once, the first time it loads, and keeps the pick until its cell resets.

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `ExtraLeveledCreature` (extra `0x2E`, `0x14` bytes) | ctor `0x0041CF10` | layout | RE: `+0x0C` the actor's own base (the `NPC_`/`CREA`), `+0x10` what its template's list gave it. Getters `0x0040D2D0` (`+0x0C`) and `0x0040D2F0` (`+0x10`), thiscall on the `ExtraDataList`; the save keeps both (read back at `0x00419640`) |
| `ExtraDataList::GetByType(type)` | `0x0040A4C0` | thiscall, `ret 4` | RE: the presence bits at `+0x08` first (as `extraListHasType`), then the list |
| `TESObjectREFR::SetLeveledCreature(base, pick)` | `0x004E7A30` | thiscall, `ret 8` | RE: `MarkAsModified(0x40000)` and `0x0040D310` (creates or fills the extra; either one null removes it) |
| `TESObjectREFR::SetBaseForm(form)` | `0x004E8670` | thiscall, `ret 4` | RE: writes `ref+0x1C`, then `0x004540F0` and, for an actor, `vtbl+0x1F8` with the base's flag `0x200` |
| Level an actor | `0x0044FD40` | thiscall `(TESActorBaseData*, ref)`, `ret 4` | RE: `this` is the base's `TESActorBaseData` (`base+0x30`), whose `+0x24` is the template; nothing unless it is an `LVLC`/`LVLN` (`0x0044F600`) and the ref is not leveled yet (`0x004E7A00`). Rolls the list (`0x00456E80`, below), takes the actor's 3D away (`vtbl+0x1CC(0, 1)`), clears its inventory, builds the temporary base (`0x0044F620`), records `{base, pick}` (`SetLeveledCreature`), sets the temporary base (`SetBaseForm`) and builds the inventory again from it. Called on a first load (`0x0043E141`, `0x004F1251`, `0x0054DD19`, `0x005553B1`), by `PlaceLeveledActorAtMe` (`0x0052EE15`) and by a cell reset (`0x004D6C74`) |
| Roll the leveled list | `0x00456E80` | thiscall `(TESLeveledList*, ref, list* out)`, `ret 8` | RE: by the ref's level (`0x004EC070`, with its level modifier extra); appends one roll to `out` (vtable `0x00DBCB88`, a first node inline at `+0x04`: entry, next; an entry's `+0x04` is the form). Called from the leveling at `0x0044FDDE`, the plugin's hook: on a guest it replaces the roll with the host's pick, so the rest of the leveling builds that actor |
| Temporary base | `0x0044F620` | cdecl `(base, pick)` | RE: `CreateFormInstance(base's type)`, `CopyFrom(base)` (`vtbl+0x108`), then the copy's `TESActorBaseData` `vtbl+0x10(pick)` sets its template |
| Cell reset leveling | `0x004D6C1F..0x004D6C74` | code | RE: for a leveled actor whose respawn time has come (`0x006F5600`): `vtbl+0x1CC(0, 0)` (`Set3D`, `0x004FC020` for `Character`), `SetBaseForm(own base)`, `SetLeveledCreature(0, 0)`, deletes the old temporary base (`vtbl+0x10(1)`), and levels it again. The plugin does the same for an actor in the world, out of the world in between (below), and keeps the old temporary base |
| Enable / Disable at once | `0x004F91E0` / `0x004F9500` | thiscall `(ref)` | RE: what the queues' drain (`0x005190A0`, from `0x006E4960` every frame) runs for each ref queued by `0x00518FF0` / `0x00518F70`, holding the `CRITICAL_SECTION` at `0x01071C00` (`EnterCriticalSection` is the import at `0x00D9B09C`) |

### Equipping puppets (`client/src/game.cpp`)

RE, 2026-12-08, after the 0.2.2 session in Megaton: a puppet kept the bat in its hands for ten
minutes while its player held a BB gun, then a 10mm pistol, and only a new puppet showed the right
one. Not checked in game yet.

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `Actor::EquipItem` / `UnequipItem` queue | `0x007198E0` / `0x007133E0` | thiscall, `ret 0x18` | RE: for armor and weapons, when the actor has a process at level 0 or 1 (`proc+0x28 <= 1`), is not the player in menu mode (`0x00619160`), and bit `0x2` of `[0x01079858]+0x244` is clear, they only queue the change with `process->vtbl+0x178`; otherwise they run it at once |
| Equip / unequip at once | `0x00713470` / `0x0070DA60` | thiscall, `ret 0x18`, same 6 arguments | RE: the immediate halves above. The plugin calls them for puppets |
| `HighProcess` equip queue | `vtbl+0x178` (`0x0075DAC0`) queues into `proc+0x230`; `vtbl+0x170` (`0x00763190`) runs it | code | RE: each entry (`0x18` bytes: item, count, xData, equip flag, …) waits for its model task (`entry+0x14`, from `0x0075CE10`) before `0x00713470`/`0x0070DA60`. The high-process update (`0x00794040`) runs the queue for every actor in the high list |
| `TESObjectREFR::RemoveItem` | `vtbl+0x17C` | thiscall | RE: `Cmd_RemoveItem_Execute` (`0x0053A6EB`): `(item, xData, count, keepOwner, drop, dest, pos, rot, 1, 0)`. A weapon taken off a puppet leaves its inventory |
| `"Weapon"` node name | `0x0106E80C` (`NiFixedString*`, set at `0x00476DA9`) | data | RE: used by `0x006FC7B2`, `0x006FEE2B`, `0x0071736A` with `0x00AAB440` (find by name). In `skeleton.nif` the `Weapon` node is a child of `Bip01 R Hand` with no children of its own, and every weapon model checked (`10mmPistol`, `BBGun01`, `BaseballBat`) names it as parent (`Prn`). A model under it is a weapon in the hand |
| `NiNode` children | `+0xA0` (`NiAVObject**`), `+0xA6` (`u16` count); name `+0x08` | field | RE: `NiNode::GetObjectByName` (`vtbl+0x9C`, `0x0082E3B0`; `NiNode` vtable `0x00E213CC`) |
| The weapon's pose | `AnimData+0x4C + 2*type` (playing id) against `0x006FCB20(actor, group, 0, 0, 0)` (the id the engine picks now) | field | In game (2026-12-08): the model hangs from `Weapon` as a node named `Weapon  (<form id>)` right after the equip, yet a drawn pistol showed at the waist and a bat through the body. The `Weapon` node follows the animations. The idle has no weapon variants (the engine picks `0000` with a bat or a pistol drawn): the replay of a stale idle variant did not fix it |
| The weapon slot's holding pose | `Aim` (17) and `Holster` (23), both sequence type 4 | data | `Fallout - Meshes.bsa`, `characters\_male`: there is `2hmaim.kf`, `2hmholster.kf`, `1hpaim.kf`, `1hpholster.kf`, but no `2hmidle` or `1hpidle`. A drawn weapon is held by `Aim` in the weapon slot. In game (2026-12-08): a puppet's slot already plays the right `Aim` after its draw (`0311` with the bat, `0411` with the 10mm), yet the bat went through the body and the pistol did not show |
| Weapon bone parent | `HighProcess::0x0075A290(bool weaponOut, NiNode* root, AnimData*, Actor*)`, `ret 0x10` | code | RE: plays `Equip` or `Holster` (unless the slot already plays `Equip`/`Unequip`, whose sequence it then uses), then hangs the skeleton's `Weapon` bone (`process->vtbl+0x190`, cached at `proc+0x12C`) from the bone named by that sequence's anim group (`seq+0x74` → `TESAnimGroup+0x30`, the text after a `prn:` key, parsed at `0x0054C7EF`), found with `0x00AAB350(root, name, 1)`, through `NiNode::AttachChild` (`vtbl+0xDC`, `0x0082EB10`, takes the child from its old parent), then calls `0x007092C0(actor)`. The only reader of `+0x30`. Called by `vtbl+0x1C8` (`0x0075FE70`) for the player and from the high-process update (`proc+0xE2`/`+0xE3`, `0x0075FE4B`) for NPCs. `vtbl+0x454` (`0x007526F0`), which the plugin used to draw, only sets `proc+0x135` |
| `prn:` keys | `1hpequip` R Hand at 0.133 s, `Attach` 0.167; `1hpunequip`/`1hpholster` Pelvis, `Detach` 0.233; `2hmequip` R Hand, `Attach` 0.300; `2hmunequip`/`2hmholster` Spine2, `Detach` 0.867; `2hmaim` L Hand, `1hpaim` R Hand (never read) | data | KF text keys. A puppet drawn by playing `Equip` itself never had its bone moved: the bone stayed on the back or the pelvis while `Aim` keyed it as if in the right hand. The plugin now moves it at the `Attach`/`Detach` key. Not confirmed in game yet |
| `NiControllerSequence` text keys | `+0x20` `NiTextKeyExtraData*`: `+0x0C` count, `+0x10` `{float time, const char* text}[]` | field | RE: read at `0x0054C758` |
| `TESObjectWEAP::Fire(TESObjectREFR* shooter)` | `0x004BE1A0` | thiscall | RE: what `FireWeapon` (`0x0052F2B0`) runs (it queues the shot through `[0x0107A79C]` `0x006F21A0` when `0x00724400()` is true) and what an actor's attack event runs for animation types 3..12 (`0x0071F05F`; melee goes to `0x0071E7D0`). Types 10..12 (thrown, mines) take their own path at `0x004BE5DD`. For an actor other than the player the shot follows its projectile node's world rotation (`0x008236D0` at `0x004BE447`), so the pose aims it. The plugin fires a puppet's gun with it on each replayed attack (types 3..9). Not checked in game |
| Weapon animation type | `TESObjectWEAP+0xF4` (`u8`) | field | RE: read by `Fire` and the attack event. The anim id's high byte is one more (bat `03xx`, 10mm `04xx`) |
| Aim up and down | `HighProcess+0x1C4` (`BSAnimGroupSequence*[3]`: weapon slot, its Up, its Down), `+0x1D0` (smoothed pitch offset); `vtbl+0x420` (`0x00755380`, set one: `(index, seq)`), `vtbl+0x424` (`0x007553C0`, weight them: `(Actor*)`) | code | RE: the high-process update copies `AnimData` slots 4, 5, 6 into `+0x1C4` and calls `vtbl+0x424` (`0x0075B7D1`). Weights: pitch `rotX` (`ref+0x20`, read by `0x00765430`) plus the offset; below 0 the Up sequence, above 0 the Down one, each up to 1 over a game setting (`0x0107B78C`, `0x0107B798`); the weapon slot gets what is left. Every weapon-slot group G with Up and Down variants has them at G+1 (sequence type 5) and G+2 (type 6). The plugin plays them beside a puppet's aim and attacks and calls `vtbl+0x424` every frame. Not checked in game |
| `NiControllerSequence` weight | `+0x1C` (`float`) | field | RE: written by `0x007553C0` |
| `AnimData::PlayAnim(animId, flags, slot, ?)` | `0x00461690` | thiscall, `ret 0x10` | RE: the anim group table's `+0x0C` picks how. Kinds 0..2 (idles, movement, aims and their Up/Down, reloads, jams, recoil, firing loops): flags 1 starts it at once (`0x00460AF0`, `0x0045F220`), flags 0 queues it as the slot's next (`AnimData+0x9C + 2*slot`), any other flags do nothing. Kinds 3..9 (draws 3, holsters 4, attacks 5) start at once whatever the flags. Up to this fix the plugin asked for reloads with flags 2: logged as played, never shown |
| `NiControllerSequence` timing | `+0x28` frequency, `+0x2C` begin key time, `+0x30` end key time (`float`) | field | RE: `0x0046188A` (`end - begin`), `0x0075A394` (jump to the end) |
| `HighProcess::SetWeapon(entry, root)` | `vtbl+0x160` (`0x0075F5D0`) | thiscall | RE: frees the old entry (`proc+0x114`, the process's own copy: `0x0047FD30`, then the form heap) and keeps the new one. `Actor::EquipItemNow` for a weapon (case at `0x00713629`) goes through `0x0070DD00`, which takes the current weapon (`process->vtbl+0x148`) off with `UnequipItemNow` and then sets the new one with `actor->vtbl+0x3E4` |

### Downed players (`client/src/downed.cpp`)

RE, 2026-12-06 and 2026-12-09. Up to 2026-12-09 the plugin made the player essential, so that `Actor::Kill` left them down (life state 6) instead of dead. Seen in game that day (falls, two instances): down for 30 s as planned, but the down player had all their health back at once, and once up neither the death camera fix below nor anything else gave them their controls back (stuck on the spot until a load). The game's essential path was never written for the player. Since then the plugin keeps the player out of it: the player's `OnHealthDamage` hook holds a killing blow at 1 health, and the plugin turns off the controls a player who is down loses itself. The essential path is what NPCs are made for, though, and the puppets use it (below). Seen in game the same day: a puppet given `SetUnconscious` stood with its eyes closed instead of falling, and the HUD offered "Talk" on it.

| Symbol | Address | Kind | Source |
|---|---|---|---|
| `PlayerCharacter::OnHealthDamage(Actor* attacker, float damage)` | `vtbl+0x4A8` of `PlayerCharacter` (`0x00E18114`, slot `0x00E185BC`): `0x0076CC80` | thiscall, `ret 8` | RE: calls `Actor::OnHealthDamage` (`0x0071C320`), then `IsDead(0)`. Every actor-value change that lowers health (`0x006F51C1`, `0x006FABBD`, the player's own at `0x0076E402`..`0x0076EBCE`) calls the slot with the attacker and the (negative) change, after the change; a gain never does. The plugin's hook: while a teammate is up (or the player is down already), a player alive below 1 health gets back to 1 (`RestoreActorValue` `0x006F6120`) and the original is skipped, so `Kill` never runs |
| Puppet of a player who is down | — | plugin | Its base is its own clone (`kFlagDontSave`), made essential; restrained puppets are freed first (`SetRestrained(false)` `0x007010B0`: life state 0 from 5; `true`: 5, then the mover stopped), then `Kill(nullptr, 0)`: life state 6, knocked over by the game, down timer kept at 3600 s every frame. Up: the timer to 0, so the actor update gets it up from the ground; still 6 after 1.5 s: `SetLifeState(0)` and the health floor ourselves; not standing (life 6, or knocked state not 0) after 8 s: spawned again |
| `TESNPC::Activate(target, activator, u32, u32, u32)` | `vtbl+0x124` of `TESNPC` (`0x00DE4DE4`, slot `0x00DE4F08`): `0x00556810` | thiscall, `ret 0x14`, bool | RE: `TESObjectREFR::Activate` (`0x004EE34F..0x004EE36D`) calls the base's slot with the reference, the action ref and its own three arguments, after the reference's script. For an actor in life state 3 or 6 it only shows `sNoTalkUnConscious` (" is unconscious.", `0x00556966`), before any dialogue. The plugin's hook: the player activating a puppet that is down revives it instead |
| Activation types | `TESObjectREFR` `0x004EF470` (thiscall int) | code | RE: for an NPC: 0 the player, 2 dead (`IsDead(0)`, but not life state 6), 0xB a state 9 actor, 1 while sneaking (steal, pickpocket), 0xA essential, 7 otherwise. `0x010733C0` holds a `Setting*` per type (created at `0x00CDD420`; `Setting`: `+0x04` the text, `+0x08` the name, vtable `0x00DB3A94`): 1 `sTargetTypeTake`, 2 `Open`, 3 `Sit`, 4 `Activate`, 5 `Sleep`, 6 `Read`, 7 `sTargetTypeTalk` "Talk", 8 `OpenDoor`, 9 `Horse`, 10 `sTargetTypeCrown` "Talk", 11 `Vampire`, 12 `Equip`, 13 `Unequip`, 14 `Drink`, 15 `Eat` |
| HUD activation prompt | `0x0064A130` (cdecl `(ref, ?, ?)`), its type at `0x0064AEE8` (`call 0x004EF470`, `ecx` the reference) | code | RE: the callers pass `HUDMainMenu+0x188` (the reference under the crosshair, `0x0064BFB9`). Names the prompt (tile trait `0xFC4`, `Tile::SetString` `0x00BF11A0`) with the type's setting text (`0x0064B259`); a dead actor gets `sSearch` (`0x00F654A8`), stealing `sSteal`/`sPickpocket`. The plugin's hook on the call puts "Revive" in types 7 and 10 while the reference is a puppet that is down, and the game's texts back for anything else |
| Knocked states | `HighProcess+0x13C` (names at `0x00F50BD8`) | field | RE: 0 normal, 1 explode, 2 explode lead-in, 3 knocked out, 4 knock-out lead-in, 5 get-up queued, 6 getting up. `HighProcess::UpdateKnockState(actor)` (`vtbl+0x418`, `0x00758C40`) knocks an actor over (3, ragdoll at once; or 4) when life state is 6, or fatigue (`0x16`) is below 0, or `vtbl+0x234` (`0x006F9F80`); in 3 it stays while any still holds, then queues the get-up. Nothing when `0x006F5830` says no (dead, `vtbl+0x4A4`, base flag bit 26 "no knockdowns", process state 9, `AnimData+0x116` not `0xFF`): knocked state 0. `SetUnconscious` (3) is none of these, so it never knocks an actor over |
| `PushActorAway` | `0x0052D040` → `HighProcess vtbl+0x414` (`0x00758A20`, `(actor, NiPoint3 from, float force)`, `ret 0x14`) | command | RE, not used: with a ragdoll, knocked state 2, the ragdoll made dynamic (`0x008D7B90`) and pushed (`0x005700F0`); without one, the character controller pushed |
| `Actor::Resurrect` | `vtbl+0x324` (`0x007081B0`, `ret 0xC`) | thiscall | RE, not used: `SetLifeState(0)`, then with an animation the ragdoll made dynamic and knocked state 3, so the actor gets up from where it lay |
| `PlayerCharacter` controls | `+0x5DC` (`uint8_t`: `0x01` move, `0x02` look, `0x04` Pip-Boy, `0x08` fight, `0x10` POV, `0x20` activate, `0x40` sneak) | field | RE: `DisablePlayerControls` (`0x00527950`) calls `0x00784160(bool disable, uint8_t mask)` (thiscall, `ret 8`), which ors or clears the mask and calls `0x00780C20(mask)`: stores it, sets the HUD (`0x0064DE10`, `0xC` with move off), puts the weapon away with fight off (`0x006FEF60(0)`), ends sneaking with sneak off. The game saves the byte (`0x00771148`) and loads it (`0x00777222`), so the plugin gives its bits back before every save. A player who is down loses move, look, Pip-Boy, fight and activate; the plugin's cutscene test (move off) leaves out the bits it set itself |

| `Actor::Kill(Actor* killer, float damage)` | `0x0071AC50` | thiscall, `ret 8` | RE: returns at once when `IsDead(0)` (so nothing kills an actor that is down), and for a child (`vtbl+0x1A0`, `0x00728B70`: a body part named `child`), unless the player. With `bEssentialTakeNoDamage:GamePlay` (`0x0107BB1C`, default 1) and the base's essential flag: unless the life state is already 3 or 5, sets the down timer to `fEssentialDeathTime` (`0x00F61E68`, 10 s) with `process->vtbl+0xE8`, calls `0x006FD7A0(1)` (not a knockdown: the health floor again, for an essential actor whose `+0xF8` byte is set), `SetLifeState(6)`, drops the weapon (`0x007092C0`), the health floor (`0x006F6A80`), and shows `"%s %s"` with `sEssentialCharacterDown` ("is unconscious."); no death. Nothing here gives back full health; where the player's full health seen in game came from was not found |
| `Actor::OnHealthDamage` | `vtbl+0x4A8` (`0x0071C320`) | thiscall | RE: below 1 health calls `Kill`, so every killing blow (hits, falls, explosions, `DamageActorValue`) goes through it |
| `Actor::IsEssential` | `0x006F4A10` | thiscall | RE: `TESActorBaseData` flags (`base+0x34`) bit `0x2`, of the base or its leveled original; inlined in `SetLifeState` and `0x00716D90` too, so the player is made essential with the bit itself |
| `Cmd_SetEssential` | `0x00528EA0` | command | RE: `0x0044F750(base+0x30, 2, value, 1)`: sets the flag and marks the form changed |
| `Actor::SetLifeState(state)` | `0x006FD990` | thiscall | RE: an essential actor asked for 1 or 2 gets 6. 6 needs `0x006F5830` (can be unconscious): false when `IsDead(1)`, when `vtbl+0x4A4` (player: `PlayerCharacter+0x5DC & 1`, movement controls disabled), base flag bit 26, `process->vtbl+0x3E0() == 9`, … ; otherwise the state becomes 0. From 0 to 1, 2 or 6 it first stops the actor's mover (`0x007DF740` on `actor+0x184`); nothing undoes that on the way back to 0 |
| Life states | `actor+0xFC` | field | 0 alive, 1 dying, 2 dead, 3 unconscious (`SetUnconscious`), 5 restrained, 6 essential down. `IsDead(0)` counts 1, 2 and 6, so the AI takes a downed actor for dead |
| Down timer | `HighProcess+0xA4` (`float`): get `vtbl+0xE4` (`0x0073AEA0`), set `vtbl+0xE8` (`0x0073AEB0`), tick `vtbl+0xE0` (`0x00749FB0`, minus the frame time `0x01090BAC`) | field | RE: `0x00711D60` ticks it only while the knocked state (`process->vtbl+0x408`, `HighProcess+0x13C`) is 3 or 1; at 0 or below: `SetLifeState(0)`, then `0x006F6A80` (health back up to 1 when it fell below 0, and every limb condition restored by 1000) |
| `Actor::SetUnconscious(bool)` | `0x00701080` | thiscall | RE: `SetLifeState(3)`, or `SetLifeState(0)` from 3. `Cmd_SetUnconscious` (`0x00534FE0`) also calls `vtbl+0x428(0)`, `process->vtbl+0x60C(0x800)`, `+0x710(0)`, `StopMoving`, `process->vtbl+0x334(-1.0f)`. Puppets of downed players used it up to 2026-12-09: it closes the actor's eyes but leaves it standing (see knocked states) |
| Player death reload | `fPlayerDeathReloadTime` (`0x00F5EC10`, 5 s) | setting | RE: `PlayerCharacter` update (`0x0078B1A7`): only life states 1 and 2 start the timer at `0x00F6EA20`, then the load menu; a player down (6) never gets there |
| Player death camera | `0x007D08A0` | thiscall `(VATSCameraData*)` at `0x0108D098` | RE, 2026-12-09, after a downed host stayed in slow motion without controls once up: the `PlayerCharacter` update (`0x0078AD15..0x0078AD52`) starts it every frame while `IsDead(0)`, which counts a player who is down (6), unless the camera already plays an entry of type `0xF` (`0x007CF350` gives the entry playing, mode `4` at `0x0108D0A0`). It slows time through the global time multiplier (`0x01090BA0`, setter `0x0086C220(float, bool)`, what `sgtm` calls). Only loading a game ends it (`0x006D4C91`: `0x007D0710(1, 0)`, `SetMode(0)` `0x007CFB90`, time multiplier `1.0`). A hook on the call at `0x0078AD52` kept it away from a player who is down, but they stayed stuck once up all the same; a player the plugin holds down is alive, so it never starts |

### Shared props (`client/src/props.cpp`)

RE, 2026-12-05.

| Symbol | Address | Kind | Source |
|---|---|---|---|
| Form type names | `0x00F4A74C`, 12-byte entries by type (`+0` name) | data | RE: `TESObjectREFR::Activate` prints `"'%s' activated %s '%s'"` with `[type*12 + 0x00F4A74C]`. `0x1D` `INGR`, `0x1E` `LIGH`, `0x1F` `MISC`, `0x20` `STAT`, `0x22` `MSTT`, `0x2E` `KEYM`, `0x31` `NOTE` |
| `SetPosAxis` and the physics body | `0x00522910` | cdecl | RE: `TESObjectREFR::SetPos` (`0x004EEAE0`) with the new vector, then the 3D root (`vtbl+0x1D0`) gets the translation at `+0x58`, `0x008DA3B0(node, 1)` moves its havok body, and `0x008264C0` updates the node. So `SetPos`/`SetAngle` put a loose object, body included, where they say |
| `MoveTo` core | `0x00528730` | cdecl | RE: `Cmd_MoveTo_Execute` (`0x00528A60`). Not used: it needs a target reference. In the same cell it does what `SetPosAxis` does to the 3D (translation and rotation at `+0x34`, `0x008DA3B0(node, 1)`, `0x008264C0`), then sets the character controller's position (`0x00764EA0`, `0x004E6580`) and refreshes an actor's process. So `SetPos` on a corpse moves it as `MoveTo` does |
| Havok body reset | `0x008DA3B0(node, bool children)` | cdecl | RE, 2026-12-30: sets flag `0x40` (bhkCollisionObject "reset": the rigid body is put back where its node is) on the node's collision object (`node+0x1C`, `vtbl+0x38`), then on every child's when the bool is set. A corpse's bones are children of its 3D root, so moving the root takes every ragdoll body with it. Not confirmed in game |
| Enable / cancel a queued disable | `0x00518FF0` / `0x00519040` | cdecl `(ref)` | RE: `Cmd_Enable_Execute` (`0x00523BD0`) calls `0x00519040` (takes the ref out of the disable and delete queues at `0x01071BAC`, `0x01071BBC`, `0x01071BC8`, `0x01071BF0`), then `0x00518FF0` when flag `0x800` is set |

Pushable clutter is `MSTT` (`Tire01` `0x0001D0DD`, `ShoppingCart01` `0x0001D357`, `Barrel01` `0x00014E7E`, `TrafficCone01` `0x00020564`); the `STAT` look-alikes (`Tire01Static`, `TireStack01`) never move.

### Clock, sky, V.A.T.S. and menu pictures (`client/src/clock.cpp`, `client/src/game.cpp`, `client/src/native_ui.cpp`)

RE, 2026-12-30. Not confirmed in game yet.

| Symbol | Address | Kind | Source |
|---|---|---|---|
| Time globals | `0x01079F68` | data | RE: filled by `0x006E2840` with `LookupFormByID(0x35..0x3A)`: `+0x00` GameYear, `+0x04` GameMonth, `+0x08` GameDay, `+0x0C` GameHour, `+0x10` GameDaysPassed, `+0x14` TimeScale (each a `TESGlobal*`, its float at `+0x24`). `GetCurrentTime` (`0x0050F250`) reads GameHour through `0x006E2A90` |
| Clock update | `0x006E28B0` | thiscall `(TimeGlobals*, float realSeconds)`, ret 4 | RE: adds `TimeScale * seconds / 3600` hours to GameHour, rolls the day, month and year over, and adds the same over 24 to GameDaysPassed. A guest's clock goes forward through it |
| Sky | `0x0043C230` | cdecl `Sky* ()` | RE: `Sky+0x10` current weather, `+0x14` the one it changes from, `+0x18` default, `+0x1C` override |
| ForceWeather | `0x0057DD70` | thiscall `(Sky*, TESWeather*, bool override)`, ret 8 | RE: `Cmd_ForceWeather_Execute`. Sets the current weather (and `+0x1C` with the bool, `+0x18` without), clears `+0x14` and puts the change at its end (`+0xF4` = 1): the sky shows it at once |
| SetWeather with override | `+0x1C`, then `0x0057ACD0` | thiscall `(Sky*, bool)`, ret 4 | RE: `Cmd_SetWeather_Execute` (`0x00531040`) with the flag writes the weather to `+0x1C` and calls `0x0057ACD0(true)`; the sky then changes to it over time. `ReleaseWeatherOverride` (`0x00531170`) writes `+0x1C` = 0. Weather form type `0x35` |
| Menu image file lookup | `0x00BFD588..0x00BFD63F` | code | RE, 2026-12-30: a tile image builds `"Data\Textures\" + filename`, tries the texture cache (`0x00829350`), then `FileFinder::FindFile(path, out, 6, -1)` (`0x00BC7D50` on `[0x011785D0]`); not found → the path becomes `sMissingImage` (`[0x00F62E20]`, `Data\Textures\Interface\Shared\missing_image.dds`, the "PIP-OS error -26 file not found" picture) |
| FindFile flags and archive invalidation | `0x00BC7A40`; `bUseArchives` byte `0x01069080`, `bInvalidateOlderFiles` byte `0x01069081` | thiscall | RE, 2026-12-30: flag `1` clear → search the BSAs first (`0x00BCB4A0`). Then, if `bUseArchives` is on and `bInvalidateOlderFiles` off, the flags stay; flag `2` set skips the loose `_access` check and flag `4` the extra search paths. So with Fallout.ini's `bInvalidateOlderFiles=0` a menu never finds a loose texture. The bytes are set from the `[Archive]` settings by `0x006E4E40` (`0x00BC8960`, `0x00BC8A10`). The plugin sets `0x01069081` to 1, as a mod manager's archive invalidation does |
| V.A.T.S. entry | call at `0x0078A2EC` to `0x00693AA0` | cdecl `bool ()` | RE: the only call, from the player's V.A.T.S. key handling (`GetControlState(0x10, 1)`, the fight control bit `[player+0x5DC] & 8`, the mode at `0x0108D0A0`). False plays `UIVATSEnterFail` (`0x0078A3D8`), as when no target is in sight. Hooked: false while someone else is in the game |

## Known from FOSE, not used yet

| Symbol | Address | Source |
|---|---|---|
| `g_dataHandler` | `0x0106CDCC` | FOSE GameAPI.cpp |
| `g_saveLoadGame` | `0x01079CA4` | FOSE GameAPI.cpp |
| `g_saveGameManager` | `0x010799FC` | FOSE GameAPI.cpp |
| `CreateFormInstance` | `0x0043CDA0` | FOSE GameAPI.cpp |
| `ExtractArgs` | `0x00517950` | FOSE GameAPI.cpp |
| `ConsoleManager::GetSingleton` | `0x0062B5D0` | FOSE GameAPI.cpp |
| `g_interfaceManager` | `0x01075B24` | FOSE GameInterface.cpp |
| `g_MenuVisibilityArray` (bool[0x3C]) | `0x011797C4` (indexed by `menuType - 0x3E9`; folded base `0x011793DB + menuType`) | RE: `0x0061AD1D`, `0x00BFC1FF`, `0x00BFC39F`, `0x00BFD137` |
| `g_OSGlobals` | `0x0107A0D4` | FOSE GameOSDepend.cpp |
| `g_OSInputGlobals` | `0x011795C4` | FOSE GameOSDepend.cpp |

## Layouts

| Type | Field | Offset | Source |
|---|---|---|---|
| `TESForm` | `typeID` (u8) | `0x04` | FOSE GameForms.h |
| `TESForm` | `flags`: `0x20` deleted, `0x800` disabled | `0x08` | FOSE GameForms.h (offset); RE `0x00539E80` (`0x20`); record flag "initially disabled" (`0x800`) |
| `TESForm` | `refID` | `0x0C` | FOSE GameForms.h |
| `TESObjectREFR` | `baseForm` | `0x1C` | FOSE GameObjects.h (static_assert) |
| `TESObjectREFR` | `rotX, rotY, rotZ` (radians) | `0x20` | FOSE GameObjects.h |
| `TESObjectREFR` | `posX, posY, posZ` | `0x2C` | FOSE GameObjects.h |
| `TESObjectREFR` | `parentCell` | `0x3C` | FOSE GameObjects.h |
| `TESObjectREFR` | size | `0x54` | FOSE GameObjects.h (static_assert) |
| `TESObjectCELL` | `objectList` (`tList<TESObjectREFR>`, first node inline) | `0xAC` | FOSE GameForms.h |
| `TESObjectCELL` | `worldSpace` (NULL for interiors) | `0xC0` | FOSE GameForms.h |
| `MobileObject` | size | `0x80` | FOSE GameObjects.h |
| `PlayerCharacter` | `playerMover` | `0x184` | FOSE GameObjects.h |

## To find (M1 and later)

Use Ghidra on the patched exe with FOSE's RTTI table (`GameRTTI_1_7_3.inl`) to name vtables, and
New Vegas research (xNVSE, JIP LN) as a map of the same engine one version later.

- ~~Main loop~~ (found: "Frame and save hooks")
- Cell attach/detach (`TES::...` grid change, interior load)
- ~~`SetPos`, `SetAngle`~~ (found: "Puppets"); `MoveTo`; `Update3D`
- Actor movement flags / `ActorMover` → animation group selection
- Equip/unequip on actors; weapon drawn state
- Actor damage entry point (`Actor::DamageActorValue`/hit data), kill, knockdown
- ~~Save hook, before the write~~ (found: "Frame and save hooks"); after the write
- Menu open/close (pause detection), loading screen begin/end
- VATS activation, death menu, wait/sleep menu
