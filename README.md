# Artemis-444 for Nintendo Switch

> [!IMPORTANT]
> **Disclaimer — Presented AS IS:**
> This project has **not been tested by anyone else** — it has only been run and verified on my own setup below, where it works cleanly for me. All of the documentation and writeups in this repository were written by **Neon (AI)**, and everything here (binaries, shaders, patches, and docs) is provided **AS IS** with no guarantees for other hardware, firmware versions, or network environments.
>
> **Tested Environment:**
> - **Host PC:** AMD Ryzen 7 5700X (8-Core) · NVIDIA GeForce RTX 3080 · 64 GB RAM · Windows 11 Pro · Sunshine (`nvenc_preset = 7`, `full_res`, `nvenc_spatial_aq = disabled`, `nvenc_vbv_increase = 150`, `fec_percentage = 5`) · Virtual Display (`2560×1440 @ 60 Hz`, SDR)
> - **Network:** Wired 1 Gbps Ethernet (PC) → 5 GHz 80 MHz 802.11ac Wi-Fi (`866.7 Mbps` PHY, `MTU 1500`, ~`2 ms` LAN RTT)
> - **Switch Client:** Nintendo Switch (Mariko LCD) · HOS `22.1.0` + Atmosphère (`bsd_lowlatency` & `wlan_lowlatency` IPS patches, `sys-clk` `918 / 153 / 1331`)

**True 10-bit `4:4:4` Linear-Light supersampled game streaming (`2560×1440 → 1280×720 @ 60 fps`, up to `200 Mbps`) with 6-Plane Sparse-DZ Polyphase Folded `SqrtRGB → BT.709 YCbCr` encoding, zero-shimmer static IGN dithering, sub-frame latency, and cool-fan thermal tuning for Nintendo Switch.**

