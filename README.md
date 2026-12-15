# Artemis-444 for Nintendo Switch

> [!IMPORTANT]
> **Disclaimer — Presented AS IS:**
> This project has **not been tested by anyone else** — it has only been run and verified on my own setup below, where it works cleanly for me. All of the documentation and writeups in this repository were written by **Neon (AI)**, and everything here (binaries, shaders, patches, and docs) is provided **AS IS** with no guarantees for other hardware, firmware versions, or network environments.
>
> **Tested Environment:**
> - **Host PC:** AMD Ryzen 7 5700X (8-Core) · NVIDIA GeForce RTX 3080 · 64 GB RAM · Windows 11 Pro · Sunshine (`nvenc_preset = 6`, `full_res`, `spatial-aq`) · Virtual Display (`2560×1440 @ 60 Hz`, SDR)
> - **Network:** Wired 1 Gbps Ethernet (PC) → 5 GHz 80 MHz 802.11ac Wi-Fi (`866.7 Mbps` PHY, `MTU 1500`, ~`2 ms` LAN RTT)
> - **Switch Client:** Nintendo Switch (Mariko) · HOS `22.1.0` + Atmosphère (`bsd_lowlatency` & `wlan_lowlatency` IPS patches, `sys-clk` `918 / 153 / 1331`)

**True 10-bit `4:4:4` Linear-Light RGB supersampled game streaming (`2560×1440 → 1280×720 @ 60 fps`, up to `140 Mbps`) with sub-frame latency and cool-fan thermal tuning for Nintendo Switch.**

