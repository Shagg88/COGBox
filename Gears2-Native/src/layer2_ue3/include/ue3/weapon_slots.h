// Layer 2 (Unreal Engine 3 on the 360). May include layer 0-1 headers only.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/input/device_assignment.h>   // KeyboardMouseUser
#include <rex/input/input.h>               // X_INPUT_GAMEPAD_*
#include <rex/logging/macros.h>
#include <ue3/objects.h>   // the game's own ue3::obj (Gears 3 builds its own copy with the same calls)

#ifdef _WIN32
#include <windows.h>
#endif

// SDK patch 143 (mouse wheel weapon cycling, Gears 1 / 2 / 3; Judgment only uses WheelInPlayTick): the wheel skips the weapon slots the keyboard/mouse
// player has nothing in. Every 125 ms the player's inventory (Pawn.InvManager -> InventoryManager.InventoryChain ->
// Inventory.Inventory ...) is walked and each weapon's attachment slot read - the weapon class's byte property whose
// enum names a shoulder (Gears 2 / 3: GearWeapon.CharacterSlot, enum EAttachSlot; not WeaponType, whose WT_Holster
// would match "Holster"). The slot names map to the d-pad buttons
// (keys 1-4): Left* -> left, Right* -> right, *Holster* -> down (pistol), *Belt* -> up (grenades). The filled ones go to
// the SDK's keyboard/mouse driver (rex_input_set_wheel_weapon_slots, looked up by name: an older runtime only lacks it);
// a lookup not found sends -1 (not known), so the wheel steps through every slot as before; no player in play (a menu,
// no pawn, the game paused) sends 0, so the wheel does nothing there.
// The slot of the weapon in hand (InventoryManager.PendingWeapon while switching, else Pawn.Weapon) goes there too
// (rex_input_set_wheel_current_slot), so the wheel goes on from it after the game switched weapon itself.
// Read-only; one log line per inventory change.
#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace ue3 {

using SetWheelWeaponSlotsFn = void (*)(int);
inline SetWheelWeaponSlotsFn WheelWeaponSlotsFn() {
#ifdef _WIN32
  static SetWheelWeaponSlotsFn fn = [] {
    HMODULE rt = GetModuleHandleW(L"rexruntime.dll");
    if (!rt) rt = GetModuleHandleW(L"rexruntimerd.dll");   // the RelWithDebInfo runtime's name
    return rt ? reinterpret_cast<SetWheelWeaponSlotsFn>(GetProcAddress(rt, "rex_input_set_wheel_weapon_slots")) : nullptr;
  }();
  return fn;
#else
  // COGBox-linux: the runtime (librexruntime.so) exports it on Linux too; it was never looked up here
  static SetWheelWeaponSlotsFn fn = reinterpret_cast<SetWheelWeaponSlotsFn>(dlsym(RTLD_DEFAULT, "rex_input_set_wheel_weapon_slots"));
  return fn;
#endif
}

inline SetWheelWeaponSlotsFn WheelCurrentSlotFn() {
#ifdef _WIN32
  static SetWheelWeaponSlotsFn fn = [] {
    HMODULE rt = GetModuleHandleW(L"rexruntime.dll");
    if (!rt) rt = GetModuleHandleW(L"rexruntimerd.dll");
    return rt ? reinterpret_cast<SetWheelWeaponSlotsFn>(GetProcAddress(rt, "rex_input_set_wheel_current_slot")) : nullptr;
  }();
  return fn;
#else
  // COGBox-linux: the runtime (librexruntime.so) exports it on Linux too; it was never looked up here
  static SetWheelWeaponSlotsFn fn = reinterpret_cast<SetWheelWeaponSlotsFn>(dlsym(RTLD_DEFAULT, "rex_input_set_wheel_current_slot"));
  return fn;
#endif
}

