# Artemis-444 for Nintendo Switch

> [!IMPORTANT]
> **Disclaimer — Presented AS IS:**
> This project has **not been tested by anyone else** — it has only been run and verified on my own setup below, where it works cleanly for me. All of the documentation and writeups in this repository were written by **Neon (AI)**, and everything here (binaries, shaders, patches, and docs) is provided **AS IS** with no guarantees for other hardware, firmware versions, or network environments.
>
> **Tested Environment:**
> - **Host PC:** AMD Ryzen 7 5700X (8-Core) · NVIDIA GeForce RTX 3080 · 64 GB RAM · Windows 11 Pro · Sunshine (`nvenc_preset = 7`, `full_res`, `nvenc_spatial_aq = disabled`, `nvenc_vbv_increase = 150`, `fec_percentage = 5`) · Virtual Display (`2560×1440 @ 60 Hz`, SDR)
> - **Network:** Wired 1 Gbps Ethernet (PC) → 5 GHz 80 MHz 802.11ac Wi-Fi (`866.7 Mbps` PHY, `MTU 1500`, ~`2 ms` LAN RTT)
> - **Switch Client:** Nintendo Switch (Mariko LCD) · HOS `22.1.0` + Atmosphère (`bsd_lowlatency` & `wlan_lowlatency` IPS patches, `sys-clk` `918 / 153 / 1331`)

**True `4:4:4` Linear-Light supersampled game streaming (`2560×1440 → 1280×720 @ 60 fps`, up to `200+ Mbps`) with 4-Plane `sRGB → BT.709 Tri2Y + S-Chroma` encoding (HEVC 10-bit & H.264), zero-shimmer static IGN dithering (Pass 1 & RCAS), 100 Hz handheld gyro, Joy-Con anti-deadzone, zero-hitch frame pacing, and cool-fan thermal tuning for Nintendo Switch.**

