# Artemis-444 Benchmark & Hardware Verification

Complete quantitative evaluation of every stage of the **Artemis-444** pipeline (`2560×1440 → 1280×720 @ 60 fps`), culminating in **live uncompressed swapchain capture directly off Nintendo Switch OLED hardware**.

![Benchmark source frame (2560x1440 Hyrule Castle Town night scene)](images/source_scene.png)

---

## 1. Methodology (Non-Circular Dual Reference)

To avoid circular "grade your own homework" bias, every candidate pipeline was fed the exact Sunshine HLSL `BT.709` Full-Range `P010` output — both **Lossless `P010`** (isolating pure shader math) and **real 10-bit HEVC** (`50`, `100`, and `140 Mbps`) — and scored against **two independent 32-bit float Linear-Light ground truths** computed directly from the uncropped, DPI-aware `2560×1440` PC frame:

1. **Reference A (`Linear Lanczos-3`):** Ideal bandlimited `2:1` downscale in 32-bit linear light.
2. **Reference B (`Linear 2×2 Box SSAA`):** Zero-ringing physical pixel integration (penalizes overshoot/ringing).

Metrics measured: **RGB PSNR**, **Luma Y PSNR**, **Chroma C PSNR**, **SSIM**, **VMAF** (stock FFmpeg `libvmaf`), **CIEDE2000 (`ΔE2000`)** average & `p99`, per-channel RGB bias, and subpixel error histogram.

---

## 2. Live Nintendo Switch Hardware Verification (`140 Mbps` Wi-Fi)

To prove the real end-to-end pipeline on actual silicon (not just offline simulation), the exact `2560×1440` reference frame was displayed 1:1 borderless fullscreen on the Windows PC host (`RTX 3080`) and streamed over **live 5 GHz Wi-Fi (`140 Mbps`)** through:

> **Sunshine Tier 2 `4:4:4` RGB HLSL → NVENC `P6` `full_res` `spatial-aq` → HOS 22.1.0 `bsdsockets` IPS v2 → Tegra X1 NVDEC (`556 MHz`) → Deko3D Single-Pass `4:4:4` Unpacker (`1.77 ms` GPU)**

The Switch's final `1280×720 RGBA8_Unorm` display swapchain was copied directly back to CPU memory via `dkCmdBufCopyImageToBuffer` (zero screenshots/JPEG re-compression) and independently verified with stock `ffmpeg` + raw subpixel analysis:

| Pipeline Stage | RGB PSNR | Luma Y | Chroma C | **SSIM** | **VMAF** | **ΔE2000 avg (p99)** |
|---|---:|---:|---:|---:|---:|---:|
| Stock Artemis Bilinear (`4:2:0`, 100M HEVC) | 36.34 dB | 39.67 dB | 41.51 dB | 0.9743 | 89.41 | 2.359 (9.49) |
| Gamma Lanczos-3 (`4:2:0`, 100M HEVC) | 37.27 dB | 40.96 dB | 42.18 dB | 0.9759 | 91.54 | 1.965 (8.73) |
| Linear-Light L3 + 4-tap CR Chroma (`4:2:0`, 100M HEVC) | 38.17 dB | 44.13 dB | 42.33 dB | 0.9769 | 94.82 | 1.939 (8.33) |
| Lossless `4:2:0` P010 Ceiling *(uncompressed limit)* | 45.76 dB | 55.78 dB | 49.22 dB | 0.9966 | 97.28 | 0.635 (3.96) |
| **REAL LIVE SWITCH `Artemis-444` HARDWARE** | **48.33 dB** *(+12.0)* | **49.80 dB** | **53.80 dB** *(+12.3)* | **0.9966** | **96.89** | **0.780 (2.45)** |

### Key Hardware Measurements
- **Beats the uncompressed `4:2:0` ceiling over live Wi-Fi:** `48.33 dB` RGB PSNR vs. `45.76 dB` lossless `4:2:0` (`+12.0 dB` = **16× lower MSE** than Stock Artemis).
- **17× lower color error:** `53.80 dB` Chroma PSNR (`+12.3 dB` over stock).
- **Below human Just-Noticeable-Difference (`ΔE2000 < 1.0`):** Mean `ΔE2000 = 0.780`, `p99 = 2.45`.
- **Zero RGB color tint:** Per-channel mean bias is `dR = -0.149`, `dG = -0.150`, `dB = -0.153` 8-bit codes (`0.004`-code neutrality across all 3 channels).
- **Subpixel accuracy:** **87.9%** of all 2,764,800 subpixels land within **`±1/255`** of the 32-bit PC ground truth.
- **Exact `0.000`-pixel alignment:** Shifting the capture by even `±1` pixel drops PSNR from `48.33 dB` to `28.2 dB`.
- **Live runtime performance:** **`1.77 ms` avg / `1.77 ms` p95** GPU pass, **`0.0 ms`** queue wait, **`0` network drops / `0` skips / `0` underruns**.

