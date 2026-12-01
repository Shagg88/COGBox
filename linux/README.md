# COGBox — Gears of War e Gears of War 2 nativos para Linux

Build **nativo Linux** (Vulkan, sem Proton/Wine para o jogo) do Gears of War 2 e do Gears of War (1) do COGBox, feito a partir do COGBox
0.7.0. O launcher (`CogBox.exe`) continua rodando no Proton e, quando acha a pasta `native/`, inicia o jogo nativo.

> Native Linux (Vulkan) build of COGBox's Gears of War 2, based on COGBox 0.7.0. The Windows launcher keeps running
> under Proton and starts the native game through `__wine_unix_spawnvp`. Branch `linux-native`.

Os dois jogos usam o mesmo renderer (`Gears2-Native/src/layer0_xenos`), então as correções valem para ambos.
Testado num FX-6300 + RX 580 (RADV, sem ReBAR), Void Linux, a 60 FPS. Exige o **mesmo** jogo/TU que o COGBox exige.

## O que mudou em relação ao COGBox 0.7.0

| Área | Mudança |
|---|---|
| Port | `layer0_xenos` e `Gears2-Native` compilam no Linux: `win_compat.h` (QPC, WaitOnAddress via futex…), devtools stub, DXC via `libdxcompiler.so` (dlopen), memória do processo via `process_vm_readv/writev`, caminhos com `/` |
| Launcher | `play.cpp`: sob Wine, se existir `<jogo>/native/cogbox-native.sh`, chama-o via `__wine_unix_spawnvp`; as opções de API (DX12) ficam desabilitadas para o build nativo |
| Texturas | `gow2_renderer_texture_load_hash` (hash da 1ª carga adiado), `gow2_renderer_pending_rgba`, `gow2_renderer_texture_reload_budget_ms` |
| Vulkan | `gow2_renderer_vulkan_batch_guest_uploads` (cópias ao espelho da GPU em lote), busca de slot livre com dica, `max_free` por bloco no sub-alocador de texturas, `gow2_renderer_vulkan_ring_sysmem`, **`gow2_renderer_vulkan_copy_threads`** |

### O stutter de área nova (medido)
Com `perf` (build com frame pointers) na thread de render, em rajadas de 100–260 texturas novas por frame:
~60% do tempo era o `memcpy` da memória guest para o ring de upload, feito só pela thread de render, e ~29% era o
`CreateTexture` percorrendo a lista de livres (`std::map`) de **todos** os blocos de 64 MB.

- `max_free` por bloco: blocos sem espaço são pulados sem percorrer a lista.
- `copy_threads=N`: as cópias ≥ 16 KB vão, em pedaços de 64 KB, para N threads (`VkGuestCopyN`); `Submit()` espera
  todas antes do `vkQueueSubmit2`.

Resultado (FX-6300, mesmas condições): frames > 33 ms in-game 159 → 4; > 50 ms 75 → 0; rajadas de textura acima
de um frame 129 → 0 (em 2823 cargas).

### Gears 1: oclusão real (o "title-screen freeze" da 0.3.0)
O launcher desliga a oclusão real no Gears 1 por um travamento na tela de título. Causa: o XDK antigo do Gears 1 marca o
end report pendente na 1ª metade (Total/ZFail = `EDFEFFFF`, ZPass = 0); `SampleCounts::Pending()` só olhava ZPass,
então o modo strict nunca respondia e o jogo esperava para sempre (`sub_825BA700`). Corrigido em
`layer0_xenos/include/xenos/renderer/queries.h`. Com `--gow2_renderer_queries=strict` (em `native-extra-args.txt` do
Gears 1, já que o launcher não passa para ele): cenas de ~3.900 draws/frame caem para ~500–1.600, CPU do renderer de
19–20 ms para 5–12 ms, 60 FPS cravado no FX-6300.

Descartado: `VK_EXT_external_memory_host` (`tools/hostimport.c`). O RADV recusa importar a memória guest (shm
`MAP_SHARED`) e, mesmo com memória anônima, cada `mprotect` depois do import custa ~0,1 ms.

## Como compilar

```bash
podman build -t cogbox-void-build -f linux/Containerfile.void linux/   # 1x: glibc 2.41, clang 21, DXC, MinGW
linux/setup-sdk.sh                                                      # 1x: rexglue-sdk + patches em linux/work/
linux/build.sh all                                                      # SDK + gow2 (depois: linux/build.sh game)
linux/build.sh gow1                                                     # Gears 1 (Gears1-Native/build/linux/gow1)
```

O build gera o código recompilado a partir do jogo: coloque `default.xex` + `default.xexp` (o seu, nunca versionado)
em `Gears2-Native/game/tu6/patched/` (Gears 2, TU6) e `Gears1-Native/game/tu5/patched/` (Gears 1: disco 0.0.0.1, título
`4D5307D5`, mídia `76E9DF5B`, + TU5). `setup-sdk.sh` liga `Gears2-Native/third_party/{rexglue-sdk,stb}`.

O container fixa a glibc em 2.41 para o binário rodar em distros mais antigas que a do host de build.

### Launcher (`CogBox.exe`)
No container (tem MinGW), com SDL3 MinGW baixado (`SDL3-devel-*-mingw`):
`SDL3_DIR=<sdl3>/x86_64-w64-mingw32 COGBOX_NO_FFMPEG=1 Gears2-Native/cogbox/build-lf.sh`
(`COGBOX_NO_FFMPEG=1`: sem música na biblioteca do launcher).

## Instalação (sobre um COGBox já instalado no Proton)

```
<COGBox>/CogBox.exe                       <- o launcher recompilado
<COGBox>/Gears2/native/gow2               <- Gears2-Native/build/linux-tu6/gow2
<COGBox>/Gears2/native/lib/               <- librexruntime.so, librexgpu-xenos.so (do SDK) e libdxcompiler.so
<COGBox>/Gears2/native/cogbox-native.sh   <- linux/runtime/
<COGBox>/Gears2/native/native-extra-args.txt
<COGBox>/Gears1/native/                   <- o mesmo, com Gears1-Native/build/linux/gow1 no lugar do gow2
```

`cogbox-native.sh` roda o binário que estiver na pasta (gow1/gow2/gow3/gowj), limpa o ambiente do Proton, põe `lib/` no `LD_LIBRARY_PATH`, desliga o lsfg-vk (`FG_ON=1` liga),
soma `native-extra-args.txt` e roda com `gamemoderun` se existir.

## Medição

- Build de medição: `EXTRA_FLAGS="-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer" BUILD_SUFFIX=-fp linux/build.sh game`
- Diagnóstico: `--gow2_hitch_report_ms=30 --gow2_renderer_cpu_split=1 --gow2_texture_phase_log_ms=15`
- `perf record -e cpu-clock -F 1999 --call-graph fp -k CLOCK_REALTIME -t <tid da thread "GPU Commands" mais ocupada>`
  e `tools/texperf.py <gow2.log> <perf.data>` (cruza as amostras com as rajadas de textura do log)
- `tools/frida-hitch*.js`: tempos por função via Frida (os endereços valem só para o binário em que foram tirados)
