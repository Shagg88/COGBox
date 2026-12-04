# Graphics card minimums (DirectX 12 Shader Model, Vulkan version)

Discord #help, 4 Dec 2026: a laptop's D3D12 renderer refused to start with "Shader Model 6.5 or newer is not available
(highest 6.3, Direct3D 12 runtime: Agility SDK (bundled))", and the Vulkan renderer wants Vulkan 1.3. The player asked
for DirectX 11 or an older Vulkan. What each minimum is for, what 0.7.2 changes, and what a lower Vulkan would take.

## DirectX 12: Shader Model 6.2 (was 6.5)

Where: `Gears2-Native/src/layer0_xenos/renderer/d3d12_backend.cpp` (`Init`), `dxc_compiler.cpp` (profile and cache
tag), `gpu::g_dxil_shader_model`. The SDK's own D3D12 presenter uses DXBC (Shader Model 5.1) and asks for nothing more.

Why 6.5 was the floor: history, not a feature. 0.6.0 compiled everything as 6.6; 0.6.1 (a 6.5 card) found that nothing
needed 6.6 and added a 6.5 path. Nobody had a 6.3 / 6.4 report then.

What the shaders need (checked 4 Dec with DXC 1.8.2407, the flags COGBox uses: `-HV 2021 -Gis -denorm ftz`):

- Every built-in shader (`builtin_shaders.h`, SMAA / T2x passes, the colour and scaled-chunk composites as
  `shadow_renderer.cpp` builds them) compiles for `vs/ps/gs/cs_6_0` to `_6_6` with the same result: none uses wave,
  16-bit, 64-bit, barycentric, view-ID or 6.6 (dynamic resources, `IsHelperLane`, packed 8-bit) features.
- The HLSL path for the games' shaders (`hlsl.cpp`): a search finds only Shader Model 5 era intrinsics
  (`f32tof16`, `firstbithigh`, `InterlockedOr/And`, `precise`, `discard`). Its output was not compiled at 6.2 - 6.4 here
  (that needs the game's shaders); the DXBC path (`--gow2_renderer_shader_backend=dxbc`, Gears 1 and Judgment's
  default) does not use DXIL at all.
- `-denorm ftz` (the games' float rules) needs Shader Model 6.2, so 6.2 is the new floor; 6.0 / 6.1 would need that
  flag dropped (denormals then follow the driver) and are not offered.
- Stencil reference export and programmable sample positions are separate D3D12 options, already checked on their own.

0.7.2: the device's highest model (6.2 - 6.6) is used, logged as `running with Shader Model 6.N shaders`, and each model
has its own shader cache entries. Test switch: `--gow2_renderer_d3d12_shader_model=63` (62 - 66) runs a 6.6 card with
6.3 shaders - the path such a laptop takes. Not run on a GPU yet (Linux cloud: syntax of `dxc_compiler.cpp` and the
cvars only; `d3d12_backend.cpp` needs the Windows SDK headers and was not compiled).

To test on Shagg's PC: each game once with `--gow2_renderer_d3d12_shader_model=62` (and the HLSL shader backend for
Gears 2 / 3): the log line above, no `DXC` errors, the picture the same as without the switch.

## Vulkan: 1.3 (unchanged)

Where: `vulkan_backend.cpp` (instance and device checks, lines with `VK_API_VERSION_1_3`), `dxc_compiler.cpp`
(`-fspv-target-env=vulkan1.3`). The SDK presenter (`src/ui/vulkan/vulkan_device.cpp`) already runs on 1.2 with the
KHR extensions.

What 1.3 gives the renderer: dynamic rendering (`vkCmdBeginRendering`, no render pass objects), synchronization2
(`vkCmdPipelineBarrier2`, `vkQueueSubmit2`), and from 1.2 timeline semaphores; SPIR-V 1.6 with
`OpDemoteToHelperInvocation` for the games' kills.

A Vulkan 1.2 path is possible but not small:

1. Device: accept 1.2 when `VK_KHR_dynamic_rendering` and `VK_KHR_synchronization2` are present (enable them, chain
   their feature structs instead of `VkPhysicalDeviceVulkan13Features`).
2. Functions: the 22 calls of `vkCmdBeginRendering` / `EndRendering` / `PipelineBarrier2` / `QueueSubmit2` load the
   `...KHR` names on 1.2 (the backend loads every function by name already, `VK_NO_PROTOTYPES`).
3. Shaders: compile SPIR-V for `vulkan1.2` on such a device and require `VK_EXT_shader_demote_to_helper_invocation`
   (else kills terminate the lane - a different result in derivative-using shaders), with its own cache tag.
4. Every other 1.3-only feature the backend reads (pipeline creation cache control, maintenance4 limits) needs its
   extension or a fallback.
5. Test on a real 1.2 driver (or a 1.3 card with the switch forcing the 1.2 path) in all four games.

Estimate: two to three days plus a test round per game. Cards that stop at Vulkan 1.2 on Windows are mostly also
below D3D12 Shader Model 6.2 or very slow for 4x render scale, so the D3D12 change above helps more players first.

## DirectX 11: not realistic

The renderer is two back ends (D3D12, Vulkan) over one design that needs what D3D11 lacks: explicit descriptor heaps
and root signatures for the per-draw bindings, the EDRAM emulation's raw UAV writes from pixel shaders at any render
target size, explicit resource barriers, and multi-threaded command recording. A D3D11 back end would be a third
renderer (weeks of work and a permanent third path to keep in step), not a fallback. Cards with D3D11 only are also
far below what the games need at their render scales.