### 10× Amplified Error Map: Before (`4:2:0` Gamma L3) vs. Live Switch `Artemis-444`

![10x Error Map Comparison](images/hw_err10x_compare.png)

### 3× Zoomed Crops: 32-bit PC Ground Truth vs. Live Switch Swapchain

![3x Zoomed Hardware Comparison](images/hw_zoom_compare.png)

### Full Uncompressed `1280×720` Capture Straight Off the Switch Swapchain

![Full live 1280x720 lossless framebuffer](images/switch_hw_live.png)

---

## 3. Why Tier 2 (`R/G/B` Quadrants in `Y`) Beat Tier 3 ("Quad-Zero") in Motion

Before settling on Tier 2 (`G` TL, `R` TR, `B` BL, black BR, flat neutral `Cb/Cr`), we also evaluated an experimental **Tier 3** layout that packed `Y` into TL and split `Cb/Cr` across quadrants to maximize still-frame bit allocation.

On a static I-frame, Tier 3 looked marginally sharper (`45.0 dB` vs. `42.1 dB`), **but a 24-frame fast-pan motion stress test exposed a fatal codec flaw in Tier 3**:

| Layout (24-Frame Fast-Pan Motion P-Frames, 10-bit HEVC) | RGB PSNR | Chroma C PSNR | Bitstream Size | Motion Vectors |
|---|---:|---:|---:|---|
| Tier 3 ("Quad-Zero" split `Y` + `Cb/Cr`) | 45.75 dB | — | 6.4 MB | Broken on 3/4 of chroma sitting over black `Y` |
| **Tier 2 (`R/G/B` Quadrants in `Y` + Flat Chroma)** | **51.07 dB** | **55.44 dB** | **5.0 MB** | **100% native NVENC ME/MC across R, G, and B** |

Because NVENC computes motion vectors primarily from luma (`Y`), placing `R`, `G`, and `B` as three clean spatial tiles inside the `Y` plane gives all three color channels full hardware motion compensation, producing a **22% smaller bitstream** and **+5.3 dB higher motion fidelity**.

---

## 4. `4:2:0` Fallback Path Benchmark (`1080p` / Non-`4:4:4` Streams)

When streaming `1920×1080` or connecting to an unmodified Sunshine host, Artemis-444 automatically uses its **Linear-Light Luma Lanczos-3 + 4-tap Catmull-Rom Type-0 Chroma** shader (zero extra passes, fast Chilliant cubic `sRGB ↔ Linear` polynomial with zero SFU `pow()` stalls).

### A. Real `100 Mbps` 10-bit HEVC (`4:2:0` Stream, `167 KB` frame)

| Pipeline | RGB PSNR | Luma Y | Chroma C | VMAF vs L3 | VMAF vs Box | SSIM | ΔE2000 avg (p99) |
|---|---:|---:|---:|---:|---:|---:|---:|
| Stock Artemis Bilinear | 36.34 | 39.67 | 41.51 | 89.41 | 93.30 | 0.9743 | 2.359 (9.49) |
| Gamma L3 (2×2 ±2 clamp, 2-tap C) | 37.27 | 40.96 | 42.18 | 91.54 | 94.30 | 0.9759 | 1.965 (8.73) |
| Linear-Light Luma L3 + 4×4 anti-ring + 4-tap CR C | 37.90 | 42.72 | 42.30 | 92.12 | 94.78 | 0.9766 | 1.948 (8.46) |
| **Linear-Light Luma L3 (unclamped) + 4-tap CR C** | **38.17** | **44.13** | **42.33** | **94.82** | **94.77** | **0.9769** | **1.939 (8.33)** |
| Full Linear-Light RGB L3 *(extra `RGBA16F` pass, +1.5–2 ms)* | 38.31 | 44.17 | 42.50 | 94.86 | 94.70 | 0.9774 | 1.901 (7.98) |

### B. Lossless Sunshine `P010` (Pure Shader Math Ceiling)

| Pipeline | RGB PSNR | Luma Y | Chroma C | Box SSAA PSNR | ΔE2000 avg (p99) |
|---|---:|---:|---:|---:|---:|
| 8-bit Quantization Ceiling (`gt_l3_8bit`) | 59.16 | 61.56 | 62.81 | 42.17 | 0.284 (0.78) |
| Stock Artemis Bilinear | 39.48 | 41.22 | 46.13 | 42.75 | 1.530 (6.06) |
| Gamma L3 (2×2 ±2 clamp, 2-tap C) | 41.84 | 43.42 | 48.17 | 43.52 | 0.724 (4.97) |
| **Linear-Light Luma L3 + 4-tap CR C** | **45.76** | **55.78** | **49.22** | 41.79 | **0.635 (3.96)** |