Forked from [Artemis-Switch v1.5.5](https://github.com/antoinebou12/Artemis-Switch/tree/v1.5.5) (derived from [XITRIX/Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)).

---

## What's New in `v1.1.1` / `v1.1.0`

`v1.1.x` replaces the `v1.0.0` `RGB-in-Y` quadrant packer with a **6-Plane Sparse-Dead-Zone Polyphase Folded `SqrtRGB(0.01) → BT.709 YCbCr` (`Tri4Y / Tri3C`)** pipeline — verified both across **120 frames of real gameplay** (`+3.22 dB` RGB8, `+5.17 dB` Shadows, `+6.51 dB` Deep Shadows, `-51%` Shadow Oklab ΔE, `VMAF 99.20`, `CAMBI 0.032`) and via **live uncompressed Nintendo Switch swapchain capture** (`50.35 dB` RGB8, `Oklab ΔE 0.171`, `p99.9 0.83`, `60.44 dB` dark `0..64` ramp, `±0.06 lv` across all `0..255` calibrated steps):

- **`v1.1.1` Live-Hardware Polish:**
  - **Zero-Shimmer Static Spatial IGN Dithering:** Replaced 60 Hz animated TPDF dithering with static zero-mean spatial IGN (`+5.2 dB` gameplay `tPSNR` `49.62 → 54.83 dB`, cutting dead-still frame-to-frame subpixel toggling from `12.3%` down to `0.0%` and removing per-frame uniform buffer pushes).
  - **Exact `12×12` Linear-Light Lanczos-3 in `uv_ps`:** Upgraded `convert_yuv420_packed_uv_type0_ps.hlsl` from `4×4` to the exact same `12×12` Lanczos-3 kernel as `y_ps` (running at `1280×720`, 1/4 the pixel count of `y_ps`), eliminating sharp-edge `Tri3C` branch disagreements caught by live Switch swapchain validation.
- **6-Plane Folded `Tri4Y / Tri3C` Container (`v1.1.0`):** Uses all four `1280×720` `Y` quadrants (`Y`, `Tri(3·Cb)`, `Tri(3·Cr)`, `Tri(4·Y)`) plus motion-aligned polyphase Sparse-DZ `U/V` branch hints (flat neutral `0.5` on `>99%` of pixels, ~0 extra chroma bitrate) to give luma **4×** and chroma **3×** effective quantization precision inside standard 10-bit `4:2:0` HEVC Main10.
- **`SqrtRGB(0.01) → BT.709 YCbCr` Perceptual Warp:** Applies `(sqrt(c + 0.01) - 0.1) / (sqrt(1.01) - 0.1)` to `R, G, B` prior to `BT.709 YCbCr` (`0.2126 R + 0.7152 G + 0.0722 B`), allocating up to **22×** effective precision in dark shadows and **16.5×** in dark chroma while aligning `Tri4Y` with human luminance sensitivity.
- **Exact Piecewise IEC 61966-2-1 sRGB + Exact `P010 round()`:** Eliminates deep-shadow cubic approximation error and removes DX11 `R16_UNORM >> 6` floor truncation bias (`3.6×` lower dark bias).
- **Zero-Config Compatibility Fallback:** A `32×32` bottom-right marker auto-detects `v1.1.x` `4:4:4` streams on the Switch while seamlessly falling back to `1080p` / stock `4:2:0` Linear-Light Lanczos-3 for all other resolutions and hosts.

---

## Why Artemis-444?

Nintendo Switch's Tegra X1 NVDEC hardware decoder **only decodes `4:2:0` video**, which throws away 75% of color resolution (blurring fine red/blue UI text, icons, and sharp color edges) and forces lossy gamma-space downscaling on the client.

**Artemis-444 solves this end-to-end across the PC host and Switch client:**

1. **True 10-bit `4:4:4` Linear-Light Folded Tunnel over Standard `4:2:0` HEVC Main10:**
   - Custom Sunshine DirectX pixel shaders (`host-sunshine/`) perform **32-bit float Exact Piecewise Linear-Light `12×12` Lanczos-3 `2:1` downsampling (`2560×1440 → 1280×720`)** on the host GPU, apply `SqrtRGB(0.01) → BT.709 YCbCr`, and pack `Y`, `Tri(3·Cb)`, `Tri(3·Cr)`, and `Tri(4·Y)` into the four `1280×720` quadrants of the 10-bit `Y` plane with motion-aligned Sparse-DZ polyphase `Cb/Cr` branch hints in `U/V`.
   - Because every quadrant is a clean spatial image aligned to `MV/2` motion vectors, NVENC motion estimation and P-frame prediction work natively across all luma and chroma channels with zero chroma subsampling loss.
   - On the Switch, a single-pass branchless Deko3D fragment shader unpacks all 6 planes straight to `RGBA8` with zero-shimmer static spatial IGN dithering in **`~1.8 ms`** at **`153 MHz` GPU**.
2. **Sub-Frame Low-Latency Pipeline:**
   - Zero-wait video queue, Borealis double-buffered swapchain, **JIT Late-Latch VBlank phase-lock** with 2 ms Schmitt-trigger hysteresis, and a dedicated **500 Hz priority controller input polling thread**.
   - Fixes upstream NVDEC/nvMap teardown race (clean exit, no orange-screen crash) and `VideoDecoderThread` self-deadlock on decode errors.
3. **High-Bitrate Switch Wi-Fi (`140–200 Mbps`, `0%` drops):**
   - Raises Switch `bsd:u` UDP RX/TX buffers (`512 KB` / `64 KB`) and pairs with an optional HOS 22.1.0 `bsdsockets` ExeFS IPS patch (`net.isr.defaultqlimit = 1024` + packed-batch UDP `recv` IPC) and `wlan` `WLC_SET_PM = 0` patch.
4. **Whisper-Quiet Thermal Efficiency:**
   - Closed-loop **NVDEC Dynamic Frequency Scaling (DFS)** tuned to the Tegra X1 Mariko **`384–716.8 MHz` efficiency knee** (avoiding the `979 MHz` `VDD_CORE` voltage/heat cliff that spins up the fan).
   - Validated Mariko handheld `sys-clk` preset (`918 MHz CPU / 153 MHz GPU / 1331 MHz MEM`) runs `1440p60` `4:4:4` with `0` frame drops and stock-quiet fan acoustics.

---

## Benchmarks

### 1. Real 120-Frame Gameplay Benchmark (`v1.0.0` vs. `v1.1.0`)

Measured across **120 consecutive `2560×1440 @ 60 fps` gameplay frames** (including dark fog, shadow gradients, fast camera pans, and fine foliage) through real `RTX 3080` NVENC HEVC Main10 (`CBR 200 Mbps`, `P7`, `full_res`, `SAQ=OFF`, `vbv+150` vs. `v1.0.0` `140M P6 SAQ+30`):

| Pipeline (`120f` real gameplay) | RGB8 PSNR (min) | R / G / B | Shadows (`<0.25`) | Deep (`<0.12`) | Oklab ΔE (Shad / **p99.9**) | Chroma | HF Ret. | VMAF | CAMBI | Bitrate |
|---|---|---|---:|---:|---|---:|---:|---:|---:|---:|
| `v1.0.0` (`RGB-in-Y`, 140M P6) | `46.63` (`42.49`) | `46.33 / 46.78 / 46.84` | `46.15` | `46.08` | `0.377` (`0.482` / `3.22`) | `52.17` | `0.970` | `98.98` | `0.006` | `113.7M` |
| 6p Linear `Tri4Y/3C` (`YCoCg`) | `50.06` (`43.55`) | `49.47 / 51.08 / 49.80` | `49.96` | `50.39` | `0.248` (`0.314` / —) | `55.09` | `0.991` | — | — | `177.4M` |
| 6p `SqrtY(0.01)` (`YCoCg`) | `49.98` (`43.72`) | `49.42 / 50.99 / 49.72` | `50.64` | `50.75` | `0.250` (`0.281` / —) | `55.10` | `0.992` | — | — | `176.9M` |
| 6p `SqrtRGB(0.01)` (`YCoCg`) | `49.80` (`43.66`) | `49.10 / 50.58 / 49.92` | `51.30` | `52.23` | `0.256` (`0.251` / `1.62`) | `54.72` | `0.997` | `99.19` | `0.030` | `177.5M` |
| **`v1.1.0`: `SqrtRGB(0.01)` → `BT.709`** | **`49.85`** (**`44.09`**) | `48.97` / **`51.83`** / `49.33` | **`51.32`** | **`52.59`** | **`0.240`** (**`0.236`** / **`1.40`**) | **`55.22`** | **`0.992`** | **`99.20`** | **`0.032`** | **`177.2M`** |

- **`+3.22 dB`** RGB8 PSNR, **`+5.17 dB`** Shadows, **`+6.51 dB`** Deep Shadows, and **`+3.05 dB`** Chroma over `v1.0.0`.
- **Perceptually transparent:** `Oklab ΔE = 0.240` overall and **`0.236` in shadows** (~4× below the `1.0` Just-Noticeable-Difference threshold), **`-57%`** lower worst-case `p99.9` error (`3.22 → 1.40`), Netflix **`VMAF = 99.20`**, and Netflix **`CAMBI = 0.032`** (`0–24` scale, where `5.0` is mildly annoying).

### 2. Live Nintendo Switch Hardware Swapchain Baseline (`v1.0.0` vs. Stock `4:2:0`)

Measured by reading back the **live, uncompressed `1280×720 RGBA8` display swapchain** directly from a Nintendo Switch (Mariko LCD) (`dkCmdBufCopyImageToBuffer`) streaming a real `2560×1440` gameplay frame over **live 5 GHz Wi-Fi** against a 32-bit Linear-Light PC ground truth:

| Pipeline | RGB PSNR | Luma Y | Chroma C | SSIM | VMAF | ΔE2000 avg (p99) |
|---|---:|---:|---:|---:|---:|---:|
| Stock Artemis Bilinear (`4:2:0` 100M HEVC) | 36.34 dB | 39.67 dB | 41.51 dB | 0.9743 | 89.41 | 2.359 (9.49) |
| Gamma Lanczos-3 (`4:2:0` 100M HEVC) | 37.27 dB | 40.96 dB | 42.18 dB | 0.9759 | 91.54 | 1.965 (8.73) |
| Lossless `4:2:0` P010 Ceiling *(uncompressed limit)* | 45.76 dB | 55.78 dB | 49.22 dB | 0.9966 | 97.28 | 0.635 (3.96) |
| **Live Switch `Artemis-444 v1.0.0` (`140M` Wi-Fi)** | **48.33 dB** *(+12.0)* | **49.80 dB** | **53.80 dB** *(+12.3)* | **0.9966** | **96.89** | **0.780 (2.45)** |

### 10× Amplified Error Map: Before (`4:2:0` Gamma L3) vs. Live Switch `Artemis-444` Hardware

![10x Error Map Comparison](docs/images/hw_err10x_compare.png)

### 3× Zoomed Comparison: 32-bit PC Ground Truth vs. Live Switch Swapchain

![3x Zoomed Hardware Comparison](docs/images/hw_zoom_compare.png)

> See the complete methodology, `v1.1.0` color-space (`Oklab` / `ICtCp` / `YCoCg` / `BT.709`) and anti-ringing downscaler ablations, motion tests, post-FX audit, and thermal/clock telemetry in **[docs/BENCHMARK.md](docs/BENCHMARK.md)**.

---

## Quick Start

### 1. Nintendo Switch Client
1. Download `Artemis-444.nro` from [Releases](../../releases) and place it in `/switch/Artemis-444/Artemis-444.nro` on your SD card.
   - Uses its own `/switch/Artemis-444/` config & key directory (does not overwrite stock Artemis; automatically preserves an existing `/switch/Artemis-Lanczos/` config if upgrading).
2. Launch via **full-memory title override** (hold `R` while opening a game) or a **3-core Home Screen forwarder** (do **not** use 4-core mode — Core 3 should remain dedicated to HOS `bsdsockets` & Wi-Fi).
3. Recommended in-app stream settings:
   - **Resolution:** `2560×1440` (required for `4:4:4`; `1920×1080` automatically falls back to Linear-Light Lanczos-3 + 4-tap Catmull-Rom chroma)
   - **FPS:** `60`
   - **Codec:** `HEVC` with **10-bit HEVC Main10** enabled
   - **Force Full Range Video:** `ON`
   - **Bitrate:** `140–200 Mbps` (`100–140 Mbps` works great out of the box; `140–200 Mbps` recommended with the HOS `bsd_lowlatency` patch)
   - **RCAS / Upscaling / Dithering:** `OFF` (inline 10-bit → 8-bit static spatial IGN dithering is always active in Pass 1)

### 2. Windows PC Host (Sunshine)
> **Upgrading from `v1.0.0`?** You **must** update **both** the Windows Sunshine shaders (`host-sunshine/shaders/`) and the Switch `Artemis-444.nro` together — `v1.1.0` uses the new 6-plane folded `SqrtRGB → BT.709 YCbCr` wire format.

1. Copy the `host-sunshine/` folder to your PC and run an elevated PowerShell prompt:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode on
   ```
   - Automatically backs up your stock Sunshine DirectX shaders (`.stock.bak`) and restarts `SunshineService`.
   - The shaders activate **only on exact 1:1 `2560×1440` SDR 10-bit streams** — all other clients and resolutions transparently use stock Sunshine behavior.
   - Revert anytime with `-Mode off`.
2. Merge [`host-sunshine/sunshine.conf.example`](host-sunshine/sunshine.conf.example) into `C:\Program Files\Sunshine\config\sunshine.conf` (`nvenc_preset = 7`, `nvenc_twopass = full_res`, `nvenc_spatial_aq = disabled`, `fec_percentage = 5`, `nvenc_vbv_increase = 150`).

### 3. Optional Switch OS & Thermal Tuning (Highly Recommended for `140–200 Mbps`)
See **[docs/HOST_AND_SWITCH_SETUP.md](docs/HOST_AND_SWITCH_SETUP.md)** for drop-in files under [`switch-extras/`](switch-extras/):
- **HOS 22.1.0 ExeFS IPS patches:** `bsd_lowlatency` (`net.isr.defaultqlimit = 1024` + packed-batch UDP recv) & `wlan_lowlatency` (`WLC_SET_PM = 0` while awake)
- **80 MHz Wi-Fi unlock** (`/atmosphere/config/system_settings.ini`) + **MTU = 1500**
- **Quiet Mariko `sys-clk` profile:** `918 MHz CPU / 153 MHz GPU / 1331 MHz MEM`

---

## In-Game Overlay Controls

Open the overlay (`Minus + Plus` by default) → **Options → Artemis Settings**:

| Toggle | Default | Purpose |
|---|---:|---|
| **True 4:4:4 RGB / Lanczos-3** | `ON` | Enables single-pass `4:4:4` unpacker at `1440p` (or Linear-Light Lanczos-3 at `1080p`). Turn `OFF` for stock Bilinear A/B comparison. |
| **10-bit HEVC Main10 (next stream)** | `ON` | Requests 10-bit P010 HEVC Main10 from Sunshine (required for `4:4:4`). |
| **NVDEC adaptive clock (DFS)** | `ON` | Closed-loop NVDEC clock scaling (`384–716.8 MHz` cool knee, emergency `844.8 MHz` burst) to eliminate decode stutters without spinning up the fan. |
| **Latency HUD** | `OFF` | Compact 3-line telemetry box (mode, FPS, Mbps, GPU avg/p95 ms, NVDEC MHz, Decode/Queue/Client ms). |

---

## Documentation

- **[docs/BENCHMARK.md](docs/BENCHMARK.md)** — Full 120-frame `v1.1.0` gameplay benchmark, `Oklab`/`ICtCp`/`YCoCg`/`BT.709` & anti-ringing ablations, real Switch swapchain verification, and thermal/clock measurements
- **[docs/CHANGELOG.md](docs/CHANGELOG.md)** — Complete technical catalog of `v1.1.0` and `v1.0.0` changes vs. upstream `Artemis-Switch v1.5.5`
- **[docs/HOST_AND_SWITCH_SETUP.md](docs/HOST_AND_SWITCH_SETUP.md)** — Detailed setup, HOS ExeFS patch notes, `sys-clk` tuning, and building from source

---

## Credits & License

- Built on **[Artemis-Switch](https://github.com/antoinebou12/Artemis-Switch)** (`v1.5.5`, `33e6854`) and **[Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)** by XITRIX & contributors.
- Host shaders extend **[LizardByte/Sunshine](https://github.com/LizardByte/Sunshine)** DirectX conversion shaders.
- See [LICENSE](LICENSE) for full upstream licensing details.
