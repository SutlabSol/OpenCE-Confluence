# OpenConfluence (`OpenCE Confluence`) — Standalone Handoff Guide

## 1. Project Identity & Snapshot

- **Project Name**: **OpenConfluence** (`OpenCE Confluence`)
- **Current Version**: **`0.4.0`**
- **Current Windows Binary**: [`build/windows/OpenConfluence.exe`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/build/windows/OpenConfluence.exe) (built cleanly via `ninja windows` with `0` warnings)
- **Clean Workspace Verification**:
  - `0` running `OpenConfluence` background processes
  - `0` temporary verification/scratch images remaining
  - `0` hardcoded parent-directory references (`OpenCE - Unleashed` or `STOCK`) in source, headers, or tools
  - `0` symlinks or directory junctions inside the project tree
- **Engine Base**: Upstream **OpenCE** (Halo: Combat Evolved Xbox `01.01.14.2342` C89 decompilation + SDL3 / OpenGL platform layer, network protocol `v44`)
- **Core Purpose**: Clean-room unified 3-title client launching **Halo: CE / OpenCE (`v44`)**, **Halo SPV3 / OpenSauce (`.yelo`)**, and **Stubbs the Zombie PC (`v5`)** from one Launchpad UI while preserving 100% network and runtime parity with stock OpenCE `v44`.

---

## 2. Migration Guide — Moving to an Exclusive Standalone Repo

### Git Status Today
- This directory currently has **no `.git` folder**.
- After moving/copying `OpenCE - Confluence` to its new standalone folder, initialize Git (`git init`) and confirm [`.gitignore`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/.gitignore) is intact **before** running `git add` so `build/`, `build.ninja`, `.ninja_*`, `*.exe`, `*.pdb`, `assets/`, and `dist/` remain untracked.

### What to Commit to Git
- `source/`
- `port/`
- `tools/` (exclude `tools/__pycache__/`, which is already covered by `.gitignore`)
- `docs/`
- `deploy/`
- `pgo/`
- `LICENSES/`
- `.github/`
- Root files: `configure.py`, `AGENTS.md`, `README.md`, `AUTHORS.md`, `CODINGSTANDARDS.md`, `LICENSE`, `.gitignore`, `.gitattributes`, `.editorconfig`, `HANDOFF.md`

### What NOT to Commit (`19.16 GB` Local `build/windows/` Warning)
- **Never commit** `build/`, `build.ninja`, `.ninja_deps`, `.ninja_log`, `*.exe`, `*.pdb`, or `Game Maps/`.
- **Preserve locally** beside `build/windows/` in the new location for local runs and verification:
  - [`build/windows/Game Maps/`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/build/windows/Game%20Maps) (copyrighted retail/mod caches & user screenshots):
    - `maps/` (`1,788.2 MB`, `26` files — Halo CE retail maps)
    - `custom_maps/` (`2,744.9 MB`, `58` files)
    - `mcc_maps/` (`426 MB`, `10` files)
    - `spv3_maps/` (`11,702.3 MB`, `77` files — extracted SPV3 `.yelo` & resource caches)
    - `stubbs_maps/` (`2,576 MB`, `13` files — imported Stubbs PC `.map` caches)
    - `core/` (`20 MB`, `1` file)
    - `screenshots/` (`136.7 MB`, `28` user screenshots — **never delete**)
  - Runtime config & networking files in `build/windows/`:
    - `config.toml`, `brokers.txt`, `masters.txt`, `SDL3.dll` (and `OpenConfluence.exe` until rebuilt)
- **Safe to discard on move** (regenerated automatically by `configure.py` and `ninja windows`):
  - `build/windows/obj/`, `build/windows/generated/`, `build/windows/inline_exports/`
  - `build/windows/halo.lib`, `build/windows/halo.log`, `build/windows/OpenConfluence.lib`, `build/windows/OpenConfluence.pdb`
  - `build.ninja`, `.ninja_deps`, `.ninja_log`, `tools/__pycache__/`

### Post-Move Regeneration
Run `python configure.py` in the new standalone root directory to regenerate `build.ninja` cleanly for the new path, then run `ninja windows` (with LLVM on `PATH`).

