# Artemis-444 Benchmark & Hardware Verification

Complete quantitative evaluation of every stage of the **Artemis-444** pipeline (`2560×1440 → 1280×720 @ 60 fps`), covering the **`v1.2.0` five-scene `20 cm` close-hold `ColorVideoVDP` perceptual suite & live Switch `pacing.csv` telemetry**, the **`v1.1.x` 120-frame gameplay & color-space ablations**, and the **`v1.0.0` live uncompressed swapchain capture directly off Nintendo Switch (Mariko LCD) hardware**.

![Benchmark source frame (2560x1440 Hyrule Castle Town night scene)](images/source_scene.png)

---

## 1. `v1.2.0` Five-Scene Deterministic `1440p60` Suite (`ColorVideoVDP` at `20 cm` & `35 cm`)

To move beyond single-game stills and capture real handheld compression artifacts (dark fog, shadow gradients, fast FPS motion, saturated cyan/red edges, and high-frequency foliage), we built a **5-scene deterministic `2560×1440 @ 60 fps` moving game suite**:
- **`s1`:** SuperTuxKart — Dark Night track (deep shadows, specular highlights, dark road grain)
- **`s2`:** SuperTuxKart — Bright Day track (foliage, high-contrast sky/edges)
- **`s3`:** SuperTuxKart — Abyss Cyan (saturated neon/cyan gradients, dark underwater)
- **`s4`:** Xonotic — Fast Arena FPS (rapid camera pans, high-frequency HUD/textures)
- **`s5`:** Dark Fog Castle Scene (`OOT`) — dense volumetric dark fog & near-black gradients

Each candidate was encoded through real **RTX 3080 NVENC (`200 Mbps CBR`, `P7`, `full_res`, `SAQ=OFF`, `vbv+150`)** at the Switch Wi-Fi ceiling, unpacked with the exact Switch Deko3D shader math + static spatial IGN dither, and scored with **`ColorVideoVDP`** on a calibrated `6.2"` `1280×720` LCD display model at **0 lux** and an ultra-strict **`20 cm` close-hold viewing distance** (plus `35 cm` normal handheld distance):

| Pipeline (`5-scene 1440p60`, `200 Mbps` Switch Ceiling) | Viewing Dist | `ColorVideoVDP` Mean (Min) | RGB8 / Shad / Deep dB | Luma Flips (`553M` px) | `uv_ps` Fetches | Key Finding |
|---|---:|---:|---|---:|---:|---|
| Stock `720p 4:2:0` 8-bit | `35 cm` | `9.846` (`9.600`) | — | — | — | Severe 4:2:0 chroma blur |
| `v1.0.0` `RGB-in-Y` (`140M P6`) | `35 cm` | `9.970` (`9.949`) | — | `0` | `0` | First `4:4:4` baseline |
| `v1.1.1` HEVC10 `SqrtRGB Tri4Y/3C` | `20 cm` | `9.9353` (`9.8713`) | `48.2` / `48.4` / `49.2` | `34,323` | `144` | `Tri4Y` branch-flip peaks (`0.76 / 1.11 / 1.33 JND`) |
| **`v1.2.0` HEVC10 `sRGB Tri2Y + S-Chroma`** | **`20 cm`** | **`9.9769`** (**`9.9677`**) | **`47.96` / `47.82` / `48.06`** | **`6`** | **`0`** | **`+1.85 dB` Deep Shadows vs `Tri2Y+1C`, `DkHF 8.6%`** |
| **`v1.2.0` H.264 `sRGB Tri2Y + S-Chroma`** | **`20 cm`** | **`9.9802`** (**`9.9695`**) | **`47.00` / `46.97` / —** | **`0`** | **`0`** | **Zero-SAO; `+1.54 dB` shadows vs plain H.264; `s5 = 9.985` (`0.17 JND`)** |

*Note: At `250 Mbps` (tested live on PC NVENC), `v1.2.0` H.264 `Tri2Y + S-Chroma` reaches **`35 cm` Mean `9.993` / Min `9.988`** (`s5` Dark Fog = `0.013 JND`), while `175–180 Mbps` is the rock-solid zero-drop sweet spot on Nintendo Switch 5 GHz 80 MHz Wi-Fi.*