struct WeaponSlotProps {
  uint32_t weaponClass = 0, inventoryClass = 0, invManagerClass = 0;   // set by the caller's class lookup
  int invManager = -1, chain = -1, next = -1, slot = -1;
  int weapon = -1, pendingWeapon = -1;   // Pawn.Weapon, InventoryManager.PendingWeapon (-1: the current slot is not sent)
  std::vector<std::string> slotNames;
  std::array<uint16_t, 64> button{};   // slot value -> d-pad button (0: none)
  bool ok = false;
};

// Once the classes are known. `game` prefixes the log lines.
inline void WeaponSlotsFindProps(const char* game, WeaponSlotProps& w, uint32_t pawnClass) {
  w.invManager = pawnClass ? obj::PropertyOffset(pawnClass, "InvManager") : -1;
  w.chain = w.invManagerClass ? obj::PropertyOffset(w.invManagerClass, "InventoryChain") : -1;
  w.next = w.inventoryClass ? obj::PropertyOffset(w.inventoryClass, "Inventory") : -1;
  w.weapon = pawnClass ? obj::PropertyOffset(pawnClass, "Weapon") : -1;
  w.pendingWeapon = w.invManagerClass ? obj::PropertyOffset(w.invManagerClass, "PendingWeapon") : -1;
  std::string prop;
  w.slot = w.weaponClass ? obj::FindEnumProperty(w.weaponClass, "Shoulder", &prop, &w.slotNames) : -1;
  std::string map;
  uint16_t mapped = 0;   // the d-pad buttons some slot name maps to
  for (size_t i = 0; i < w.slotNames.size() && i < w.button.size(); i++) {
    const std::string& n = w.slotNames[i];
    uint16_t b = 0;
    if (n.find("Holster") != std::string::npos) b = rex::input::X_INPUT_GAMEPAD_DPAD_DOWN;
    else if (n.find("Belt") != std::string::npos) b = rex::input::X_INPUT_GAMEPAD_DPAD_UP;
    else if (n.find("Left") != std::string::npos) b = rex::input::X_INPUT_GAMEPAD_DPAD_LEFT;
    else if (n.find("Right") != std::string::npos) b = rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT;
    w.button[i] = b;
    mapped |= b;
    map += (map.empty() ? "" : ", ") + std::to_string(i) + " " + n +
           (b == rex::input::X_INPUT_GAMEPAD_DPAD_DOWN    ? " = d-pad down"
            : b == rex::input::X_INPUT_GAMEPAD_DPAD_UP    ? " = d-pad up"
            : b == rex::input::X_INPUT_GAMEPAD_DPAD_LEFT  ? " = d-pad left"
            : b == rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT ? " = d-pad right"
                                              : "");
  }
  w.ok = w.invManager >= 0 && w.chain >= 0 && w.next >= 0 && w.slot >= 0 &&
         // left, right and the holster must all be named, or this is not the attachment slot: leave the wheel alone
         (mapped & (rex::input::X_INPUT_GAMEPAD_DPAD_LEFT | rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT |
                    rex::input::X_INPUT_GAMEPAD_DPAD_DOWN)) == (rex::input::X_INPUT_GAMEPAD_DPAD_LEFT |
                    rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT | rex::input::X_INPUT_GAMEPAD_DPAD_DOWN) && WheelWeaponSlotsFn();
  REXLOG_INFO("{} wheel weapon slots: InvManager +0x{:X}, InventoryChain +0x{:X}, Inventory +0x{:X}, Weapon +0x{:X}, "
              "PendingWeapon +0x{:X}, {} +0x{:X} ({}) - {}{}",
              game, w.invManager, w.chain, w.next, w.weapon, w.pendingWeapon, prop.empty() ? std::string("slot") : prop,
              w.slot, map,
              w.ok ? "the wheel skips empty slots"
              : !WheelWeaponSlotsFn() ? "this runtime has no rex_input_set_wheel_weapon_slots: the wheel steps through every slot"
                                      : "not all found: the wheel steps through every slot",
              w.ok && w.weapon >= 0 && WheelCurrentSlotFn() ? "; it follows the weapon in hand" : "");
}