### Known Standalone Repo Fix-Ups
1. **CI binary name**: [`tools/ci_build.py`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/tools/ci_build.py#L49) line `49` has been updated to package `"build/windows/OpenConfluence.exe"` and `"build/windows/SDL3.dll"`.
2. **GitHub Actions templates**: [`.github/workflows/build.yml`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/.github/workflows/build.yml) and [`.github/workflows/server-image.yml`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/.github/workflows/server-image.yml) are still upstream OpenCE templates (referencing `OpenCommunityEdition/OpenCE` and `halo`).
3. **Upstream root docs**: [`README.md`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/README.md) and [`AGENTS.md`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/AGENTS.md) are still upstream OpenCE files. Note that `AGENTS.md` is `25,279` bytes (over the `24,000`-byte per-file rule limit), so keep OpenConfluence-specific notes concise or link out to `HANDOFF.md`.
4. **Cross-platform build audit**: `tools/linux_build.py`, `tools/android_build.py`, and `tools/web_build.py` auto-glob `port/linux/game/*.c` and `port/linux/src/*.c` (and `tools/linux_build.py` line `701` explicitly links `stubbs_cache.o` into `cache_file_report`), **but only Windows (`ninja windows`) has been actively built and verified through `v0.2.8`**. In particular, [`port/linux/src/launchpad_art.c`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/src/launchpad_art.c#L188) uses `#ifdef _WIN32` font lookup (`Segoe UI Semilight`), so smoke-test Linux, Android, and Web before shipping non-Windows targets.
5. **Historical QA checklists**: `OpenConfluence_v0.2.4_Test_Checklist.html` through `OpenConfluence_v0.2.8_Test_Checklist.html` currently sit in `C:\Users\LeviB\Desktop\` and can optionally be archived in the new repo or kept on Desktop.

---

## 3. Architecture & Source Inventory (vs. Upstream OpenCE `STOCK`)

Compared against upstream OpenCE `STOCK`, `OpenCE - Confluence` has **32 added source/header/menu files** (excluding Python `__pycache__`) and **122 modified files**.

### Added Subsystems

#### Core Confluence, Modes, Map Catalog & Launchpad
- [`port/linux/game/confluence_modes.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/confluence_modes.h) / `confluence_modes.c`, [`port/linux/include/confluence_bridge.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/include/confluence_bridge.h)
  - Title mode enum: `_confluence_mode_opence = 0`, `_confluence_mode_spv3 = 1`, `_confluence_mode_stubbs = 2`.
  - Isolated network protocol namespaces (`CONFLUENCE_NET_VERSION_SPV3 = 14U`, `CONFLUENCE_NET_VERSION_STUBBS = 12U`), intentionally below `HALO_PORT_NETWORK_VERSION_OLDEST` (`43`) so vanilla OpenCE `v43`–`v44` clients ignore them without triggering false update prompts.
- [`port/linux/game/confluence_maps.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/confluence_maps.h) / `confluence_maps.c`
  - Catalogs SPV3 Campaign (`0x6800`), SPV3 Firefight (`0x6A00`), Stubbs Co-op (`0x6C00`), and Stubbs Versus (`0x6E00`) into isolated 256-slot display index ranges clear of vanilla OpenCE / Custom Edition (`0x4000`–`0x6400`) and menu string tables (`0x7000+`).
- [`port/linux/src/launchpad_art.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/src/launchpad_art.h) / `launchpad_art.c`
  - Clean-room runtime RGBA mipmapped OpenGL texture generator (`stb_truetype.h`) for Launchpad banners/header/pill buttons/footer, SPV3 mission preview cropping, and SPV3 main/pause font rendering. Dynamically extracts logos/backdrops from installed user caches at runtime.
- [`port/linux/game/content_importer.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/content_importer.h) / `content_importer.c`
  - Clean-room C89 background folder-to-library importer (`Stubbs the Zombie PC -> stubbs_maps\`) using atomic `.part` staging.

#### SPV3 / OpenSauce (`.yelo`) Layer
- [`port/linux/game/spv3_extractor.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/spv3_extractor.h) / `spv3_extractor.c`, [`port/linux/src/spv3_inflate.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/src/spv3_inflate.h) / `spv3_inflate.c`, [`port/assets/menus/ce/main_menu.spv3_extract.xml`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/assets/menus/ce/main_menu.spv3_extract.xml)
  - Streaming C89 SPV3 distribution extractor reading `data\manifest.bin` (raw deflate XML) into `spv3_maps\` (`.yelo` maps, `bitmaps.map`, `sounds.map`, `loc.map`, Bink videos, Lua scripts) with CRC-32 verification and `.part` staging.
- [`port/linux/game/opensauce_hs.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/opensauce_hs.h) / `opensauce_hs.c`
  - Native OpenSauce / SPV3 HaloScript evaluator functions, external globals, and `.yelo` scenario initialization.
- [`port/linux/game/opensauce_bsp_sets.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/opensauce_bsp_sets.h) / `opensauce_bsp_sets.c`
  - Dynamic BSP sky sets and lightmap sets runtime support.
- [`port/linux/game/opensauce_transforms.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/opensauce_transforms.h) / `opensauce_transforms.c`
  - AI actor runtime transform evaluators.
- [`port/linux/game/spv3_coop.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/spv3_coop.h) / `spv3_coop.c`
  - SPV3 Campaign Co-op & Firefight Co-op runtime controller and distributed host/client sync (`_distributed_message_confluence_spv3 = 108`).

#### Stubbs the Zombie (`v5`) Layer
- [`port/linux/game/stubbs_cache.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/stubbs_cache.h) / `stubbs_cache.c`
  - In-place Stubbs PC (`v5`) tag structure and SBSP normalizer plus runtime side-table registry (possess seats, human-to-zombie conversions, `actv` variants, MP weapons/vehicles, title bitmaps).
- [`port/linux/game/stubbs_gameplay.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/stubbs_gameplay.h) / `stubbs_gameplay.c`
  - 3rd-person camera override, Brain-Eat conversion, 4 zombie powers, Horde Whistle, Power HUD, `a45_dance` auto-pass, and Co-op/MP distributed sync (`_distributed_message_confluence_stubbs = 109`, `_distributed_message_confluence_stubbs_request = 110`).
- [`port/linux/game/stubbs_mp.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/stubbs_mp.h) / `stubbs_mp.c`
  - Competitive Humans vs. Zombies arena generator (zero `.map` edits), Alpha vs. Lesser Infected tiers, Hand PvP modes (`hijack`, `stun`, `off`), and hill/ball fallbacks.
- [`port/linux/game/stubbs_hs.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/stubbs_hs.h) / `stubbs_hs.c`
  - Stubbs-specific HaloScript evaluators and globals.
- [`port/linux/game/stubbs_hud_art.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/stubbs_hud_art.h) / `stubbs_hud_art.c`
  - Embedded 1950s retro HUD art assets (`353,686` bytes).

### Modified Subsystems Summary (`122` Files Total vs. `STOCK`)
- **Menus & UI**: `port/linux/game/menu_tags.c`, `menu_functions.c`, `mcc_menu_text.c`, `port/linux/src/menu_files.c`, `port/linux/include/halo_menus.h`, `port/assets/menus/menus.json`, `port/assets/menus/ce/main_menu*.xml`, `port/assets/fonts/fonts.json`, `source/interface/ui_widget*.c/.h`.
- **HUD & Input Prompts**: `source/interface/hud.c`, `hud_messaging.c`, `first_person_weapons.c`, `port/linux/game/hud_hires_tags.c`, `keyboard_glyphs.c/.h`, `port/linux/src/hud_hires.c/.h`, `keyboard_prompts.c/.h`, `port/linux/include/keyboard_prompts.h`.
- **Caches, Tags & Rendering**: `port/linux/game/cache_file_formats.c/.h`, `custom_edition_bitmaps.c`, `custom_edition_cache.c/.h`, `custom_edition_geometry.c`, `custom_edition_scripts.c`, `tag_schema*.c`, `tag_schema.h`, `tag_validate.c`, `port/linux/src/xbox_files.c`, `xbox_memory.c`, `xbox_textures.c`, `xgpu.h`, `port/windows/src/win32_files.c`, `source/cache/cache_files.c/.h`, `xbox_texture_cache.c`, `source/bitmaps/bitmaps.c`, `source/models/models.c/.h`, `source/render/render.h`, `render_objects.c`, `source/structures/structure_bsp_definitions.c`.
- **Networking, Config & Gameplay**: `port/linux/game/network_distributed.c/.h`, `network_coop.c`, `network_test.c`, `coop_enemies.c`, `coop_scripts.c`, `infection.c/.h`, `map_share.c`, `mcc_grenades.c`, `network_chat.c`, `port/linux/src/p2p_lobby.c`, `port_config.c`, `posix.h`, `posix_files.c`, `platform.h`, `sdl_platform.c/.h`, `port/linux/include/halo_linux_source_fixups.h`, `source/ai/actors.c`, `source/camera/*`, `source/cutscene/cinematics.c`, `source/game/*`, `source/hs/*`, `source/main/main.c/.h`, `source/networking/*`, `source/objects/*`, `source/scenario/scenario.c`, `source/text/text_group.c`, `source/units/*`.
- **Branding, Icons & Build Scripts**: `port/windows/halo.rc`, `port/windows/opence-icon.ico`, `port/assets/icon/*`, `port/android/app/src/main/res/*`, `port/web/site/icons/*`, `tools/windows_build.py`, `tools/linux_build.py`.

---

## 4. Vanilla OpenCE `v44` Parity & Protected Files Contract

- **`HALO_PORT_NETWORK_VERSION`** in [`port/linux/include/halo_port_limits.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/include/halo_port_limits.h#L80-L104) is **`44`** (`OLDEST = 43`, `OLDEST_MCC = 44`). Never break vanilla `v44` netcode, `halo_port_limits.h`, or `d3d8_gl.c`.
- **8 Protected Vanilla Parity Files** (verified SHA-256 byte-for-byte identical to upstream OpenCE `STOCK` in `v0.2.8`):
  1. `mcc_memory.c`
  2. `server_mode.c`
  3. `mcc_maps.c`
  4. `mcc_maps.h`
  5. `mcc_cache.c`
  6. `mcc_campaign.c`
  7. `mcc_ui.c`
  8. `mcc_hud_draw.c`
- **Recommendation**: Once inside the standalone Git repo, keep an `upstream` remote / tag pinned to the OpenCE `v44` base commit so CI or a local script can run SHA-256 parity checks without needing a sibling folder on disk.

---

## 5. Semantic Versioning Locations

Per the global SemVer rule, keep all three version definitions synchronized on every build/release increment (current version: **`0.4.0`**):
- [`port/linux/game/confluence_modes.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/game/confluence_modes.h#L13) (`#define OPENCONFLUENCE_VERSION "0.4.0"`)
- [`port/linux/include/confluence_bridge.h`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/include/confluence_bridge.h#L11) (`#define OPENCONFLUENCE_VERSION "0.4.0"`)
- [`port/windows/halo.rc`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/windows/halo.rc#L6-L23) (`FILEVERSION`, `PRODUCTVERSION`, `FileVersion`, `ProductVersion`)

---

## 6. Configuration Keys (`config.toml` & Env Vars)

Defined in [`port/linux/src/port_config.c`](file:///C:/Users/LeviB/Projects/OpenCE%20-%20Confluence/port/linux/src/port_config.c#L616-L639):

| `config.toml` Key | Type & Default | Environment Override | Purpose |
| --- | --- | --- | --- |
| `ui.startup_screen` | string `"launchpad"` | `HALO_STARTUP_SCREEN` | Startup screen: `"launchpad"`, `"halo_ce"` (or `"opence"`), `"spv3"`, `"stubbs"` |
| `game.spv3_ui` | boolean `false` | `HALO_SPV3_UI` | Boot directly into SPV3's `spv3_maps\ui.yelo` main menu when installed |
| `paths.spv3_installer` | string `""` | `HALO_SPV3_INSTALLER` | Folder containing SPV3's `data\manifest.bin` installer packages |
| `setup.optional_prompted` | boolean `false` | `HALO_OPTIONAL_PROMPTED` | Whether first-launch optional content setup (SPV3 / Stubbs) has been completed/dismissed |
| `spv3.firefight_lives` | integer `10` | `HALO_SPV3_FIREFIGHT_LIVES` | Shared team lives pool in SPV3 Firefight Co-op (`0` = infinite) |
| `stubbs.zombie_powers` | string `"alpha_only"` | `HALO_STUBBS_ZOMBIE_POWERS` | Humans vs. Zombies zombie abilities: `"alpha_only"`, `"all_zombies"`, `"melee_only"` |
| `stubbs.hand_pvp_mode` | string `"hijack"` | `HALO_STUBBS_HAND_PVP_MODE` | Severed Hand PvP behavior: `"hijack"`, `"stun"`, `"off"` |
| `stubbs.alpha_count` | integer `0` | `HALO_STUBBS_ALPHA_COUNT` | Initial Alpha Stubbs count (`0` = auto `1` per `8` players, `1`–`4`) |
| `stubbs.mp_vehicles` | boolean `true` | `HALO_STUBBS_MP_VEHICLES` | Enable Punchbowl arena vehicles in Stubbs Competitive MP |

---

## 7. Build, Run & Verification Playbook + Critical Gotchas

### Windows Build Commands (PowerShell)
```powershell
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
python configure.py
ninja windows
```
For any distributable/shareable release build (so `-march=x86-64` universal SSE2 is emitted instead of `-march=native` for the build CPU — avoiding `0xC000001D` illegal instruction crashes such as AMD-only SSE4a `insertq` on Intel CPUs):
```powershell
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
python configure.py --release --portable
ninja windows
```
(Or run `python tools/ci_build.py windows release`, which enables `--portable` automatically.) Restore `python configure.py` afterward if returning to local debug config.
Output binary: `build\windows\OpenConfluence.exe`.

### Compiler & Determinism Constraints
- **C89 (`gnu89`) only**: All variable declarations must precede statements inside every block (`-fms-extensions -fshort-wchar -malign-double -fcommon`).
- **Deterministic math**: Use vendored musl math (`halo_math.h`) instead of system `<math.h>` in gameplay/netcode so lockstep/network math stays identical across platforms.

### Automated / Headless Launch Flags
- `HALO_STARTUP_SCREEN=spv3` / `stubbs` / `launchpad` / `halo_ce`
- `HALO_MENU_OPEN=<screen>`
- `HALO_NETWORK_TEST=host:<map>` (or `join`)
- `HALO_NETWORK_TEST_PICKUP_WEAPON=...`
- `HALO_EXIT_AFTER=<seconds>`
- `HALO_HIDDEN_WINDOW=1`

### Critical Gotchas
- **`cheat_all_weapons` crash on `spv3a30.yelo`**: Running `cheat_all_weapons` on `spv3a30.yelo` spawns `cmt\weapons\spv3\human\assault_rifle\a_crash`, triggering assertions in `first_person_camera.c:133` and `dead_camera.c:158`. Use `player_add_equipment` (`add_ar`, `add_pistol`) or `HALO_NETWORK_TEST_PICKUP_WEAPON` when testing SPV3 weapons.
- **Verification screenshot discipline (Global Rule #3)**: Capture only the minimal target frame(s) needed, convert raw captures (`.bmp` / `.tga`) to compact `.png` and delete raw files immediately, **delete every temporary verification `.png` on the very next call right after viewing**, confirm zero scratch leftovers before finishing, and never touch user-owned screenshots in `build/windows/Game Maps/screenshots/`.

---

## 8. Milestone History & Current Status (`v0.2.4` -> `v0.4.0`)

- **`v0.2.4` -> `v0.2.5`**: Stubbs menu/level-select fixes, multiline map names & preview panels, `a10_plaza` intro title cards & NPC timing, `a30_greenhouse` fixes, retro 1950s HUD polish, and post-cutscene melee animation loop fix.
- **`v0.2.6` -> `v0.2.7`**: SPV3 co-op/UI fixes, Stubbs fixes, BSP cutscene transition crash fix, and full vanilla OpenCE `v44` parity check.
- **`v0.2.8`**: Completed all 9 SPV3 fixes (Create Server ordering, SPV3 main menu & pause typography, mission previews, HaloScript weapons/HUD reticles, Shield/Sprint HUD, checkpoints).
- **`v0.2.9`**: SPV3 co-op difficulty labels & logos (`Normal`/`Heroic`/`Legendary`/`Noble`), SPV3 pause settings/friendly-fire font alignment, cross-title UI isolation & Launchpad exit stability, and blue Launchpad quit dialog restoration.
- **`v0.2.10`**: Stubbs campaign parity fixes: empty `matg.grenades` guards + co-op Possess unit-swap assertion fix, built-in Punchbowl faction allegiances & teams (`6`/`9`), real Stubbs disguise/cutscene suppression, and 16-bit NPC variant bitmask selection.
- **`v0.2.11`**: Bug sweep & polish pass: clean Stubbs proxy-unit death recovery (returning to Stubbs without false player death), SPV3 Firefight HUD gating + catalog helper fix, full lobby browser reset across title switches, deterministic math & HS safety guards, and standalone repo/CI script updates.
- **`v0.2.12`**: Moved SPV3 Firefight lives HUD below the top-left grenade box; reordered Stubbs multiplayer (`COMPETITIVE VERSUS` -> `CO-OP CAMPAIGN` -> `LAN GAME`) with strict Versus/Co-op map filters; preserved Stubbs's native suit tint in co-op; fixed premature ambient zombies, friendly-zombie `[E]` shove, Stubbs unarmed weapon-class selection (`'unarmed'` instead of `'piss'`), deterministic cutscene NPCs, and same-tick unparented `objects_attach` node-matrix refresh (`10_hotdog_1`).
- **`v0.2.13`**: Restored profile/co-op suit color tinting for Stubbs in co-op.
- **`v0.2.14`**: Added direct `.zip` (ZIP64, Stored + Deflate) extraction to the Stubbs importer and exposed both `PICK .ZIP...` and `PICK FOLDER` on both Content Setup tabs (SPV3 and Stubbs).
- **`v0.3.0`**: Full 1:1 Stubbs the Zombie PC gameplay parity across Phases 1–4 (while preserving custom colored HUD icons): brain-eat-only power recharge in campaign (`+100/+50/+34/+25`), 3-hit unarmed melee combo + 6-use limb arm-rip clubbing, synced Brain-Eat grapple (front/stealth/airborne FX + tick-18 heal/charge + tick-36 kill & delayed 2.5s resurrection with `resurrect-front` + AI attach), 5s Flatulence gag stun + `vomit` FX, sticky Gut Grenades (`gut_attach` + panic flee), unlimited-duration climbing Severed Hand with LMB/E leap + `possess-fail`/`possess-succeed` + attached visual Hand prop + `Q` abandon/regrow-3, steerable camera-guided Bowling Head + wall bounce + `regrow-2`, real 6s Horde Whistle AI rally, `b30_dam` `peepee` weapon fire safety, full `stubbs_hs.c` / `source/` script parity (`objects_cannot_lose_regions`, `ai_set_resurrection_group`, `ai_begin_flee*`/`ai_end_flee`, `ai_enable_communication`, `ai_vehicle_use_movement_positions`, `object_region_destroyed`, `object_clone_state`, `breakable_surfaces_broken`, `player_enable_respawn`, edge dance actions), playable `a45_dance` (no auto-pass), `imef` tint/vignette/CRT scanlines, stashed `antr` `'effe'` keyframe playback, and `camera_video_set`/`enable` PVS activation.
- **`v0.3.1`**: Hardened `.gitignore` to strictly block all game assets/images/logs/configs, switched CI workflows to manual `workflow_dispatch`, fixed `tools/ci_build.py` Windows symbol path (`OpenConfluence.pdb`), initialized clean `main` Git repository on `SutlabSol/OpenCE-Confluence`, and packaged complete asset-free Windows release `OpenConfluence-v0.3.1-windows-x86.zip`.
- **`v0.3.2`**: Fixed SPV3 Pillar of Autumn (`spv3a10.yelo`) Bridge crash from stale `object_name_list` handles on auto-deleted `cryo_14`..`cryo_17` cryotubes, restored 42 disabled rotational explosion particle systems and >8-page sprite batch continuation for SPV3 effects, added a dedicated Stubbs-only `STUBBS CONTENT IMPORTER` screen (while fixing the duplicate `PICK .ZIP...` button in Content Setup), switched release builds to `--release --portable` (SSE2 universal compatibility, fixing `0xC000001D` illegal instruction crashes on Intel/older CPUs), and re-targeted the startup update prompt & self-updater to `SutlabSol/OpenCE-Confluence` with `config.toml` preservation.
- **`v0.3.3`**: Fixed XISO first-launch extraction failing with "Could not create .../Game Maps/maps." on Windows by removing pre-created empty `maps/` folders, allowing `xiso_extract_maps` to replace an existing empty `maps/` directory, checking that `maps/` is non-empty before skipping extraction, and auto-recovering stranded `maps.partial/` extractions on launch.
- **`v0.3.4`**: Fixed the NULL HUD bitmap crash (`xbox_texture_cache.c` / `hud.c`) affecting SPV3 co-op and Firefight, wired SPV3 Firefight co-op class selection (`loadout_f`), joiner loadouts, fast 1s spawns, and solo `respawn_player` handling (`CONFLUENCE_NET_VERSION_SPV3 = 13U`), fixed SPV3/Stubbs map prefixes in the server browser, added 3-second co-op next-mission auto-advance, fixed joiner cutscene animations and duplicate scenario units alongside a late-join `cluster_index == NONE` guard, and enabled the classic Xbox "glowy halo" loading screen for SPV3, Custom Edition, and Stubbs mission loads.
- **`v0.4.0` (Current)**: Added the ranked Co-op Campaign & Firefight scoreboard (`F1` / `Back`: Kills, Assists within 8s, Deaths, Ping, Team Total), fixed SPV3 radar sweep additive blending & 16-slot motion-sensor prioritization, isolated per-player Battle Rifle / SOCOM BR firing modes in Firefight & Campaign (`CONFLUENCE_NET_VERSION_SPV3 = 14U`), fixed Firefight host respawn loadouts & out-of-lives spectator enforcement, fixed cutscene NPC facing/duplicates, enabled profile armor colors & SPV3 armor permutations on spawn, wired instant manual checkpoints & `player0_global` / trigger volume recovery, fixed client gravity grenade loop cleanup, and added multi-player SPV3 armor abilities (`control_touched` pickups, per-player flashlights) with native OpenGL VISR/Thermal/Reflex/Sprint post-processing.

---

## 9. Recommended First Steps in the New Standalone Workspace

1. Move/copy `OpenCE - Confluence` to its exclusive directory, keeping `build/windows/Game Maps/` and runtime configs (`config.toml`, `brokers.txt`, `masters.txt`, `SDL3.dll`) locally alongside `build/windows/` while leaving `obj/`, `generated/`, `.ninja_*`, and `build.ninja` behind.
2. Run `git init`, verify `git status` respects `.gitignore` (especially `build/`, `build.ninja`, `*.exe`, `*.pdb`), and make the baseline initial commit.
3. Run `python configure.py` and `ninja windows` (with `C:\Program Files\LLVM\bin` on `PATH`) to confirm a clean standalone build at the new path.
4. Update `.github/workflows/*.yml` and `README.md` for OpenConfluence standalone releases (`tools/ci_build.py` already packages `build/windows/OpenConfluence.exe`).
5. Complete interactive playtest sign-off using `C:\Users\LeviB\Desktop\OpenConfluence_v0.2.8_Test_Checklist.html` (and decide whether to archive the `v0.2.4`–`v0.2.8` checklists into `docs/`).
6. If targeting Linux, Android, or Web, audit `#ifdef _WIN32` font handling in `port/linux/src/launchpad_art.c` and run `ninja linux` / `ninja android` / `ninja web`.