![10x Lossless Shader Error Comparison](images/err_lossless_10x.png)

| Glowing Windows (4×) | HUD Hearts (4×) | Night Sky & Stars (4×) | Minimap (4×) |
|---|---|---|---|
| ![Window](images/cmp_window.png) | ![HUD](images/cmp_hud.png) | ![Castle](images/cmp_castle.png) | ![Minimap](images/cmp_minimap.png) |

---

## 5. Post-FX Filter Audit (Why Deblock, Deband, & RCAS Were Removed/Disabled)

Tested on `100 Mbps` & `50 Mbps` 10-bit HEVC streams before migrating to `4:4:4` RGB:

| Configuration | 100M PSNR | 100M VMAF | 100M ΔE2000 | GPU Cost | Decision in Artemis-444 |
|---|---:|---:|---:|---:|---|
| Base (`LinY L3 + 4-tap C + Inline IGN Dither`) | 38.17 | 94.82 | 1.939 | 1 pass | Clean neutral baseline |
| `+ Deblock 30%` *(2nd pass)* | 38.26 | 94.45 | 1.915 | +2nd pass | **Removed** — softens `4:4:4` RGB detail & costs a full GPU pass |
| `+ Deband (2/255)` *(2nd pass)* | 38.17 | 94.80 | 1.938 | +2nd pass | **Removed** — 10-bit HEVC + inline Pass-1 IGN dither eliminates banding at 0 extra passes |
| `+ RCAS 15%` *(2nd pass)* | 38.00 | 95.87 | 1.961 | +1.2 ms | **Default OFF** — lowers true fidelity and doubles GPU pass time at `153 MHz` |
| `- Inline IGN Dither` | 38.21 | — | 1.936 | 0 ms | **Kept ON inline in Pass 1** — only `0.04 dB` cost, prevents 8-bit panel banding |

---

## 6. Thermal, Fan, & Mariko Underclock Telemetry (`1440p60` `4:4:4` RGB)

### Root Cause of Fan Spin-Up
The initial `NvdecDfs` target threshold (`4.0 ms`) pinned Mariko NVDEC at **`979.2 MHz`** 100% of the time, forcing Tegra X1's shared `VDD_CORE` voltage rail to maximum and spinning up the Switch fan within 2–3 minutes.

Retuning `NvdecDfs` in [`HandheldFilter.hpp`](../app/src/streaming/video/deko3d/HandheldFilter.hpp) to target the **`384–716.8 MHz` efficiency knee** (`step up > 8.0 ms`, `step down < 6.0 ms`, `844.8 MHz` emergency ceiling only if `> 10.5 ms`) dropped steady-state NVDEC clocks from **`979 MHz → 556–652 MHz`** with **`0` drops** and dramatically quieter fans.

### Live Mariko Clock Sweep (`sys-clk` on HOS 22.1.0, `1440p60` `4:4:4` RGB)

| CPU (MHz) | GPU (MHz) | MEM (MHz) | NVDEC (MHz) | GPU Render | Result at `140 Mbps` |
|---:|---:|---:|---:|---:|---|
| 612 | 153 | 1331 | 748 | ~2.0 ms | Network drops on `140 Mbps` bursts |
| 714 | 153 | 1331 | 556–652 | ~2.0 ms | Smooth at `40–75 Mbps`, stretches on `125M+` bursts |
| **918** | **153** | **1331** | **556–652** | **~1.8–2.0 ms** | **Rock-solid `60.0 fps`, `0` drops, cool & quiet (Recommended)** |
| 918 | 76 | 1331 | 556 | 6.01 ms | Drops to `30 fps` (and saves ~0 mW — GPU voltage already floors at `153 MHz`) |
| 918 | 153 | 204 | — | — | Starves `1440p60` decode/copy bandwidth (`1331` is lowest valid Mariko handheld MEM clock in upstream `sys-clk`) |

### Network Benchmark (Wired PC → 5 GHz Wi-Fi Switch)

| Metric | Stock HOS / Artemis | Tuned (`bsd_lowlatency` + `wlan_lowlatency` + 80 MHz + MTU 1500) |
|---|---:|---:|
| **LAN Ping RTT** | 5 ms (3–10 ms jitter) | **2 ms** (1–2 ms steady) |
| **Safe Sustained UDP Streaming** | ~35–45 Mbps | **140 Mbps** (`0%` drops, `0` skips, `0` underruns) |
| **Switch `bsd:u` UDP RX Buffer** | 42 KB | **512 KB** (graceful `512→256→128 KB` fallback) |
| **HOS `net.isr.defaultqlimit`** | 256 packets | **1024 packets** + packed multi-packet UDP `recv` IPC |