// The keyboard/mouse player's pawn, or 0 when that player has none or the game is paused (WorldInfo.Pauser set: the
// pause menu). The player chain as the caller found it; `controllerId` = LocalPlayer.ControllerId; `worldInfoOfActor` /
// `pauser` = Actor.WorldInfo / WorldInfo.Pauser (-1: not known, never paused).
inline uint32_t WheelPlayerPawn(uint32_t engineGlobal, int gamePlayers, int actorOfPlayer, int controllerId,
                                int pawnOfController, int worldInfoOfActor, int pauser, uint32_t localPlayerClass,
                                uint32_t playerControllerClass, uint32_t pawnClass) {
  const int user = rex::input::KeyboardMouseUser();
  const uint32_t engine = obj::Read32(engineGlobal);
  if (user < 0 || !engine) return 0;
  const uint32_t data = obj::Read32(engine + uint32_t(gamePlayers));
  const uint32_t count = (std::min<uint32_t>)(obj::Read32(engine + uint32_t(gamePlayers) + 4), 4);
  for (uint32_t i = 0; data && i < count; i++) {
    const uint32_t lp = obj::Read32(data + 4 * i);
    if (!lp || !obj::IsA(lp, localPlayerClass) || obj::Read32(lp + uint32_t(controllerId)) != uint32_t(user)) continue;
    const uint32_t pc = obj::Read32(lp + uint32_t(actorOfPlayer));
    if (!pc || !obj::IsA(pc, playerControllerClass)) return 0;
    if (worldInfoOfActor >= 0 && pauser >= 0)
      if (const uint32_t wi = obj::Read32(pc + uint32_t(worldInfoOfActor)); wi && obj::Read32(wi + uint32_t(pauser)))
        return 0;
    const uint32_t pawn = obj::Read32(pc + uint32_t(pawnOfController));
    return pawn && obj::IsA(pawn, pawnClass) ? pawn : 0;
  }
  return 0;
}

// Judgment (one slot, Y): no inventory to read - only "a player in play" (-1: every notch presses Y) or not (0: a menu,
// no pawn, paused - the wheel does nothing). Same arguments as WheelPlayerPawn. Call every 125 ms or so.
inline void WheelInPlayTick(uint32_t engineGlobal, int gamePlayers, int actorOfPlayer, int controllerId,
                            int pawnOfController, int worldInfoOfActor, int pauser, uint32_t localPlayerClass,
                            uint32_t playerControllerClass, uint32_t pawnClass) {
  static int sent = -1;
  const bool known = gamePlayers >= 0 && actorOfPlayer >= 0 && controllerId >= 0 && pawnOfController >= 0 &&
                     rex::cvar::Query<bool>("mnk_wheel_weapon_cycle");
  const int now = !known || WheelPlayerPawn(engineGlobal, gamePlayers, actorOfPlayer, controllerId, pawnOfController,
                                            worldInfoOfActor, pauser, localPlayerClass, playerControllerClass,
                                            pawnClass)
                      ? -1
                      : 0;
  if (now == sent) return;
  sent = now;
  if (SetWheelWeaponSlotsFn fn = WheelWeaponSlotsFn()) fn(now);
}