### Why `v1.2.0` `sRGB Tri2Y + S-Chroma` Replaced `v1.1.1` `SqrtRGB Tri4Y/3C`
1. **Eliminated `Tri4Y` Branch-Flip Spikes (`34,323 → 6` flips):** `v1.1.1`'s `4×` folded luma quadrant (`Tri(4·Y)`) created narrow `0.25`-width branches where HEVC quantization errors near a fold boundary could snap to the wrong branch (`43k` flips live on `s1`, peaking at `1.33 JND` at `20 cm`). Switching to **`Tri(2·Y)`** doubles branch width and cuts flips by **>5,000×** while still providing 11-bit luma in HEVC10 and 9-bit luma in 8-bit H.264.
2. **Zero-Fold `S-Chroma(p = 0.65, e = 0.02)` + Zero-Fetch `U/V = 0.5`:** Instead of `Tri(3·Cb/Cr)` + 144-tap `uv_ps` polyphase branch hints, smooth odd S-curve companding boosts dark/low-saturation chroma precision by **~2.7×** (`+1.85 dB` Deep Shadows over uncompanded chroma) with **zero fold discontinuities** and **zero `uv_ps` texture fetches**, freeing the entire NVENC CBR bitrate budget for the four full-resolution `Y` quadrants.
3. **Works on Both 10-bit HEVC Main10 and 8-bit H.264:** Because `Tri(2·Y)` and `S-Chroma` require no `U/V` side-channel hints and stay cleanly within 8-bit precision tolerances, users can now choose either **10-bit HEVC Main10** (best dark-shadow PSNR & lowest banding) or **8-bit H.264** (zero HEVC SAO smoothing on subtle dark fog textures).
4. **Zero-Shimmer RCAS Option:** Bit 31 of `postConstants.control[3]` forces static spatial IGN dithering inside `rcas_fsh.glsl`, removing 60 Hz still-frame shimmer for users who prefer subtle `20–25%` RCAS sharpening to counter HEVC SAO softness.

### Live Nintendo Switch `v1.2.0` Frame-Pacing Telemetry (`pacing.csv`)

Verified over a live **36-second `1440p60` HEVC10 stream at `180 Mbps`** (`RCAS 25%`, `frames_queue_size = 2`, Mariko LCD `918 / 153 / 1331 MHz`, live 5 GHz Wi-Fi) using the built-in `Pacing metrics log (pacing.csv)` toggle:

| Live Switch Metric (`36s`, `180 Mbps`, `RCAS 25%`) | Measured Value |
|---|---:|
| **Network Drops** | **`0`** |
| **Hitches / Missed VSyncs (`dt > 22 ms`)** | **`0`** |
| **Queue Skips** | **`0`** |
| **Present Interval `dt` (`p50 / p95 / p99 / max`)** | **`16.66 / 16.73 / 16.75 / 17.06 ms`** |
| **Full GPU Pass (`Tri2Y + S-Chroma + RCAS + IGN`)** | **`2.79 ms` avg / `2.85 ms` p95** (`2.89 ms` max) |
| **NVDEC Decode (`537.6–716.8 MHz` DFS)** | **`8.41 ms` avg / `9.17 ms` p95** |
| **Active 60 fps Gameplay Stretch (`t = 30–36s`, `170 Mbps`)** | **`0` hitches · `0` skips · `0` drops · `23/23` JIT catches (`10.5–19.8 ms` client latency)** |

---

## 2. Historical Baseline: `v1.1.0` Full 120-Frame Real-Gameplay Benchmark (`200 Mbps CBR`)

To test real-world motion, volumetric fog, deep shadows, and high-frequency foliage rather than synthetic stills, **120 consecutive `2560×1440 @ 60 fps` lossless gameplay frames** were downscaled in 32-bit float Linear-Light Lanczos-3, encoded through real **RTX 3080 `hevc_nvenc` Main10** (`-preset p7 -tune ull -multipass fullres -spatial-aq 0 -bf 0 -zerolatency 1 -rc cbr -b:v 200M`, VBV `+150%`), decoded back to 10-bit `P010`, unpacked through the exact Switch shader math + 60 Hz animated TPDF dither (`8-bit` display output), and scored against the 32-bit ground truth:

| Pipeline (`120f` gameplay, `8-bit` output) | RGB8 PSNR (min) | R / G / B | Shadows (`<0.25`) | Deep (`<0.12`) | Oklab ΔE (Shad / **p99.9**) | Chroma | HF Ret. | VMAF | CAMBI | Bitrate |
|---|---|---|---:|---:|---|---:|---:|---:|---:|---:|
| `v1.0.0` (`RGB-in-Y`, 140M P6 SAQ+30) | `46.63` (`42.49`) | `46.33 / 46.78 / 46.84` | `46.15` | `46.08` | `0.377` (`0.482` / `3.22`) | `52.17` | `0.970` | `98.98` | `0.006` | `113.7M` |
| 6p Linear `Tri4Y/3C` (`YCoCg`, CBR 200M) | `50.06` (`43.55`) | `49.47 / 51.08 / 49.80` | `49.96` | `50.39` | `0.248` (`0.314` / —) | `55.09` | `0.991` | — | — | `177.4M` |
| 6p `SqrtY(0.01)` (`YCoCg`, CBR 200M) | `49.98` (`43.72`) | `49.42 / 50.99 / 49.72` | `50.64` | `50.75` | `0.250` (`0.281` / —) | `55.10` | `0.992` | — | — | `176.9M` |
| 6p `SqrtRGB(0.01)` (`YCoCg`, CBR 200M) | `49.80` (`43.66`) | `49.10 / 50.58 / 49.92` | `51.30` | `52.23` | `0.256` (`0.251` / `1.62`) | `54.72` | `0.997` | `99.19` | `0.030` | `177.5M` |
| **`v1.1.0`: `SqrtRGB(0.01)` → `BT.709 YCbCr`** | **`49.85`** (**`44.09`**) | `48.97` / **`51.83`** / `49.33` | **`51.32`** | **`52.59`** | **`0.240`** (**`0.236`** / **`1.40`**) | **`55.22`** | **`0.992`** | **`99.20`** | **`0.032`** | **`177.2M`** |
| `SqrtRGB(0.02)` → `BT.709 YCbCr` | `49.87` (`44.09`) | `49.00 / 51.82 / 49.35` | `51.23` | `52.11` | `0.238` (`0.239` / `1.46`) | `55.27` | `0.992` | `99.20` | `0.033` | `177.7M` |

### Key `v1.1.0` Improvements Verified
- **`+3.22 dB` RGB8 / `+5.17 dB` Shadows / `+6.51 dB` Deep Shadows** over `v1.0.0`, with **`+1.60 dB`** higher worst-case frame (`42.49 → 44.09 dB`) and **`+3.05 dB`** higher Chroma (`52.17 → 55.22 dB`).
- **Perceptually uniform darks and brights:** Shadow Oklab ΔE (`0.236`) is now *lower* than the full-frame average (`0.240`), cutting shadow perceptual error by **`51%`** vs. `v1.0.0` (`0.482`) and worst-case `p99.9` error by **`57%`** (`3.22 → 1.40`).
- **Zero measurable banding or blockiness:** Netflix **`VMAF = 99.20`**, Netflix **`CAMBI = 0.032`** (on a `0–24` scale where `5.0` is mildly annoying), and HEVC block-boundary ratio **`Blk8 = 1.000`, `Blk16 = 1.004`** (shadow 16 px seam jump cut from `0.83 lv` in `v1.0.0` to `0.46 lv`).
- **Component-level ablation gains verified independently:**
  - **Exact `P010 round()`:** `+0.10 dB` RGB10, `+0.08 dB` RGB8, and **`3.6×` lower dark truncation bias** (`-0.0604 lv → -0.0167 lv`).
  - **60 Hz Frame-Animated Zero-Mean TPDF Dither (`r1 - r2`):** `+0.21 dB` single-frame RGB8, `+0.26 dB` Deep Shadows, and **`+0.99 dB` 4-frame eye-integrated calm PSNR** (`52.44 → 53.43 dB`).
  - **`nvenc_spatial_aq = disabled`:** Turning Spatial AQ off on folded triangle-wave planes improved overall RGB by `+0.16 dB`, Shadows by `+0.18 dB`, and Deep Shadows by `+0.23 dB`.