Forked from [Artemis-Switch v1.5.5](https://github.com/antoinebou12/Artemis-Switch/tree/v1.5.5) (derived from [XITRIX/Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)).

---

## What's New in `v1.3.0`

Drop-in client update on top of `v1.2.0`'s `Tri2Y + S-Chroma` wire format (**no host Sunshine shader changes required** if already on `v1.2.0`):

- **Switch HD Rumble & Borealis Vibration Overhaul:** Added `patches/borealis-switch-hd-rumble.patch` (thread-safe vibration handles, accurate device counts, handheld routing, clean teardown), a direct UDP `:48099` (`HDRM`) HD Rumble bridge inside `fastPollLoop()`, deduped standard rumble caching, and `std::lround` clamping for `rumble_force`.
- **Low-Latency `AudrenAudioRenderer` Rewrite:** Replaced Switch audio output with an 8-slot wavebuf ring, wrap-safe 32-bit backlog tracking, preroll cushion on startup/underrun, non-blocking backlog drop cap (no `audrenWaitFrame()` stalls), and clean `stop()` handling.
- **Frame-Pacing Backlog Recovery & Live UDP Telemetry:** Added sustained-backlog drain (`switchBacklogScore`) and 2.5 ms jitter-margin hysteresis phase-lock snap (`switchPhaseSnapStreak`) in `AVFrameHolder`, plus live UDP `:48099` streaming and `net_ms,decq_ms,rtt_ms` columns in `PacingCsvLogger`.
- **Unified Touch Pointer & Two-Finger Scroll Fix:** Consolidated touch/trackpad pointer and scroll handling into `TouchPointerState` inside `InputManager` and fixed two-finger midpoint averaging in `two_finger_scroll_recognizer.cpp`.
- **Switch OS Networking Patches Split Out:** Moved the HOS 22.1.0 `bsd_lowlatency` and updated 49-byte `wlan_lowlatency` (`PM_OFF` + preserved `ldpc_cap`) ExeFS IPS patches and 80 MHz Wi-Fi config into a standalone repo: **[kingtacos/switch-lowlatency-net](https://github.com/kingtacos/switch-lowlatency-net)** (no longer bundled in `Artemis-444`).

---

## What's New in `v1.2.0`

`v1.2.0` is a major visual, input, and frame-pacing overhaul validated against a **5-scene deterministic `1440p60` moving-game `ColorVideoVDP` suite** (`20 cm` close-hold 0-lux viewing) and **live Switch `pacing.csv` hardware telemetry**:

- **4-Plane `sRGB → BT.709 Tri2Y + S-Chroma` (`Flat U/V = 0.5`) Video Pipeline:**
  - Replaces `v1.1.x`'s 6-plane `SqrtRGB Tri4Y/3C` + polyphase `U/V` container with a cleaner, higher-fidelity **4-plane layout**: `Y`, `S-Chroma(Cb)`, `S-Chroma(Cr)`, and `Tri(2·Y)` packed inside the full-resolution `Y` plane, with **zero-fetch flat neutral `U/V = 0.5`** so NVENC spends ~0 bits on 4:2:0 chroma.
  - **Cuts luma branch-flip artifacts by >5,000×** (`34,323` flips in `v1.1.1` → **`6` flips** across `553M` pixels in `v1.2.0`) while eliminating all chroma fold crossings (`0` folds) via smooth odd S-curve companding (`p = 0.65, e = 0.02`, ~2.7× boost in dark/low-saturation chroma).
  - **Works on both 10-bit HEVC Main10 and 8-bit H.264:** Raises `20 cm` close-hold 5-scene mean `ColorVideoVDP` from `9.9353` (`v1.1.1`, min `9.8713`) to **`9.9769`** on HEVC 10-bit (min **`9.9677`**, `+1.85 dB` Deep Shadows over linear chroma) and **`9.9802`** on H.264 (min **`9.9695`**, zero-SAO).
- **Zero-Shimmer Static Spatial IGN Dither in RCAS:**
  - Fixed a subtle 60 Hz still-frame shimmer when optional **RCAS sharpening** is enabled by signaling static spatial IGN (`gl_FragCoord.xy`) through `rcas_fsh.glsl` (`+1.0 ms` GPU cost → `2.79 ms` total @ `153 MHz`).
- **Switch Handheld Gyro & Joy-Con Stick Overhaul:**
  - **Fixed `9.81×` Gravity Bug:** Multiplied libnx `sixaxis.acceleration` (`g`) by `9.80665` (`m/s²`) so Sunshine's virtual DS4 receives the exact `1.00g` gravity vector instead of `0.10g`.
  - **Unblocked Attached Official Handheld Joy-Con SixAxis + 100 Hz IMU Polling:** Polls 200 Hz Switch IMU samples box-averaged to clean **100 Hz** inside `fastPollLoop()` (eliminating 60 Hz aliasing and bogus `(0,0,0)` stop packets), preferring the Right Joy-Con in detached dual mode.
  - **Joy-Con Stick Anti-Deadzone (`14%` Default on Switch):** Cancels Horizon OS's built-in ~15% Joy-Con deadzone stacking with PC game deadzones (configurable `0–45%` per stick under **Settings → Dead zones**, preserving exact stick angle).
- **Zero-Hitch Switch Frame Pacing & Toggleable `pacing.csv` Telemetry:**
  - Removed the `lateLatch` carryover-snap frame-drop loop, replaced it with a **VSync-anchored `10.5 ms` JIT empty-queue wait** driven by **always-on full-frame GPU `passTimes`** (bracketing both `Tri2Y` and `RCAS`), wired up **`frames_queue_size`** (Switch default `2`), elevated the Core 0 render thread to `0x28` above `AudioRecv`, and retuned **`NvdecDfs`** (`537.6 MHz` floor / `652.8 MHz` start / 1-tick step-up).
  - **Live 36-second `180 Mbps` `1440p60` hardware run (`RCAS 25%`, `queue = 2`):** **`0` network drops**, **`0` hitches (`>22 ms`)**, **`0` queue skips**, **`dt p50/p95/p99/max = 16.66 / 16.73 / 16.75 / 17.06 ms`**, full GPU pass **`2.79 ms` avg / `2.85 ms` p95**.
  - Added an opt-in **`Pacing metrics log (pacing.csv)`** toggle (default `OFF`) in the in-game overlay Options tab.

---

## Why Artemis-444?

Nintendo Switch's Tegra X1 NVDEC hardware decoder **only decodes `4:2:0` video**, which throws away 75% of color resolution (blurring fine red/blue UI text, icons, and sharp color edges) and forces lossy gamma-space downscaling on the client.

**Artemis-444 solves this end-to-end across the PC host and Switch client:**

1. **True `4:4:4` Linear-Light Folded Tunnel over Standard `4:2:0` HEVC Main10 or H.264:**
   - Custom Sunshine DirectX pixel shaders (`host-sunshine/`) perform **32-bit float Exact Piecewise Linear-Light `12×12` Lanczos-3 `2:1` downsampling (`2560×1440 → 1280×720`)** on the host GPU, convert to `BT.709 YCbCr`, and pack `Y`, `S-Chroma(Cb)`, `S-Chroma(Cr)`, and `Tri(2·Y)` into the four `1280×720` quadrants of the `Y` plane while emitting zero-fetch flat neutral `U/V = 0.5`.
   - Because every quadrant is a clean spatial image aligned to motion vectors, NVENC motion estimation and P-frame prediction work natively across all luma and chroma channels with zero chroma subsampling loss.
   - On the Switch, a single-pass branchless Deko3D fragment shader unpacks all 4 planes straight to `RGBA8` with zero-shimmer static spatial IGN dithering in **`~1.8 ms`** at **`153 MHz` GPU** (or **`~2.8 ms`** with optional RCAS enabled).
2. **Zero-Hitch Low-Latency Pipeline & Precision Controls:**
   - Borealis double-buffered swapchain, VSync-anchored JIT empty-queue wait, `frames_queue_size = 2`, Core 0 `0x28` render priority, **500 Hz priority controller polling**, **100 Hz handheld gyro**, and **Joy-Con anti-deadzone**.
   - Fixes upstream NVDEC/nvMap teardown race (clean exit, no orange-screen crash) and `VideoDecoderThread` self-deadlock on decode errors.
3. **High-Bitrate Switch Wi-Fi (`140–200 Mbps`, `0%` drops):**
   - Raises Switch `bsd:u` UDP RX/TX buffers (`512 KB` / `64 KB`) and pairs with **[kingtacos/switch-lowlatency-net](https://github.com/kingtacos/switch-lowlatency-net)** (optional standalone HOS 22.1.0 `bsdsockets` & `wlan` ExeFS IPS patches + 80 MHz Wi-Fi unlock).
4. **Whisper-Quiet Thermal Efficiency:**
   - Closed-loop **NVDEC Dynamic Frequency Scaling (DFS)** tuned to the Tegra X1 Mariko **`537.6–716.8 MHz` efficiency knee** (avoiding the `979 MHz` `VDD_CORE` voltage/heat cliff that spins up the fan).
   - Validated Mariko handheld `sys-clk` preset (`918 MHz CPU / 153 MHz GPU / 1331 MHz MEM`) runs `1440p60` `4:4:4` with `0` frame drops and stock-quiet fan acoustics.

---

## Benchmarks

### 1. `v1.2.0` Five-Scene `1440p60` Moving-Game Perceptual Suite (`20 cm` Close-Hold `ColorVideoVDP`)

Evaluated across **5 deterministic `2560×1440 @ 60 fps` moving game scenes** (`s1` SuperTuxKart Dark Night, `s2` SuperTuxKart Bright Day, `s3` SuperTuxKart Abyss Cyan, `s4` Xonotic Fast FPS, `s5` Dark Fog Castle Scene) through real **RTX 3080 NVENC (`200 Mbps CBR`, `P7`, `full_res`, `SAQ=OFF`, `vbv+150`)** at an ultra-strict **`20 cm` handheld viewing distance (0 lux)** on a calibrated `6.2"` `720p` LCD model (`ColorVideoVDP` JOD scale, where `10.000` is mathematically identical):

| Pipeline (`200 Mbps` Switch Ceiling, `20 cm` 0-lux) | `ColorVideoVDP` Mean (Min) | RGB8 / Shad / Deep dB | Luma Flips (`553M` px) | `uv_ps` Fetches | Notes |
|---|---:|---|---:|---:|---|
| Stock `720p 4:2:0` 8-bit *(35 cm reference)* | `9.846` (`9.600`) | — | — | — | Severe chroma subsampling blur |
| `v1.0.0` `RGB-in-Y` `140M P6` *(35 cm reference)* | `9.970` (`9.949`) | — | `0` | `0` | First `4:4:4` tunnel |
| `v1.1.1` HEVC10 `SqrtRGB Tri4Y/3C` (`20 cm`) | `9.9353` (`9.8713`) | `48.2` / `48.4` / `49.2` | `34,323` | `144` | `Tri4Y` branch flips + `1.33 JND` peaks |
| **`v1.2.0` HEVC10 `sRGB Tri2Y + S-Chroma` (`20 cm`)** | **`9.9769`** (**`9.9677`**) | **`47.96` / `47.82` / `48.06`** | **`6`** | **`0`** | **`+1.85 dB` Deep Shadows vs linear chroma, `DkHF 8.6%`** |
| **`v1.2.0` H.264 `sRGB Tri2Y + S-Chroma` (`20 cm`)** | **`9.9802`** (**`9.9695`**) | **`47.00` / `46.97` / —** | **`0`** | **`0`** | **Zero-SAO; `+1.54 dB` shadows vs plain H.264; `s5 = 9.985`** |

### 2. Live Nintendo Switch `v1.2.0` Frame-Pacing Telemetry (`180 Mbps`, `1440p60` HEVC10, `RCAS 25%`)

Captured straight off live Nintendo Switch (Mariko LCD, `918 / 153 / 1331 MHz`, `frames_queue_size = 2`) over 5 GHz Wi-Fi via the built-in `pacing.csv` logger (`36s` continuous stream):

| Metric | Live Switch `v1.2.0` Result |
|---|---:|
| **Network Packet Drops** | **`0`** |
| **Missed VSyncs / Hitches (`>22 ms`)** | **`0`** |
| **Queue Frame Skips** | **`0`** |
| **Frame Present Interval `dt` (`p50 / p95 / p99 / max`)** | **`16.66 / 16.73 / 16.75 / 17.06 ms`** |
| **Full GPU Pass (`Tri2Y + S-Chroma + RCAS + IGN`)** | **`2.79 ms` avg / `2.85 ms` p95** (`2.89 ms` max) |
| **NVDEC Hardware Decode (`537.6–716.8 MHz` DFS)** | **`8.41 ms` avg / `9.17 ms` p95** |
| **Active 60 fps Gameplay Window (`170 Mbps`)** | **`23/23` JIT catches · `10.5–19.8 ms` client latency** |

### 3. Live Nintendo Switch Hardware Swapchain Visual Comparison (`4:2:0` vs. `Artemis-444`)

![10x Error Map Comparison](docs/images/hw_err10x_compare.png)

![3x Zoomed Hardware Comparison](docs/images/hw_zoom_compare.png)

> See the complete `v1.2.0` 5-scene `ColorVideoVDP` breakdown, live Switch `pacing.csv` analysis, `v1.1.x` color-space (`Oklab`/`ICtCp`/`YCoCg`/`BT.709`) & downscaler ablations, and Mariko clock/thermal sweep in **[docs/BENCHMARK.md](docs/BENCHMARK.md)**.

---

## Quick Start

### 1. Nintendo Switch Client
1. Download `Artemis-444.nro` from [Releases](../../releases) and place it in `/switch/Artemis-444/Artemis-444.nro` on your SD card.
   - Uses its own `/switch/Artemis-444/` config & key directory (does not overwrite stock Artemis; automatically preserves an existing `/switch/Artemis-Lanczos/` config if upgrading).
2. Launch via **full-memory title override** (hold `R` while opening a game) or a **3-core Home Screen forwarder** (do **not** use 4-core mode — Core 3 should remain dedicated to HOS `bsdsockets` & Wi-Fi).
3. Recommended in-app stream settings:
   - **Resolution:** `2560×1440` (required for `4:4:4`; `1920×1080` automatically falls back to Linear-Light Lanczos-3 + 4-tap Catmull-Rom chroma)
   - **FPS:** `60`
   - **Codec:** `HEVC (H.265)` with **10-bit HEVC Main10** enabled *(8-bit H.264 is also supported by `v1.2.0` `Tri2Y + S-Chroma`)*
   - **Force Full Range Video:** `ON`
   - **Frames Queue Size:** `2` *(new Switch default in `v1.2.0`)*
   - **Bitrate:** `175–180 Mbps` recommended sweet spot on 5 GHz 80 MHz Wi-Fi with the HOS `bsd_lowlatency` patch (`100–140 Mbps` works great out of the box)
   - **RCAS Sharpening:** `OFF` (neutral reference) or `20–25%` (optional crispness — now zero-shimmer with static spatial IGN in `v1.2.0`, `~2.8 ms` total GPU @ `153 MHz`)
   - **Settings → Dead zones → Anti-Deadzone:** `14%` default on Switch (adjustable `0–45%` per stick)

### 2. Windows PC Host (Sunshine)
> [!WARNING]
> **Upgrading from `v1.1.x` or `v1.0.0`?** `v1.2.0` uses the new 4-plane `sRGB → BT.709 Tri2Y + S-Chroma` wire format. You **must** update **both** the Windows Sunshine shaders (`host-sunshine/shaders/`) and the Switch `Artemis-444.nro` together!

1. Copy the `host-sunshine/` folder to your PC and run an elevated PowerShell prompt:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode on
   ```
   - Automatically backs up your stock Sunshine DirectX shaders (`.stock.bak`) and restarts `SunshineService`.
   - The shaders activate **only on exact 1:1 `2560×1440` streams** — all other clients and resolutions transparently use stock Sunshine behavior.
   - Revert anytime with `-Mode off`.
2. Merge [`host-sunshine/sunshine.conf.example`](host-sunshine/sunshine.conf.example) into `C:\Program Files\Sunshine\config\sunshine.conf` (`nvenc_preset = 7`, `nvenc_twopass = full_res`, `nvenc_spatial_aq = disabled`, `fec_percentage = 5`, `nvenc_vbv_increase = 150`).

### 3. Install Switch OS Networking Patches (Recommended for `140–200 Mbps`)
The HOS 22.1.0 ExeFS IPS patches and 80 MHz Wi-Fi config are maintained separately in **[kingtacos/switch-lowlatency-net](https://github.com/kingtacos/switch-lowlatency-net)** (not bundled in `Artemis-444`):
1. Download the latest release zip from **[kingtacos/switch-lowlatency-net/releases](https://github.com/kingtacos/switch-lowlatency-net/releases)** and extract `atmosphere/` to your Switch SD card (`bsd_lowlatency` + `wlan_lowlatency` IPS patches and optional 80 MHz `system_settings.ini`).
2. Set your Switch 5 GHz Wi-Fi **MTU = `1500`** in System Settings and reboot into Atmosphère.

### 4. Optional Quiet-Fan Mariko `sys-clk` Profile
- Merge [`switch-extras/config/sys-clk/config.ini.example`](switch-extras/config/sys-clk/config.ini.example) into `/config/sys-clk/config.ini` (`918 MHz CPU / 153 MHz GPU / 1331 MHz MEM`).
- See **[docs/HOST_AND_SWITCH_SETUP.md](docs/HOST_AND_SWITCH_SETUP.md)** for full details.

---

## In-Game Overlay Controls

Open the overlay (`Minus + Plus` by default) → **Options → Artemis Settings**:

| Toggle | Default | Purpose |
|---|---:|---|
| **True 4:4:4 RGB / Lanczos-3** | `ON` | Enables single-pass `4:4:4` unpacker at `1440p` (or Linear-Light Lanczos-3 at `1080p`). Turn `OFF` for stock Bilinear A/B comparison. |
| **10-bit HEVC Main10 (next stream)** | `ON` | Requests 10-bit P010 HEVC Main10 from Sunshine (turn `OFF` to use 8-bit H.264 with `Tri2Y + S-Chroma`). |
| **NVDEC adaptive clock (DFS)** | `ON` | Closed-loop NVDEC clock scaling (`537.6–716.8 MHz` cool knee, emergency `844.8 MHz` burst) to prevent decode stutters without spinning up the fan. |
| **Latency HUD** | `OFF` | Compact 3-line telemetry box (mode, FPS, Mbps, full GPU avg/p95 ms, NVDEC MHz, Decode/Queue/Client ms). |
| **Pacing metrics log (`pacing.csv`)** | `OFF` | Opt-in per-second frame-pacing CSV logger written to the Artemis config folder for verifying `0` hitches, drops, and skips. |

---

## Documentation

- **[docs/BENCHMARK.md](docs/BENCHMARK.md)** — `v1.2.0` 5-scene `20 cm` `ColorVideoVDP` suite & live Switch `pacing.csv` telemetry, plus `v1.1.x`/`v1.0.0` ablations, swapchain captures, and thermal/clock measurements
- **[docs/CHANGELOG.md](docs/CHANGELOG.md)** — Complete technical catalog of `v1.2.0`, `v1.1.1`, `v1.1.0`, and `v1.0.0` changes vs. upstream `Artemis-Switch v1.5.5`
- **[docs/HOST_AND_SWITCH_SETUP.md](docs/HOST_AND_SWITCH_SETUP.md)** — Detailed setup, HOS ExeFS patch notes, `sys-clk` tuning, and building from source

---

## Credits & License

- Built on **[Artemis-Switch](https://github.com/antoinebou12/Artemis-Switch)** (`v1.5.5`, `33e6854`) and **[Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)** by XITRIX & contributors.
- Host shaders extend **[LizardByte/Sunshine](https://github.com/LizardByte/Sunshine)** DirectX conversion shaders.
- See [LICENSE](LICENSE) for full upstream licensing details.
