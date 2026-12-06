# OpenCE Confluence

<p align="center">
  <img src="port/assets/icon/opence-icon.png" alt="OpenCE Confluence" width="128">
</p>

<p align="center">
  <a href="https://github.com/SutlabSol/OpenCE-Confluence/releases/latest"><img src="https://img.shields.io/github/v/release/SutlabSol/OpenCE-Confluence?label=Download&style=for-the-badge" alt="Download"></a>
</p>

**OpenCE Confluence** is a standalone fork of [OpenCE](https://github.com/OpenCommunityEdition/OpenCE) built around the Halo: Combat Evolved Xbox decompilation (`cachebeta.exe`, build 2342). It brings **Halo: Combat Evolved**, **Halo SPV3**, and **Stubbs the Zombie (PC)** together under one Launchpad with built-in ZIP and folder importers and separate multiplayer server browsers for each title.

It runs the compiled C engine natively through OpenGL and SDL3 (not an emulator), while keeping vanilla OpenCE network compatibility (network version 44) intact.

---

## No Game Assets Included

**Neither this repository nor any GitHub release contains copyrighted game data.** No `.map`, `.yelo`, `.bik`, disc images, or retail art/audio assets are shipped. You must supply your own legally owned game files for each title you want to play.

---

## The Three Games & What Confluence Brings

### Unified Launchpad & Content Setup
- Opens on a single **OpenCE Confluence Launchpad** (`F9` returns to the Launchpad from any mode).
- Tracks install status for each title separately and lets you import **Halo SPV3** and **Stubbs the Zombie** directly from an install folder or `.zip` archive in the background (`Content Setup`).
- Isolates each game's **server browser** and internet lobbies so Halo CE, SPV3, and Stubbs matches stay separate.

### 1. Halo: Combat Evolved (OpenCE)
- **Native engine**: Xbox 2342 decompilation compiled natively for Windows/Linux/Android/Web with OpenGL rendering and SDL3 audio/input.
- **Online multiplayer & system link**: up to **128 players** online or over LAN, up to 4-player split screen, peer-to-peer hosting, invite links, and Discord invites.
- **Online co-op campaign**: configurable friendly fire, player collisions, and static or per-player enemy multipliers.
- **Additional gametypes & mods**: built-in SWAT, Infection, Gun Game, and Hardcore variants (`SELECT GAMETYPE -> OPENCE`), mod pack loading (`mods/`), push-to-talk / open-mic voice chat (`V`), scrollable scoreboards, and kick/ban voting.
- **Map ecosystems**: automatic Custom Edition map sharing over LAN and internet play, plus Halo 1 MCC Steam Workshop discovery and package loading ([docs/mcc_maps.md](docs/mcc_maps.md)).
- **Display options**: borderless/windowed/fullscreen modes (`F11`), Smooth Motion interpolation at display refresh rates while keeping 30-tick simulation parity, Instant Aim, adjustable camera & viewmodel FOV, MSAA/SMAA/FXAA/SSAA, anisotropic filtering, per-pixel lighting, optional HDR, and high-res HUD/Overpass text.

### 2. Halo SPV3
- **Native `.yelo` playback**: runs SPV3 campaign missions natively inside OpenCE without relying on the original launcher.
- **Online Co-op & Firefight**: host or join SPV3 campaigns and Firefight arenas with configurable shared team lives (`spv3.firefight_lives`, `0` for infinite), four co-op difficulties (*Normal*, *Heroic*, *Legendary*, *Noble*), sprint/shield HUD feedback, and SPV3 menu typography.
- **Co-op enhancements & scoreboard**: press `F1` (`Back` on gamepad) to view the ranked Co-op Campaign and Firefight scoreboard (Kills, Assists, Deaths, Ping, and Team Total), per-player Battle Rifle / SOCOM BR firing modes, multi-player SPV3 armor abilities with native VISR/Thermal/Reflex/Sprint post-processing, and player profile armor colors.
- **Exclusive browser**: lists only SPV3 Co-op & Firefight sessions.

### 3. Stubbs the Zombie in Rebel Without a Pulse (PC)
- **Campaign & Co-op**: plays all 12 Stubbs PC chapters solo or in online co-op with selectable Stubbs co-op suit colors.
- **Competitive Multiplayer**: Humans vs. Zombies, Brawl, and Demolition across Punchbowl maps with configurable zombie power rules (`alpha_only`, `all_zombies`, `melee_only`), Severed Hand PvP modes (`hijack`, `stun`, `off`), and Punchbowl arena vehicles.
- **Combat & Powers**:
  - Campaign power meters recharge by eating brains (`+100%` Flatulence, `+50%` Gut Grenade, `+34%` Bowling Head, `+25%` Severed Hand per brain), while Versus MP keeps gradual recharge.
  - 3-hit unarmed melee combo with step-3 arm-rip limb clubs (`6` uses per limb).
  - Synced Brain-Eat grapples (`V`) and finishing moves (`E`) with health restore and 2.5-second delayed corpse-to-zombie resurrection (`resurrect-front`) attached to AI squads.
  - 5-second Unholy Flatulence human gag/stun (`F`), sticky Gut Grenades (`G` / `RMB`) that attach and send humans fleeing, and a 6-second Horde Whistle AI rally (`4`).
  - Wall-climbing Severed Hand scout (`3`) with manual `LMB` / `E` leap-to-possess, attached visual hand on possessed hosts, and `Q` abandon (`regrow-3`).
  - Camera-guided Bowling Head steering (`2`) with wall bounce and `regrow-2`.
  - Playable `a45_dance` (*The Punchbowl Shuffle*) sequence (`W` / `S` / `A` / `D`), screen image effects (`imef`), and animation keyframe effects.

---

## Required Files for Each Game

| Title | What You Must Provide | Destination Folder | How to Install |
| --- | --- | --- | --- |
| **Halo: Combat Evolved** | Halo CE Xbox disc image (`.iso` / `.xiso`) | `maps/` | Select in the first-run file picker or place the `.iso` / `.xiso` beside `OpenConfluence.exe` |
| **Custom Edition Maps** *(optional)* | Custom `.map` files + PC `bitmaps.map`, `sounds.map`, `loc.map` | `custom_maps/` | Copy into `custom_maps/` beside `maps/` (or download automatically from a host) |
| **MCC Workshop Maps** *(optional)* | Halo 1 MCC Steam Workshop install + shared MCC resources | `mcc_maps/` *(or Steam)* | Auto-detected from Steam, or copy Workshop folders + shared `bitmaps.map` / `sounds.map` into `mcc_maps/` |
| **Halo SPV3** | `spv3.3.0.zip` (containing `data/manifest.bin`) **or** unpacked SPV3 folder with `manifest.bin` / `data\manifest.bin` | `spv3_maps/` | Click **SPV3** in Launchpad → **PICK .ZIP...** or **PICK FOLDER** |
| **Stubbs the Zombie (PC)** | Stubbs PC folder or `.zip` archive containing Stubbs PC (v5) `.map` files (`a10_plaza.map`–`c50_end.map`, `ui.map`) | `stubbs_maps/` | Click **Stubbs the Zombie** in Launchpad → **PICK .ZIP...** or **PICK FOLDER** |

### Halo: Combat Evolved Notes
- The `maps/` folder holds Xbox maps extracted from your disc image. Do not mix Halo PC / Custom Edition `maps/` files into `maps/`.
- Halo PC Gearbox exclusive maps (*Ice Fields*, *Death Island*, *Danger Canyon*, *Infinity*, *Timberland*, *Gephyrophobia*) are not extracted from Xbox discs and can be copied from a PC Custom Edition install into `custom_maps/` alongside `bitmaps.map`, `sounds.map`, and `loc.map`. Maps built specifically for OpenSauce are rejected in standard Custom Edition loading. See [docs/custom_edition_caches.md](docs/custom_edition_caches.md).
- For manual MCC setup without Steam auto-discovery, place your Halo 1 MCC resource maps at `mcc_maps/_shared/singleplayer/bitmaps.map`, `mcc_maps/_shared/multiplayer/bitmaps.map`, and `mcc_maps/_shared/multiplayer/sounds.map`. See [docs/mcc_maps.md](docs/mcc_maps.md).

---

## Download & Quick Start (Windows)

1. Download the latest archive (`OpenConfluence-v*-windows-x86.zip`) and `SHA256SUMS.txt` from [GitHub Releases](https://github.com/SutlabSol/OpenCE-Confluence/releases/latest).
2. Extract the entire archive into its own folder—keep `OpenConfluence.exe`, `SDL3.dll`, `brokers.txt`, `masters.txt`, and `config.toml` together.
3. Optional checksum verification in PowerShell:
   ```powershell
   Get-FileHash .\OpenConfluence-v0.4.0-windows-x86.zip -Algorithm SHA256
   ```
4. Launch `OpenConfluence.exe` and follow the on-screen **Launchpad / Content Setup** prompts for the games you own.

---

## Controls & Configuration

### Common Controls
- `Enter` / `A` (gamepad): Launch selected title in Launchpad
- `F9`: Return to Launchpad from any mode
- `F10`: Save screenshot beside `maps/`
- `F11`: Toggle display mode (borderless / windowed / fullscreen)
- `V`: Voice chat push-to-talk (Halo CE)

### Stubbs Controls
- `LMB`: 3-hit unarmed melee combo / limb club / leap-to-possess (Hand) / detonate (Bowling Head) / weapon fire (possessed armed humans)
- `F`: Unholy Flatulence | `G` / `RMB`: Gut Grenade | `2`: Bowling Head | `3`: Severed Hand | `4`: Horde Whistle | `V`: Brain-Eat | `E`: Finish / Shove / Enter-Exit Vehicle | `Q`: Abandon Head / Hand / Possessed Host
- `W` / `S` / `A` / `D` (or arrow keys): Steer Bowling Head & input Dance Battle prompts in `a45_dance`

### Notable `config.toml` Settings
All settings live in `config.toml` next to `OpenConfluence.exe` (many can also be changed in menus):

- `ui.startup_screen`: `"launchpad"` (default), `"halo_ce"` (or `"opence"`), `"spv3"`, `"stubbs"`
- `spv3.firefight_lives`: shared team lives pool in SPV3 Firefight Co-op (`10` default, `0` infinite)
- `stubbs.zombie_powers`: `"alpha_only"`, `"all_zombies"`, `"melee_only"`
- `stubbs.hand_pvp_mode`: `"hijack"`, `"stun"`, `"off"`
- `stubbs.alpha_count`: initial Alpha Stubbs count in HvZ (`0` auto, `1`–`4`)
- `stubbs.mp_vehicles`: enable Punchbowl arena vehicles in Competitive MP (`true` default)
- `paths.data`, `paths.saves`, `paths.custom_maps`, `paths.spv3_installer`, `paths.steam`: custom directory overrides

For all shared display, audio, netcode, dedicated-server, and mod settings, see [port/linux/README.md](port/linux/README.md), [docs/dedicated_server.md](docs/dedicated_server.md), and [docs/mods.md](docs/mods.md).

---

## Building from Source

You do not need the Xbox SDK; declarations are maintained cleanly in [port/include/xdk](port/include/xdk/README.md).

### Windows (clang + ninja)
1. Install Python 3, [ninja](https://ninja-build.org/), and LLVM (`clang` / `lld` on `PATH`).
2. From the repository root:
   ```powershell
   python configure.py --release --portable
   ninja windows
   ```
   Outputs: `build/windows/OpenConfluence.exe` and `build/windows/SDL3.dll`.
   Use `python configure.py` without `--release` for a debug build (stops on failed assertions for testing), and omit `--portable` only for local `-march=native` builds.

Other platform targets (`ninja linux`, `ninja android_apk`, `ninja web`) and developer test suites are documented in [port/windows/README.md](port/windows/README.md), [port/linux/README.md](port/linux/README.md), [port/android/README.md](port/android/README.md), [port/web/README.md](port/web/README.md), and [AGENTS.md](AGENTS.md).

---

## Credits

- Based on [OpenCE](https://github.com/OpenCommunityEdition/OpenCE), forked from [bnunu/halo-1](https://github.com/bnunu/halo-1) and [punpckhdq/halo](https://github.com/punpckhdq/halo) (Xbox build `cachebeta.exe`, 01.01.14.2342).
- Original OpenCE leads: Jonas Volman (@bnunu), MrBruh (@cybersecurity), and [OpenCE contributors](https://github.com/OpenCommunityEdition/OpenCE/graphs/contributors).
- UI artwork redraws credited in [AUTHORS.md](AUTHORS.md).

## Licence

OpenCE Confluence is free software under `AGPL-3.0-or-later` (full text in [LICENSE](LICENSE)). Earlier upstream commits and releases remain under [CC0 1.0](LICENSES/CC0-1.0.txt).

- If you modify this software and let others play against your build over a network or server, `AGPL-3.0-or-later` Section 13 requires making your corresponding source available to those users.
- Vendored libraries and fonts carry their own permissive licences under `port/third_party/`, `port/assets/fonts/`, `port/assets/icons/`, and `licenses/` inside release archives.
- This licence covers only the OpenCE / OpenConfluence code and original assets—it grants no rights to Microsoft, Bungie, CMT/SPV3, or Stubbs the Zombie game assets.

## Disclaimer

OpenCE Confluence is an unofficial community fan project and is not affiliated with or endorsed by Microsoft, Xbox Game Studios, Halo Studios, Bungie, Aspyr, or Wideload Games. All trademarks and game assets belong to their respective owners. No game data is included.