---

## 3. `v1.1.0` Design Ablations (Color Space & Anti-Ringing Downscaler)

### A. Perceptual Color Space Sweep (`45f` gameplay, `200M CBR P7`, 6-Plane `Tri4Y / Tri3C`)

Inspired by Netflix's perceptual chroma / `ICtCp` research, we benchmarked `Oklab`, `ICtCp` (BT.2100 PQ `203-nit` & `100-nit`), `YCoCg`, and `BT.709 YCbCr` inside our 6-plane folded container:

| Color Space (in 6p `Tri4Y / Tri3C`) | RGB8 (min) | R / G / B | Shad / Deep | Oklab ΔE (Shad / **p99.9**) | Chroma | Fold Out (`C1/C2`) | Bitrate |
|---|---|---|---:|---|---:|---:|---:|
| `SqrtRGB(0.01)` → `YCoCg` | `51.57` (`47.12`) | `51.15 / 52.15 / 51.48` | `53.08 / 53.92` | `0.209` (`0.204` / `1.09`) | `56.25` | `0.6% / 0.0%` | `142.4M` |
| `Oklab` tight (`±0.28/0.32`) | `50.92` (`46.66`) | `50.38 / 52.67 / 50.13` | `51.81 / 52.89` | `0.201` (`0.211` / `1.40`) | `56.80` | `1.0% / 0.2%` | `149.4M` |
| `Oklab` eps `5e-4` (`±0.28/0.32`) | `51.05` (`46.19`) | `50.51 / 52.77 / 50.29` | `51.54 / 52.90` | `0.200` (`0.221` / `1.44`) | `56.95` | `1.8% / 0.8%` | `153.1M` |
| `ICtCp` PQ-203nit | `50.47` (`45.29`) | `48.85 / 51.85 / 51.36` | `51.56 / 53.62` | `0.216` (`0.214` / `1.41`) | `56.56` | `16.2% / 0.6%` | `158.2M` |
| `ICtCp` PQ-100nit | `50.70` (`45.09`) | `49.03 / 52.28 / 51.50` | `52.33 / 53.34` | `0.208` (`0.199` / `1.16`) | `56.56` | `14.4% / 0.5%` | `157.7M` |
| **`SqrtRGB(0.01)` → `BT.709 YCbCr`** | `51.43` (**`47.50`**) | `50.81` / **`53.23`** / `50.72` | `52.91` / **`54.01`** | **`0.196`** (**`0.194`** / **`0.94`**) | **`56.63`** | **`0.2% / 0.2%`** | **`141.6M`** |
| `SqrtRGB(0.01)` → `YCoCg` `Tri5C` | `51.64` (`47.15`) | `51.37 / 51.84 / 51.73` | `53.18 / 53.30` | `0.210` (`0.204` / `1.50`) | `57.40` | `0.1% / 0.0%` | `157.1M` |

- **Why `SqrtRGB(0.01) → BT.709 YCbCr` beat even `Oklab` on `Oklab ΔE`:** Full LMS inverse matrices (`Oklab` / `ICtCp`) have high condition numbers (`+4.08 L - 3.31 M`) that amplify HEVC quantization noise into `R`/`B` (`p99.9 = 1.40–1.44`), and `ICtCp` triggers `14–16%` chroma fold crossings (`+15 Mbps`). Conversely, `YCoCg` over-weights Blue (`0.25` vs `0.0722`) inside `Tri4Y`. `BT.709 YCbCr` puts `71.5%` Green luminance weight into `Tri4Y` with low matrix gain and `0.2%` fold crossings, beating every other space on `Oklab ΔE`, `p99.9`, `min` frame, and bitrate.

