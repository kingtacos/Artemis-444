# Artemis-444 Complete Technical Changelog

Full catalog of all changes compared to upstream **[Artemis-Switch v1.5.5](https://github.com/antoinebou12/Artemis-Switch/tree/v1.5.5)** (`33e6854781a47e86ae349e0a7646ff00bd924ddd`).

---

## v1.3.0 — Switch HD Rumble Overhaul, Low-Latency `AudrenAudioRenderer` Rewrite, Pacing Backlog Recovery, Unified Touch Pointer & Updated `wlan_lowlatency` IPS

Client-side Switch input, audio, frame-pacing, and Wi-Fi patch release built on top of `v1.2.0`'s `Tri2Y + S-Chroma` wire format (**no host-side Sunshine shader changes required** when upgrading from `v1.2.0`).

### 1. Switch HD Rumble & Borealis Vibration Overhaul
- **Borealis Switch Vibration Patch (`patches/borealis-switch-hd-rumble.patch`, `CMakeLists.txt`):**
  - Added mutex-protected vibration handling, accurate per-controller vibration device counts, atomic handheld-active tracking, and clean zeroing on teardown.
- **Direct Switch HD Rumble UDP Bridge & Rumble Cache (`InputManager.hpp/.cpp`, `InputManagerLegacy.inc`, `Settings.hpp`):**
  - Added non-blocking UDP receiver on port `48099` (`36`-byte `HDRM` packet) inside `fastPollLoop()` to drive Switch `HidVibrationValue` actuators directly with 250 ms arbitration over standard fallback rumble.
  - Added mutex-protected deduplication cache for standard rumble updates and fixed `set_rumble_force()` rounding/clamping (`std::lround` + `std::clamp(..., 0, 100)`).

### 2. Low-Latency `AudrenAudioRenderer` Rewrite (`app/src/streaming/audio/AudrenAudioRenderer.hpp/.cpp`)
- Rewrote Switch `audren` audio playback around an 8-slot wavebuf ring (`kBufferCount = 8`) with wrap-safe 32-bit `m_submitted_frames - played_frames` backlog tracking.
- Added startup/post-underrun pause-and-preroll cushion, a non-blocking backlog cap (drops excess frames cleanly instead of stalling on `audrenWaitFrame()`), and an explicit `stop()` lifecycle.

### 3. Frame-Pacing Backlog Recovery & Live UDP Telemetry (`AVFrameHolder.hpp/.cpp`, `HandheldFilter.hpp`, `streaming_view.cpp`)
- Added a ~0.5 s leaky-bucket sustained-backlog drain (`switchBacklogScore`) to shed a stale frame after prolonged Wi-Fi jitter bursts while preserving the 2-frame cushion for brief spikes.
- Added a 2.5 ms jitter-margin hysteresis phase-lock snap (`switchPhaseSnapStreak`) to re-lock into `q_ms = 0` Late-Latch timing without dropping the current frame if the next frame doesn't arrive in time.
- Extended `PacingCsvLogger` with live UDP streaming to host (`:48099`), added `net_ms,decq_ms,rtt_ms` columns, and ensured `pacingLogger.stop()` runs cleanly on teardown.

### 4. Unified Touch Pointer & Two-Finger Scroll Fix (`InputManager.hpp`, `InputManagerLegacy.inc`, `streaming_view.cpp`, `two_finger_scroll_recognizer.cpp`)
- Unified touch/trackpad pointer, tap, drag, and scroll handling into `TouchPointerState` inside `InputManager`, replacing fragmented legacy gesture callbacks in `streaming_view.cpp`.
- Fixed two-finger scroll midpoint computation in `two_finger_scroll_recognizer.cpp` to compute the true arithmetic average of active finger positions instead of iterative `lerp(..., 0.5f)` from `(0, 0)`.

### 5. Switch OS Networking Patches Split Into Standalone Repo
- Moved the HOS 22.1.0 `bsd_lowlatency` and updated 49-byte `wlan_lowlatency` (`PM_OFF` + preserved BCM4356 `ldpc_cap`) ExeFS IPS patches and 80 MHz `system_settings.ini.example` out of `Artemis-444` into **[kingtacos/switch-lowlatency-net](https://github.com/kingtacos/switch-lowlatency-net)** and updated setup documentation to reference it as an installation step.

---

## v1.2.0 — `Tri2Y + S-Chroma` 4:4:4 Pipeline, Zero-Shimmer RCAS, 100 Hz Handheld Gyro, Joy-Con Anti-Deadzone & Zero-Hitch Frame Pacing

Major visual, input, and frame-pacing release replacing `v1.1.x`'s 6-plane `SqrtRGB Tri4Y/3C` wire format with a cleaner **4-plane `sRGB → BT.709 Tri2Y + S-Chroma` (`Flat U/V = 0.5`)** container that supports both **10-bit HEVC Main10** and **8-bit H.264**, paired with a ground-up Switch controls and frame-pacing overhaul.

> **Breaking Wire-Format Upgrade:** Update **both** `host-sunshine/shaders/` and `Artemis-444.nro` together when upgrading from `v1.1.x` or `v1.0.0`.

### 1. Video Pipeline (`Tri2Y + S-Chroma` & Zero-Shimmer RCAS)
- **Windows Sunshine Host (`host-sunshine/shaders/`):**
  - **`convert_yuv420_planar_y_ps.hlsl`**: Replaced 6-plane `SqrtRGB Tri4Y/3C` with **4-plane `sRGB → BT.709 YCbCr` (`Tri2Y + S-Chroma`)**:
    - Top-Left (`0..1279, 0..719`): 32-bit Linear-Light `12×12` Lanczos-3 sRGB **`Y`** (`0.2126 R + 0.7152 G + 0.0722 B`)
    - Top-Right (`1280..2559, 0..719`): **`S-Chroma(Cb01)`** (`p = 0.65, e = 0.02`, zero folds, zero branch flips, ~2.7× boost in dark/low-saturation chroma)
    - Bottom-Left (`0..1279, 720..1439`): **`S-Chroma(Cr01)`** (`p = 0.65, e = 0.02`)
    - Bottom-Right (`1280..2559, 720..1439`): **`Tri(2 · Y)`** (9-bit effective luma in 8-bit H.264 / 11-bit in 10-bit HEVC) + `32×32` bottom-right `X` auto-detect marker
    - Cuts luma branch flips from `34,323` (`v1.1.1`) down to **`6`** across `553M` pixels (`20 cm` 5-scene `ColorVideoVDP` mean `9.9353 → 9.9769` on HEVC 10-bit and `9.9802` on H.264).
  - **`convert_yuv420_packed_uv_type0_ps.hlsl`**: Outputs exact flat neutral `U/V = 0.5` with **zero texture fetches** on `1:1 2560×1440` streams so NVENC devotes the full CBR budget to the four full-resolution `Y`-plane quadrants.
- **Nintendo Switch Deko3D Shaders & Renderer (`app/src/streaming/video/deko3d/`):**
  - **`texture_fsh.glsl` → `resources/shaders/texture_fsh.dksh`**: Rewrote Mode `10.0` unpacker for `sRGB → BT.709 Tri2Y + S-Chroma` (compatible with both 10-bit `P010` HEVC and 8-bit `NV12` H.264, zero `plane1` reads).
  - **`rcas_fsh.glsl` → `resources/shaders/rcas_fsh.dksh` & `DKVideoRendererLegacy.inc`**: Bit 31 of `postConstants.control[3]` now selects **zero-shimmer static spatial IGN dithering (`gl_FragCoord.xy`)** whenever RCAS runs on `4:4:4`, 10-bit, or deband paths with explicit dithering off, eliminating 60 Hz still-frame shimmer on RCAS.
  - Removed redundant fullscreen `clearColor` commands on active video frames.
- **Bitrate Cap (`BitrateSteps.cpp`):**
  - Raised Switch stream bitrate slider cap to `300 Mbps` for high-bitrate testing (recommended sweet spot remains `175–180 Mbps` on 5 GHz 80 MHz Switch Wi-Fi).

### 2. Switch Handheld Gyro, Accelerometer & Joy-Con Stick Anti-Deadzone
- **Accelerometer Gravity Scale Fix (`InputManager.cpp`, `InputManagerLegacy.inc`):**
  - Multiplied libnx `sixaxis.acceleration` (reported in `g`) by `9.80665f` (`m/s²`), matching `SDL_STANDARD_GRAVITY` and Sunshine's virtual DS4 `ds4_update_motion` (fixes `0.10g → 1.00g` gravity vector).
- **Handheld Official Joy-Con SixAxis & 100 Hz IMU Polling (`InputManager.cpp`, `InputManagerLegacy.inc`, `patches/borealis-handheld-motion-source.patch`):**
  - Fixed attached official handheld Joy-Con SixAxis (`HidNpadStyleTag_NpadHandheld`) being misclassified as console motion and dropped.
  - Added **100 Hz box-averaged 200 Hz IMU polling** inside `fastPollLoop()` (suppressing duplicate 60 Hz Borealis callbacks while active, filtering disconnected/placeholder samples so zero bogus `(0,0,0)` reliable stop packets are emitted).
  - Preferred Right Joy-Con (`handle[3]`) over Left (`handle[2]`) in detached `NpadJoyDual` mode.
- **Joy-Con Stick Radial Anti-Deadzone (`StickDeadzone.hpp`, `Settings.hpp/.cpp`, `settings_tab.hpp/.cpp`, `settings.xml`, `en-US/fr main.json`, `InputManager.cpp`, `InputManagerLegacy.inc`):**
  - Added `applyStickResponse(x, y, deadzone, antiDeadzone)` remapping non-zero stick deflection from `(0, 1]` to `[antiDeadzone, 1]` while preserving exact angle and exact `0` at rest (`< 0.002` snap-to-zero).
  - Defaults to **`14%`** on Switch (`0%` on other platforms) to cancel Horizon OS's built-in ~15% Joy-Con deadzone stacking with PC game deadzones; configurable **`0–45%` per stick** under **Settings → Dead zones**.
  - Fixed `int(f * 100)` save truncation bug using `std::lround`.

### 3. Zero-Hitch Switch Frame Pacing & Toggleable `pacing.csv` Telemetry
- **VSync-Anchored JIT Wait & Carryover-Snap Removal (`AVFrameHolder.cpp`, `DKVideoRendererLegacy.inc`):**
  - Removed the `lateLatch` carryover-snap drop loop that caused periodic frame drops near VSync boundaries.
  - Replaced it with a **VSync-anchored empty-queue JIT wait** capped at `10.5 ms` using real full-frame GPU `p95` headroom (`framePeriodMs - elapsedMs - (gpuMs + 3.0f)`).
  - Made GPU `passTimes` timestamp queries always-on and bracketed across **both** `Tri2Y` and `RCAS` passes so JIT wait math and the Latency HUD reflect true full-frame GPU time (`~2.8 ms` with RCAS, `~1.8 ms` without).
- **Queue Sizing, Render Priority & Retuned NVDEC DFS (`Settings.hpp`, `SwitchStreamProfile.cpp`, `FFmpegVideoDecoder.cpp`, `HandheldFilter.hpp`, `streaming_view.cpp`):**
  - Wired `frames_queue_size` into the Switch video queue with a new Switch default of **`2`** (smooths minor Wi-Fi/decode burst jitter without piling up frames).
  - Elevated the Core 0 render thread to priority **`0x28`** (above `AudioRecv`) during active streams and cleanly restored `0x3B` on teardown.
  - Retuned `NvdecDfs` to floor at **`537.6 MHz`** (`652.8 MHz` start, `716.8 MHz` cool cap, `844.8 MHz` emergency ceiling on `> 9.5 ms` avg or `> 13 ms` spike) with **1-tick step-up** (`> 6.5 ms` avg or `> 9.5 ms` spike) to eliminate mid-stream clock-ramp hitches.
- **Toggleable `pacing.csv` Metrics (`ingame_overlay_view.hpp/.cpp`, `options_tab.xml`, `Settings.hpp/.cpp`):**
  - Added **Options → `Pacing metrics log (pacing.csv)`** toggle (default **`OFF`**) writing per-second `dt`, decode, GPU, queue, drop, hitch, and skip telemetry only when explicitly enabled.

---

## v1.1.1 — Live Switch Hardware Validation Fixes (`+5.2 dB` Temporal Stability & Exact `12×12` `uv_ps`)

Targeted follow-up from live uncompressed Switch swapchain readback (`dkCmdBufCopyImageToBuffer`) and 120-frame temporal stability auditing:

- **Zero-Shimmer Static Spatial IGN Dither (`texture_fsh.glsl`, `DKVideoRendererLegacy.inc`):**
  - Switched Mode `10.0` inline 10-bit → 8-bit dither from 60 Hz frame-animated TPDF back to static zero-mean spatial IGN (`offset[3] = 1.0f / 255.0f`), raising static gameplay `tPSNR` by **`+5.21 dB`** (`49.62 → 54.83 dB`), dark `tPSNR` by **`+5.12 dB`** (`49.38 → 54.50 dB`), eliminating `12.3%`/frame subpixel toggling on dead-still scenes, and removing per-frame `pushConstants` + shader cache invalidations in `bindCurrentTarget()`.
- **Exact `12×12` Linear-Light Lanczos-3 in `uv_ps` (`convert_yuv420_packed_uv_type0_ps.hlsl`):**
  - Upgraded `uv_ps` from `4×4` main-lobe Lanczos-3 to the exact same `12×12` Linear-Light Lanczos-3 kernel as `y_ps` (at `1280×720`, 1/4 the pixel count of `y_ps`), eliminating sharp saturated color-edge `Tri3C` branch disagreements caught by live Switch swapchain capture.

---

## v1.1.0 — 6-Plane Folded `SqrtRGB → BT.709 YCbCr` Pipeline & 60 Hz TPDF Dither

Replaces the `v1.0.0` `RGB-in-Y` quadrant layout with a **6-Plane Sparse-Dead-Zone Polyphase Folded `SqrtRGB(0.01) → BT.709 YCbCr` (`Tri4Y / Tri3C`)** pipeline, yielding **`+3.22 dB`** RGB8 PSNR, **`+5.17 dB`** in shadows, **`+6.51 dB`** in deep shadows, **`-51%`** Shadow Oklab ΔE (`0.482 → 0.236`), **`-57%`** `p99.9` Oklab ΔE (`3.22 → 1.40`), **`VMAF 99.20`**, and **`CAMBI 0.032`** on real 120-frame `60 fps` gameplay footage.

### Windows Sunshine Host (`host-sunshine/`)
- **`shaders/convert_yuv420_planar_y_ps.hlsl`**:
  - Upgraded from `v1.0.0` `G/R/B/Black` quadrants to **6-Plane Folded `Tri4Y / Tri3C`**:
    - Top-Left (`0..1279, 0..719`): **`SqrtRGB(0.01)` BT.709 `Y`** (`0.2126 R + 0.7152 G + 0.0722 B`)
    - Top-Right (`1280..2559, 0..719`): **`Tri(3 · Cb01)`** (`Cb01 = (B - Y) / 1.8556 + 0.5`)
    - Bottom-Left (`0..1279, 720..1439`): **`Tri(3 · Cr01)`** (`Cr01 = (R - Y) / 1.5748 + 0.5`)
    - Bottom-Right (`1280..2559, 720..1439`): **`Tri(4 · Y)`** + `32×32` bottom-right auto-detect `X` marker
  - Restored **exact IEC 61966-2-1 piecewise `sRGB ↔ Linear-Light`** transfer before and after `12×12` Linear-Light Lanczos-3 (eliminates deep-shadow `< 0.05` cubic polynomial error).
  - Added **`SqrtRGB(0.01)` shadow warp** (`(sqrt(c + 0.01) - 0.1) / (sqrt(1.01) - 0.1)`) prior to `BT.709 YCbCr`, giving up to **22×** dark luma precision and **16.5×** dark chroma precision with zero gamut clipping.
  - Added **exact `P010` nearest-integer `round()`** (`if (range_y.x < 0.5) y = round(y);`) to eliminate DX11 `R16_UNORM >> 6` floor truncation bias (`3.6×` lower dark truncation bias).
- **`shaders/convert_yuv420_packed_uv_type0_ps.hlsl`**:
  - Packs **motion-aligned `640×360` polyphase Sparse-DZ branch hints** for `Cb` (`U`) and `Cr` (`V`) directly beneath the four `Y` quadrants so HEVC `MV/2` motion compensation matches 1:1.
  - Exact flat neutral `0.5` everywhere inside `[0.38, 0.62]` (`>99%` of game pixels → ~0 extra chroma bitrate).
  - Upgraded from `2×2` box to **`4×4` Linear-Light Lanczos-3 main-lobe downsampling** + exact piecewise sRGB + `SqrtRGB(0.01) → BT.709` + exact `P010` `round()`.
  - Fixed `P010` `range_uv` scaling using native `color_vec_u.z` / `color_vec_v.x` half-spans so full-range and limited-range 8-bit/10-bit code spaces map identically.
- **`sunshine.conf.example`**:
  - Updated to validated `v1.1.0` NVENC profile: `nvenc_preset = 7`, `nvenc_twopass = full_res`, `nvenc_spatial_aq = disabled`, `fec_percentage = 5`, `nvenc_vbv_increase = 150`.

### Nintendo Switch Deko3D Video Pipeline (`app/src/streaming/video/deko3d/`)
- **`texture_fsh.glsl` → `resources/shaders/texture_fsh.dksh`**:
  - Rewrote **Mode `10.0`** to unpack all 6 planes (`Y`, `Tri(3·Cb)`, `Tri(3·Cr)`, `Tri(4·Y)`, and polyphase `plane1` `Cb/Cr` hints) using pure-float `textureLod(plane1, ...)` and 100% branchless `triInv4`, `sparseHint3ToEst`, and `triInv3Pure` (eliminating Tegra X1 `XMAD`/divergent-branch codegen issues).
  - Inverts `BT.709 YCbCr` → `SqrtRGB(0.01)⁻¹` (`clamp((rgbW * 0.90498756 + 0.1)^2 - 0.01, 0.0, 1.0)`) with seamless fallback inside the `32×32` bottom-right auto-detect marker.
  - Upgraded inline 10-bit → 8-bit dither in Mode `10.0` from static IGN to **60 Hz frame-animated zero-mean TPDF (`r1 - r2`)** (`+0.21 dB` single-frame RGB8, `+0.26 dB` Deep Shadows, `+0.99 dB` 4-frame eye-integrated calm PSNR).
- **`DKVideoRenderer.hpp`, `DKVideoRendererLegacy.inc`**:
  - Added per-frame animated dither counter (`m_tiled444_dither_frame`, `offset[3] = 1.0f + (frame & 63)`) updated in `bindCurrentTarget()` when `directDraw && m_tiled444_direct_dither`.
  - Added explicit `DkInvalidateFlags_Shader` barrier and `alpha = 1.0` clear in `drawDecodePass` to ensure clean `plane1` visibility across frames.

---

## v1.0.0 — Initial `Artemis-444` Release

### 1. True 10-bit `4:4:4` Linear-Light RGB Pipeline

#### Windows Sunshine Host (`host-sunshine/`)
- **`shaders/convert_yuv420_planar_y_ps.hlsl`**:
  - Activates strictly on exact `1:1` `2560×1440` SDR 10-bit streams (`srcW == 2560 && srcH == 1440 && |ddx - 1| < 0.01 && |ddy - 1| < 0.01`); all other resolutions/clients fall through to stock Sunshine behavior.
  - Performs **32-bit float Linear-Light 12×12 Lanczos-3 `2:1` downsampling** (`2560×1440 → 1280×720`) per RGB channel and tiles the result into the 10-bit `Y` luma plane (`G` TL, `R` TR, `B` BL, `0` BR).
- **`shaders/convert_yuv420_packed_uv_type0_ps.hlsl`**:
  - Emits flat neutral `Cb/Cr` (`0.5, 0.5`) on `1:1 2560×1440` streams.
- **`toggle_444.ps1`**: One-command Windows installer/uninstaller with automatic `.stock.bak` backups and `SunshineService` restart.

#### Nintendo Switch Deko3D Video Pipeline (`app/src/streaming/video/deko3d/`)
- **`texture_fsh.glsl` → `resources/shaders/texture_fsh.dksh`**:
  - **Mode `10.0` (Single-Pass True 10-bit `4:4:4` Unpacker):** Direct `texelFetch` straight to `RGBA8` swapchain (`~1.8 ms` @ `153 MHz` GPU).
  - **Fallback Mode (`1080p` / non-`4:4:4` streams):** 2-pass separable `R16F` **Linear-Light Lanczos-3** luma downscaler with zero-SFU Chilliant cubic `sRGB ↔ Linear` polynomial (avoiding `11.2 ms` Tegra X1 `pow()` stalls) + **4-tap Catmull-Rom Type-0 Left chroma** resampling.
  - Corrected BT.709 / P010 10-bit color range & chroma siting, plus HDR `PQ` (`AVCOL_TRC_SMPTE2084`) auto-tone-mapping fallback.
- **`DKVideoRenderer.cpp`, `DKVideoRenderer.hpp`, `DKVideoRendererLegacy.inc`**:
  - Added 10-bit `P010` (`DkImageFormat_R16_Unorm` + `DkImageFormat_RG16_Unorm`) and `RGB10A2` surface support.
  - 4-slot descriptor ring to eliminate rendering corruption when toggling post-processing off, direct-to-swapchain rendering, and removed redundant CPU/GPU fences & L2 flushes.
  - GPU pass timestamp instrumentation (`handheld::Timing`) without per-frame CPU stalls.
  - Fixed NVDEC / `nvMap` teardown order on exit to eliminate the Switch orange-screen crash when closing a stream.

### 2. Sub-Frame Latency & Input Responsiveness

- **Zero-Wait Video Queue (`AVFrameHolder.cpp`, `AVFrameHolder.hpp`)**:
  - Eliminated unnecessary frame buffering delay while tracking underflow, overflow, and pacing stats accurately.
- **Borealis Double-Buffered Swapchain (`patches/borealis-double-buffer.patch`)**:
  - Cuts display presentation queue from triple-buffering to double-buffering (saving up to 1 full `16.67 ms` frame).
- **JIT Late-Latch VBlank Phase-Lock (`AVFrameHolder.cpp`, `DKVideoRendererLegacy.inc`)**:
  - Aligns presentation wakeup just-in-time before Switch VBlank with **2 ms Schmitt-trigger hysteresis** to prevent jittery phase snapping at boundary timings.
- **500 Hz Priority Controller Input Thread (`InputManager.cpp`, `InputManager.hpp`, `InputManagerLegacy.inc`)**:
  - Dedicated high-priority Switch HID polling thread sending controller packets at `500 Hz` (`2 ms` intervals) independently of the 60 Hz UI draw loop, with clean teardown on stream exit.
- **Audio & Stats Fixes (`AudrenAudioRenderer.cpp`, `FFmpegVideoDecoder.cpp`)**:
  - Fixed off-by-one `rendered_fps` calculation over the 250 ms stats window (`56 → 60 fps`).
  - Enabled HEVC/AVC **Reference Frame Invalidation (RFI)** and 1-slice decode on Switch (`MoonlightSessionLegacy.inc`, `FFmpegVideoDecoder.cpp`).
  - Fixed upstream `VideoDecoderThread` self-deadlock on decode errors (clean flush + `DR_NEED_IDR`).

### 3. High-Bitrate Switch Networking (`140–200 Mbps` Wi-Fi)

- **Bitrate Cap & Decoder Buffer (`BitrateSteps.cpp`, `FFmpegVideoDecoder.cpp`)**:
  - Raised Switch bitrate cap to **`200 Mbps`** (added `80–200 Mbps` presets) and bumped compressed frame decode buffer to **4 MB** for high-bitrate 10-bit 1440p IDR frames.
- **Switch `bsd:u` Socket Pool (`patches/borealis-bsd-session-pool.patch`)**:
  - Raised UDP RX/TX buffers from `42 KB` → **`512 KB` / `64 KB`** with graceful step-down (`512→256→128 KB`).
- **Packed-Batch UDP Recv & Worker Priorities (`patches/moonlight-common-c-switch-batch-recv.patch`)**:
  - Uses packed multi-packet UDP receive IPC when the HOS 22.1.0 `bsdsockets` IPS v2 patch is present (clean automatic fallback to standard `recv` if absent).
  - Tunes Switch thread affinities & priorities (`VideoDec` & `VideoRecv` at `0x28` on dedicated cores, never starving HOS system threads).
- **Optional HOS 22.1.0 ExeFS IPS Patches (`switch-extras/atmosphere/exefs_patches/`)**:
  - `bsd_lowlatency/82E8F5E56B40BA17D4373EAEA0A85303126661A2.ips` (`SHA-256: 73e51a05...`): Raises FreeBSD `net.isr.defaultqlimit` from `256 → 1024` + adds packed-batch UDP `recv` IPC handler.
  - `wlan_lowlatency/CB93DC8123432C1C14269C6817B2F29CE4008525.ips` (`SHA-256: 3e25dcc2...`): Forces `WLC_SET_PM = 0` while awake to eliminate Wi-Fi beacon sleep jitter spikes.

### 4. Thermal-Aware NVDEC DFS & Clean UI

- **Closed-Loop Thermal NVDEC DFS (`HandheldFilter.hpp`)**:
  - Replaces static `979.2 MHz` NVDEC max-clock pinning with adaptive scaling targeted to the **`384–716.8 MHz` efficiency knee** (step up `> 8.0 ms`, step down `< 6.0 ms`, emergency `844.8 MHz` only if `> 10.5 ms`), keeping Tegra X1 off the high-voltage fan cliff.
  - Removed periodic SD card polling so the microSD controller stays idle during gameplay.
- **Clean Overlay UI & Persistent Settings (`ingame_overlay_view.cpp`, `options_tab.xml`, `Settings.hpp`, `Settings.cpp`, `main.cpp`)**:
  - Streamlined handheld toggles to 4 clean controls: `True 4:4:4 RGB / Lanczos-3`, `10-bit HEVC Main10 (next stream)`, `NVDEC adaptive clock (DFS)`, and `Latency HUD`.
  - Clean first-run Switch defaults (`1440p`, `100 Mbps`, `RCAS OFF`, `10-bit HEVC ON`).
  - Uses `/switch/Artemis-444/` config & pairing directory (with automatic seamless fallback to `/switch/Artemis-Lanczos/` if upgrading from an earlier build).