// Gears 1 / 2 / 3. Same player arguments as WheelPlayerPawn. Call every 125 ms or so.
inline void WeaponSlotsTick(const char* game, const WeaponSlotProps& w, uint32_t engineGlobal, int gamePlayers,
                            int actorOfPlayer, int controllerId, int pawnOfController, int worldInfoOfActor, int pauser,
                            uint32_t localPlayerClass,
                            uint32_t playerControllerClass, uint32_t pawnClass) {
  static std::string last;
  static int sent = -1;   // the filled slots last sent (-1: not known, the runtime's start state)
  // -1: not known (the wheel steps through every slot); 0: no player in play (a menu): the wheel does nothing
  auto clear = [&](int filled) {
    if (sent != filled) {
      if (SetWheelWeaponSlotsFn fn = WheelWeaponSlotsFn()) fn(filled);
      if (SetWheelWeaponSlotsFn fn = WheelCurrentSlotFn()) fn(-1);
    }
    sent = filled;
    last.clear();
  };
  if (!w.ok || gamePlayers < 0 || actorOfPlayer < 0 || controllerId < 0 || pawnOfController < 0 ||
      !rex::cvar::Query<bool>("mnk_wheel_weapon_cycle"))
    return clear(-1);
  // no player in play (a menu, no pawn, paused): the wheel does nothing
  const uint32_t pawn = WheelPlayerPawn(engineGlobal, gamePlayers, actorOfPlayer, controllerId, pawnOfController,
                                        worldInfoOfActor, pauser, localPlayerClass, playerControllerClass, pawnClass);
  const uint32_t im = pawn ? obj::Read32(pawn + uint32_t(w.invManager)) : 0;
  if (!im || (w.invManagerClass && !obj::IsA(im, w.invManagerClass))) return clear(0);
  uint16_t filled = 0;
  std::string now;
  uint32_t inv = obj::Read32(im + uint32_t(w.chain));
  for (int guard = 0; inv && guard < 32; guard++, inv = obj::Read32(inv + uint32_t(w.next))) {
    if (!obj::IsA(inv, w.weaponClass)) continue;
    const uint32_t v = obj::Read32(inv + uint32_t(w.slot)) >> 24;   // a byte (the word's first)
    if (v < w.button.size()) filled |= w.button[v];
    now += (now.empty() ? "" : ", ") + obj::ObjectName(obj::ClassOf(inv)) + " " +
           (v < w.slotNames.size() ? w.slotNames[v] : std::to_string(v));
  }
  if (!filled) return clear(0);
  if (SetWheelWeaponSlotsFn fn = WheelWeaponSlotsFn()) fn(filled);
  // The weapon in hand, or the one being switched to; a weapon in no d-pad slot (a heavy weapon) sends -1: the wheel
  // keeps the slot it had.
  uint32_t cur = w.pendingWeapon >= 0 ? obj::Read32(im + uint32_t(w.pendingWeapon)) : 0;
  if (!cur || !obj::IsA(cur, w.weaponClass)) cur = w.weapon >= 0 ? obj::Read32(pawn + uint32_t(w.weapon)) : 0;
  int current = -1;
  if (cur && obj::IsA(cur, w.weaponClass)) {
    const uint32_t v = obj::Read32(cur + uint32_t(w.slot)) >> 24;
    if (v < w.button.size() && w.button[v]) current = w.button[v];
    now += " | in hand " + obj::ObjectName(obj::ClassOf(cur));
  }
  if (SetWheelWeaponSlotsFn fn = WheelCurrentSlotFn()) fn(current);
  sent = filled;
  if (now == last) return;
  last = now;
  REXLOG_INFO("{} wheel weapon slots: {} -> filled{}{}{}{}, current {}", game, now,
              filled & rex::input::X_INPUT_GAMEPAD_DPAD_LEFT ? " left" : "", filled & rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT ? " right" : "",
              filled & rex::input::X_INPUT_GAMEPAD_DPAD_DOWN ? " down" : "", filled & rex::input::X_INPUT_GAMEPAD_DPAD_UP ? " up" : "",
              current == rex::input::X_INPUT_GAMEPAD_DPAD_LEFT    ? "left"
              : current == rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT ? "right"
              : current == rex::input::X_INPUT_GAMEPAD_DPAD_DOWN  ? "down"
              : current == rex::input::X_INPUT_GAMEPAD_DPAD_UP    ? "up"
                                                                  : "none");
}

}  // namespace ue3