### B. Anti-Ringing Downscaler Check (`45f` native `1440p → 720p`, `SqrtRGB BT.709`)

| Downscaler (`2560×1440 → 1280×720`) | RGB8 (min) | Shad / Deep | Oklab ΔE (Shad / p99.9) | HF Sharpness | Ringing (`>1 lv`) | Bitrate |
|---|---|---:|---|---:|---:|---:|
| **Lanczos-3 `12×12` (kept)** | `51.43` (`47.21`) | `52.90 / 53.98` | `0.196` (`0.195` / `0.94`) | **`0.996`** | `0.64%` | `141.4M` |
| Lanczos-3 + AR `4×4` clamp | `51.44` (`47.51`) | `52.90 / 53.95` | `0.195` (`0.189` / `0.90`) | `0.876` (`-12%`) | `0.00%` | `141.5M` |
| Lanczos-3 + AR `2×2` 50% | `51.35` (`47.19`) | `52.86 / 54.03` | `0.196` (`0.193` / `0.93`) | `0.937` (`-6%`) | `0.47%` | `141.4M` |
| Lanczos-2 `8×8` | `51.39` (`48.52`) | `52.90 / 54.06` | `0.197` (`0.193` / `0.97`) | `0.807` (`-19%`) | `0.34%` | `135.3M` |

Unclamped Linear-Light `12×12` Lanczos-3 only overshoots on `0.64%` of pixels, saves zero bitrate when clamped, and preserves `+12%` to `+19%` more crisp micro-contrast than clamped Lanczos-3 or Lanczos-2.

### C. `v1.1.1` Temporal Stability Audit (`120f` gameplay) & Live Switch Swapchain Verification

Auditing frame-to-frame temporal error (`tPSNR`), micro-texture preservation (`TexVar`), and live uncompressed Switch swapchain readback (`dkCmdBufCopyImageToBuffer` over live 5 GHz Wi-Fi against a `2560×1440` dark-fog + calibrated `0..255` ramp chart) motivated the two `v1.1.1` refinements:

| Pipeline (`120f`, `gameplay.mkv`) | Static / Moving PSNR | **tPSNR** (Dark / **Static**) | Micro-Tex `TexVar` (Mov) | Dark Bias | Bitrate |
|---|---:|---|---:|---:|---:|
| `v1.0.0` `140M P6` (Static IGN) | `47.47 / 45.57` | `50.57` (`49.81` / `52.23`) | `0.953` (`0.953`) | `+0.025 lv` | `113.7M` |
| `v1.1.0` CBR (60 Hz Animated TPDF) | `50.73 / 48.83` | `48.39` (`49.38` / `49.62`) | `0.985` (`0.984`) | `+0.038 lv` | `177.2M` |
| **`v1.1.1` CBR (Static Spatial IGN)** | `50.48 / 48.64` | **`53.48`** (**`54.50`** / **`54.83`**) | **`0.986`** (**`0.984`**) | `+0.039 lv` | `177.2M` |

- **Live Switch `v1.1.0` Hardware Capture Highlights (Mariko LCD, live 5 GHz Wi-Fi):**
  - **Exact `0.000 px` alignment** (`50.33 dB` at `(0,0)` vs `28.09–28.43 dB` at `±1 px`), **`50.35 dB` RGB8** (`R/G/B 48.72 / 54.15 / 49.83`), **`Oklab ΔE = 0.171` (`p99.9 = 0.83`, sub-JND even at 99.9th percentile!)**, **91.5%** subpixels within `±1 lv` and **99.7%** within `±2 lv`.
  - **Bit-exact black level & gamma:** All 16 calibrated grayscale patches (`0..255`) and 8 pure/dark color patches (`Red/Green/Blue/Cyan/Magenta/Yellow/DarkRed/DarkGrn`) measured within **`0.00` to `+0.06 lv`** of target; the smooth `0..64` dark gradient strip measured **`60.44 dB` PSNR (`max err 1.05 lv`)**.
  - **Caught & fixed in `v1.1.1`:** (1) 60 Hz animated TPDF toggled `12.3%` of subpixels every frame on a dead-still image → fixed via static spatial IGN (`+5.2 dB tPSNR`); (2) `4×4` `uv_ps` disagreed with `12×12` `y_ps` on `387` sharp saturated edge pixels (`0.05%`) → fixed by upgrading `uv_ps` to exact `12×12` Lanczos-3.

