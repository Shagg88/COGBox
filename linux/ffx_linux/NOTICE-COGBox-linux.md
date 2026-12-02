# Where this folder comes from

`linux/ffx_linux` builds `libamd_fidelityfx_vk.so` — AMD FidelityFX SDK v1.1.4's ffx-api library (FSR 3.1) for Linux,
the counterpart of the Windows `amd_fidelityfx_vk.dll` that AMD ships for Windows only. The game loads it from its
`lib` folder (`Gears2-Native/src/layer0_xenos/renderer/fsr_upscaler_linux.cpp`).

- Taken from NX2navi (MIT), `tools/ffx_linux` in pull request #455 by loteran
  (github.com/tangerineturtle1/NX2navi/pull/455, commit aacd9ae4869b93e4626c52669253808eaadb9e4c).
- `gen_shaders.sh` and the shader-compiler port: xplane-fsr3 by JonathanOrr (MIT, `LICENSE.xplane-fsr3`).
- The SDK sources, downloaded by `build.sh` and checked by SHA-256: AMD FidelityFX SDK v1.1.4 (MIT, Copyright AMD).

COGBox-linux changes: `patches/cogbox-vk-device-functions.patch` (the Vulkan backend called
`vkGetBufferMemoryRequirements2KHR` / `vkCmdWriteBufferMarkerAMD` when the GPU *offered* their extensions, not when the
device *enabled* them: a null function pointer on RADV, which offers AMD's extensions); `build.sh` extracts with `'**'` patterns (Void's unzip stops `*` at a `/`) and can copy the
ffx-api headers out (`FFX_HEADERS_OUT`); `build-in-container.sh` runs it in the build container.
