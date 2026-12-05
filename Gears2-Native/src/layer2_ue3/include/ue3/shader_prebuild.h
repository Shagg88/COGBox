// Layer 2 (Unreal Engine 3 on the 360). May include layer 0-1 headers only.
#pragma once

#include <filesystem>
#include <string_view>

// The game's file opens (SDK patch 32's file-open observer; without it these do nothing). 0.7.3: the package shader
// reader that was here is removed; this now installs the observer for the package log (--ue3_package_log).
// Call at start (OnPostSetup).
void Ue3InstallShaderPrebuildIfRequested();

// Chained file-open listeners, called for every file the game opens.
void Ue3ShaderPrebuildChainFileOpened(void (*listener)(std::string_view, const std::filesystem::path*));