---

## 4. Live Nintendo Switch Hardware Verification (`v1.0.0` Baseline vs. Stock `4:2:0`)

To prove the real end-to-end pipeline on actual silicon (not just offline simulation), the exact `2560×1440` reference frame was displayed 1:1 borderless fullscreen on the Windows PC host (`RTX 3080`) and streamed over **live 5 GHz Wi-Fi (`140 Mbps`)** to a **Nintendo Switch (Mariko LCD)**. The Switch's final `1280×720 RGBA8_Unorm` display swapchain was copied directly back to CPU memory via `dkCmdBufCopyImageToBuffer` (zero screenshots/JPEG re-compression) and independently verified with stock `ffmpeg` + raw subpixel analysis:

| Pipeline Stage | RGB PSNR | Luma Y | Chroma C | **SSIM** | **VMAF** | **ΔE2000 avg (p99)** |
|---|---:|---:|---:|---:|---:|---:|
| Stock Artemis Bilinear (`4:2:0`, 100M HEVC) | 36.34 dB | 39.67 dB | 41.51 dB | 0.9743 | 89.41 | 2.359 (9.49) |
| Gamma Lanczos-3 (`4:2:0`, 100M HEVC) | 37.27 dB | 40.96 dB | 42.18 dB | 0.9759 | 91.54 | 1.965 (8.73) |
| Linear-Light L3 + 4-tap CR Chroma (`4:2:0`, 100M HEVC) | 38.17 dB | 44.13 dB | 42.33 dB | 0.9769 | 94.82 | 1.939 (8.33) |
| Lossless `4:2:0` P010 Ceiling *(uncompressed limit)* | 45.76 dB | 55.78 dB | 49.22 dB | 0.9966 | 97.28 | 0.635 (3.96) |
| **REAL LIVE SWITCH `Artemis-444 v1.0.0` HARDWARE** | **48.33 dB** *(+12.0)* | **49.80 dB** | **53.80 dB** *(+12.3)* | **0.9966** | **96.89** | **0.780 (2.45)** |

- **Beats the uncompressed `4:2:0` ceiling over live Wi-Fi:** `48.33 dB` RGB PSNR vs. `45.76 dB` lossless `4:2:0` (`+12.0 dB` = **16× lower MSE** than Stock Artemis) — and `v1.1.0` pushes this another **`+3.22 dB`** overall and **`+6.51 dB`** in deep shadows.
- **Exact `0.000`-pixel alignment** and **`1.77 ms` avg / `1.77 ms` p95** GPU pass, **`0.0 ms`** queue wait, **`0` network drops / `0` skips / `0` underruns**.

### 10× Amplified Error Map: Before (`4:2:0` Gamma L3) vs. Live Switch `Artemis-444`

![10x Error Map Comparison](images/hw_err10x_compare.png)

### 3× Zoomed Crops: 32-bit PC Ground Truth vs. Live Switch Swapchain

![3x Zoomed Hardware Comparison](images/hw_zoom_compare.png)

### Full Uncompressed `1280×720` Capture Straight Off the Switch Swapchain

![Full live 1280x720 lossless framebuffer](images/switch_hw_live.png)

---

## 5. `4:2:0` Fallback Path Benchmark (`1080p` / Non-`4:4:4` Streams)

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

## 6. Post-FX Filter Audit (Deblock, Deband, & RCAS)

Tested on `100 Mbps` & `50 Mbps` 10-bit HEVC streams before migrating to `4:4:4`:

| Configuration | 100M PSNR | 100M VMAF | 100M ΔE2000 | GPU Cost | Decision in Artemis-444 |
|---|---:|---:|---:|---:|---|
| Base (`LinY L3 + 4-tap C + Inline Dither`) | 38.17 | 94.82 | 1.939 | 1 pass | Clean neutral baseline |
| `+ Deblock 30%` *(2nd pass)* | 38.26 | 94.45 | 1.915 | +2nd pass | **Removed** — softens `4:4:4` detail & costs a full GPU pass |
| `+ Deband (2/255)` *(2nd pass)* | 38.17 | 94.80 | 1.938 | +2nd pass | **Removed** — `v1.1.0` hits `CAMBI = 0.032` with inline 60 Hz TPDF dither at 0 extra passes |
| `+ RCAS 15–25%` *(2nd pass)* | 38.00 | 95.87 | 1.961 | +1.0 ms | **Default OFF (`v1.2.0` static-IGN fixed)** — optional crispness (`2.79 ms` total GPU @ `153 MHz`) with zero shimmer |
| `- Inline Dither` | 38.21 | — | 1.936 | 0 ms | **Upgraded to 60 Hz TPDF in `v1.1.0`** — `+0.99 dB` 4-frame calm PSNR, eliminates 8-bit banding |

---

## 7. Thermal, Fan, & Mariko Underclock Telemetry (`1440p60` `4:4:4`)

### Root Cause of Fan Spin-Up
The initial `NvdecDfs` target threshold (`4.0 ms`) pinned Mariko NVDEC at **`979.2 MHz`** 100% of the time, forcing Tegra X1's shared `VDD_CORE` voltage rail to maximum and spinning up the Switch fan within 2–3 minutes.

Retuning `NvdecDfs` in [`HandheldFilter.hpp`](../app/src/streaming/video/deko3d/HandheldFilter.hpp) to target the **`537.6–716.8 MHz` efficiency knee** (`652.8 MHz` start, `537.6 MHz` floor, 1-tick step-up `> 6.5 ms` avg / `> 9.5 ms` spike, step down `< 4.5 ms`, `844.8 MHz` emergency ceiling only if `> 9.5 ms` avg or `> 13 ms` spike) keeps NVDEC cleanly inside **`537–716 MHz`** with **`0` drops**, **`0` decode-ramp hitches**, and dramatically quieter fans.

### Live Mariko Clock Sweep (`sys-clk` on HOS 22.1.0, `1440p60` `4:4:4`)

| CPU (MHz) | GPU (MHz) | MEM (MHz) | NVDEC (MHz) | GPU Render | Result at `140–200 Mbps` |
|---:|---:|---:|---:|---:|---|
| 612 | 153 | 1331 | 748 | ~2.0 ms | Network drops on `140 Mbps+` bursts |
| 714 | 153 | 1331 | 556–652 | ~2.0 ms | Smooth at `40–75 Mbps`, stretches on `125M+` bursts |
| **918** | **153** | **1331** | **556–652** | **~1.8–2.0 ms** | **Rock-solid `60.0 fps`, `0` drops, cool & quiet (Recommended)** |
| 918 | 76 | 1331 | 556 | 6.01 ms | Drops to `30 fps` (and saves ~0 mW — GPU voltage already floors at `153 MHz`) |
| 918 | 153 | 204 | — | — | Starves `1440p60` decode/copy bandwidth (`1331` is lowest valid Mariko handheld MEM clock in upstream `sys-clk`) |

### Network Benchmark (Wired PC → 5 GHz Wi-Fi Switch)

| Metric | Stock HOS / Artemis | Tuned (`bsd_lowlatency` + `wlan_lowlatency` + 80 MHz + MTU 1500) |
|---|---:|---:|
| **LAN Ping RTT** | 5 ms (3–10 ms jitter) | **2 ms** (1–2 ms steady) |
| **Safe Sustained UDP Streaming** | ~35–45 Mbps | **140–200 Mbps** (`0%` drops, `0` skips, `0` underruns) |
| **Switch `bsd:u` UDP RX Buffer** | 42 KB | **512 KB** (graceful `512→256→128 KB` fallback) |
| **HOS `net.isr.defaultqlimit`** | 256 packets | **1024 packets** + packed multi-packet UDP `recv` IPC |