Forked from [Artemis-Switch v1.5.5](https://github.com/antoinebou12/Artemis-Switch/tree/v1.5.5) (derived from [XITRIX/Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)).

---

## Why Artemis-444?

Nintendo Switch's Tegra X1 NVDEC hardware decoder **only decodes `4:2:0` video**, which throws away 75% of color resolution (blurring fine red/blue UI text, icons, and sharp color edges) and forces lossy gamma-space downscaling on the client.

**Artemis-444 solves this end-to-end across the PC host and Switch client:**

1. **True 10-bit `4:4:4` Linear-Light RGB Tunnel over Standard `4:2:0` HEVC Main10:**
   - Custom Sunshine DirectX pixel shaders (`host-sunshine/`) perform **32-bit float Linear-Light Lanczos-3 `2:1` downsampling (`2560×1440 → 1280×720`)** on the host GPU and pack the full-resolution `G`, `R`, and `B` channels into three `1280×720` quadrants of the 10-bit `Y` luma plane, with flat neutral chroma (`0` wasted chroma bits).
   - Because each quadrant is a clean spatial image, NVENC motion estimation and P-frame prediction work natively across **all three RGB channels** with zero chroma subsampling and zero color-space matrix loss.
   - On the Switch, a single-pass Deko3D fragment shader unpacks the three `1280×720` 10-bit planes straight to `RGBA8` with inline Interleaved Gradient Noise (IGN) dithering in **`~1.8 ms`** at **`153 MHz` GPU**.
2. **Sub-Frame Low-Latency Pipeline:**
   - Zero-wait video queue, Borealis double-buffered swapchain, **JIT Late-Latch VBlank phase-lock** with 2 ms Schmitt-trigger hysteresis, and a dedicated **500 Hz priority controller input polling thread**.
   - Fixes upstream NVDEC/nvMap teardown race (clean exit, no orange-screen crash) and `VideoDecoderThread` self-deadlock on decode errors.
3. **High-Bitrate Switch Wi-Fi (`140 Mbps` sustained, `0%` drops):**
   - Raises Switch `bsd:u` UDP RX/TX buffers (`512 KB` / `64 KB`) and pairs with an optional HOS 22.1.0 `bsdsockets` ExeFS IPS patch (`net.isr.defaultqlimit = 1024` + packed-batch UDP `recv` IPC) and `wlan` `WLC_SET_PM = 0` patch.
4. **Whisper-Quiet Thermal Efficiency:**
   - Closed-loop **NVDEC Dynamic Frequency Scaling (DFS)** tuned to the Tegra X1 Mariko **`384–716.8 MHz` efficiency knee** (avoiding the `979 MHz` `VDD_CORE` voltage/heat cliff that spins up the fan).
   - Validated Mariko handheld `sys-clk` preset (`918 MHz CPU / 153 MHz GPU / 1331 MHz MEM`) runs `1440p60` `4:4:4` RGB at `140 Mbps` with `0` frame drops and stock-quiet fan acoustics.

---

## Real Nintendo Switch Hardware Benchmark

Measured by reading back the **live, uncompressed `1280×720 RGBA8` display swapchain** directly from a Nintendo Switch OLED (`dkCmdBufCopyImageToBuffer`) streaming a real `2560×1440` gameplay frame over **live 5 GHz Wi-Fi (`140 Mbps`)** against a 32-bit Linear-Light PC ground truth:

| Pipeline | RGB PSNR | Luma Y | Chroma C | SSIM | VMAF | ΔE2000 avg (p99) |
|---|---:|---:|---:|---:|---:|---:|
| Stock Artemis Bilinear (`4:2:0` 100M HEVC) | 36.34 dB | 39.67 dB | 41.51 dB | 0.9743 | 89.41 | 2.359 (9.49) |
| Gamma Lanczos-3 (`4:2:0` 100M HEVC) | 37.27 dB | 40.96 dB | 42.18 dB | 0.9759 | 91.54 | 1.965 (8.73) |
| Lossless `4:2:0` P010 Ceiling *(uncompressed limit)* | 45.76 dB | 55.78 dB | 49.22 dB | 0.9966 | 97.28 | 0.635 (3.96) |
| **Live Switch `Artemis-444` Hardware (`140M` Wi-Fi)** | **48.33 dB** *(+12.0)* | **49.80 dB** | **53.80 dB** *(+12.3)* | **0.9966** | **96.89** | **0.780 (2.45)** |

- **16× less total pixel error** vs. Stock Artemis (`+12.0 dB` RGB PSNR) and **17× less color error** (`53.80 dB` Chroma) — beating even the **uncompressed `4:2:0` theoretical ceiling** over live Wi-Fi.
- **Imperceptible color error (`ΔE2000 = 0.780`, below `1.0` JND)** with `0.004`-code RGB neutrality (`dR = -0.149, dG = -0.150, dB = -0.153`) and **87.9%** of all 2.76M subpixels within `±1/255` of the 32-bit PC ground truth.
- **Exact `0.000`-pixel alignment** and **`1.77 ms` GPU render time**, **`0.0 ms` queue wait**, **`0` drops / `0` skips / `0` underruns**.

### 10× Amplified Error Map: Before (`4:2:0` Gamma L3) vs. Live Switch `Artemis-444` Hardware

![10x Error Map Comparison](docs/images/hw_err10x_compare.png)

### 3× Zoomed Comparison: 32-bit PC Ground Truth vs. Live Switch Swapchain

![3x Zoomed Hardware Comparison](docs/images/hw_zoom_compare.png)

> See the complete methodology, 24-frame fast-pan motion test (Tier 2 vs. Tier 3), post-FX audit, and thermal/clock telemetry in **[docs/BENCHMARK.md](docs/BENCHMARK.md)**.

---

## Quick Start

### 1. Nintendo Switch Client
1. Download `Artemis-444.nro` from [Releases](../../releases) and place it in `/switch/Artemis-444/Artemis-444.nro` on your SD card.
   - Uses its own `/switch/Artemis-444/` config & key directory (does not overwrite stock Artemis; automatically preserves an existing `/switch/Artemis-Lanczos/` config if upgrading).
2. Launch via **full-memory title override** (hold `R` while opening a game) or a **3-core Home Screen forwarder** (do **not** use 4-core mode — Core 3 should remain dedicated to HOS `bsdsockets` & Wi-Fi).
3. Recommended in-app stream settings:
   - **Resolution:** `2560×1440` (required for `4:4:4` RGB; `1920×1080` automatically falls back to Linear-Light Lanczos-3 + 4-tap Catmull-Rom chroma)
   - **FPS:** `60`
   - **Codec:** `HEVC` with **10-bit HEVC Main10** enabled
   - **Bitrate:** `100–140 Mbps` (`100 Mbps` works great out of the box; `120–140 Mbps` recommended with the HOS `bsd_lowlatency` patch)
   - **RCAS / Upscaling / Dithering:** `OFF` (inline 10-bit → 8-bit IGN dithering is always active in Pass 1)

### 2. Windows PC Host (Sunshine)
1. Copy the `host-sunshine/` folder to your PC and run an elevated PowerShell prompt:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode on
   ```
   - Automatically backs up your stock Sunshine DirectX shaders (`.stock.bak`) and restarts `SunshineService`.
   - The shaders activate **only on exact 1:1 `2560×1440` SDR 10-bit streams** — all other clients and resolutions transparently use stock Sunshine behavior.
   - Revert anytime with `-Mode off`.
2. Merge [`host-sunshine/sunshine.conf.example`](host-sunshine/sunshine.conf.example) into `C:\Program Files\Sunshine\config\sunshine.conf` (`nvenc_preset = 6`, `nvenc_twopass = full_res`, `nvenc_spatial_aq = enabled`, `fec_percentage = 10`, `nvenc_vbv_increase = 30`).

### 3. Optional Switch OS & Thermal Tuning (Highly Recommended for `100–140 Mbps`)
See **[docs/HOST_AND_SWITCH_SETUP.md](docs/HOST_AND_SWITCH_SETUP.md)** for drop-in files under [`switch-extras/`](switch-extras/):
- **HOS 22.1.0 ExeFS IPS patches:** `bsd_lowlatency` (`net.isr.defaultqlimit = 1024` + packed-batch UDP recv) & `wlan_lowlatency` (`WLC_SET_PM = 0` while awake)
- **80 MHz Wi-Fi unlock** (`/atmosphere/config/system_settings.ini`) + **MTU = 1500**
- **Quiet Mariko `sys-clk` profile:** `918 MHz CPU / 153 MHz GPU / 1331 MHz MEM`

---

## In-Game Overlay Controls

Open the overlay (`Minus + Plus` by default) → **Options → Artemis Settings**:

| Toggle | Default | Purpose |
|---|---:|---|
| **True 4:4:4 RGB / Lanczos-3** | `ON` | Enables single-pass `4:4:4` RGB unpacker at `1440p` (or Linear-Light Lanczos-3 at `1080p`). Turn `OFF` for stock Bilinear A/B comparison. |
| **10-bit HEVC Main10 (next stream)** | `ON` | Requests 10-bit P010 HEVC Main10 from Sunshine (required for `4:4:4` RGB). |
| **NVDEC adaptive clock (DFS)** | `ON` | Closed-loop NVDEC clock scaling (`384–716.8 MHz` cool knee, emergency `844.8 MHz` burst) to eliminate decode stutters without spinning up the fan. |
| **Latency HUD** | `OFF` | Compact 3-line telemetry box (mode, FPS, Mbps, GPU avg/p95 ms, NVDEC MHz, Decode/Queue/Client ms). |

---

## Documentation

- **[docs/BENCHMARK.md](docs/BENCHMARK.md)** — Full ground-truth mathematical benchmark, motion codec analysis, real Switch swapchain verification, and thermal/clock measurements
- **[docs/CHANGELOG.md](docs/CHANGELOG.md)** — Complete technical catalog of every change vs. upstream `Artemis-Switch v1.5.5`
- **[docs/HOST_AND_SWITCH_SETUP.md](docs/HOST_AND_SWITCH_SETUP.md)** — Detailed setup, HOS ExeFS patch notes, `sys-clk` tuning, and building from source

---

## Credits & License

- Built on **[Artemis-Switch](https://github.com/antoinebou12/Artemis-Switch)** (`v1.5.5`, `33e6854`) and **[Moonlight-Switch](https://github.com/XITRIX/Moonlight-Switch)** by XITRIX & contributors.
- Host shaders extend **[LizardByte/Sunshine](https://github.com/LizardByte/Sunshine)** DirectX conversion shaders.
- See [LICENSE](LICENSE) for full upstream licensing details.
