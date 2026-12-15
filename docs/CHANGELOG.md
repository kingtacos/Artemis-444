# Artemis-444 Complete Technical Changelog

Full catalog of all changes compared to upstream **[Artemis-Switch v1.5.5](https://github.com/antoinebou12/Artemis-Switch/tree/v1.5.5)** (`33e6854781a47e86ae349e0a7646ff00bd924ddd`).

---

## 1. True 10-bit `4:4:4` Linear-Light RGB Pipeline

### Windows Sunshine Host (`host-sunshine/`)
- **`shaders/convert_yuv420_planar_y_ps.hlsl`**:
  - Activates strictly on exact `1:1` `2560×1440` SDR 10-bit streams (`srcW == 2560 && srcH == 1440 && |ddx - 1| < 0.01 && |ddy - 1| < 0.01`); all other resolutions/clients fall through to stock Sunshine behavior.
  - Performs **32-bit float Linear-Light 12×12 Lanczos-3 `2:1` downsampling** (`2560×1440 → 1280×720`) per RGB channel and tiles the result into the 10-bit `Y` luma plane:
    - Top-Left (`0..1279, 0..719`): **Green**
    - Top-Right (`1280..2559, 0..719`): **Red**
    - Bottom-Left (`0..1279, 720..1439`): **Blue**
    - Bottom-Right (`1280..2559, 720..1439`): **Black (`0`)**
- **`shaders/convert_yuv420_packed_uv_type0_ps.hlsl`**:
  - Emits perfectly flat neutral `Cb/Cr` (`0.5, 0.5`) on `1:1 2560×1440` streams so HEVC spends zero bitrate coding unused `4:2:0` chroma.
- **`toggle_444.ps1`**: One-command Windows installer/uninstaller with automatic `.stock.bak` backups and `SunshineService` restart.
- **`sunshine.conf.example`**: Tuned NVENC configuration (`nvenc_preset = 6`, `nvenc_twopass = full_res`, `nvenc_spatial_aq = enabled`, `fec_percentage = 10`, `nvenc_vbv_increase = 30`).

### Nintendo Switch Deko3D Video Pipeline (`app/src/streaming/video/deko3d/`)
- **`texture_fsh.glsl` → `resources/shaders/texture_fsh.dksh`**:
  - **Mode `10.0` (Single-Pass True 10-bit `4:4:4` RGB Unpacker):** Direct `texelFetch` from the `G/R/B` quadrants of the 10-bit P010 `Y` plane straight to `RGBA8` swapchain with inline Interleaved Gradient Noise (IGN) dithering (`~1.8 ms` @ `153 MHz` GPU).
  - **Fallback Mode (`1080p` / non-`4:4:4` streams):** 2-pass separable `R16F` **Linear-Light Lanczos-3** luma downscaler with zero-SFU Chilliant cubic `sRGB ↔ Linear` polynomial (avoiding `11.2 ms` Tegra X1 `pow()` stalls) + **4-tap Catmull-Rom Type-0 Left chroma** resampling.
  - Corrected BT.709 / P010 10-bit color range & chroma siting, plus HDR `PQ` (`AVCOL_TRC_SMPTE2084`) auto-tone-mapping fallback.
- **`DKVideoRenderer.cpp`, `DKVideoRenderer.hpp`, `DKVideoRendererLegacy.inc`**:
  - Added 10-bit `P010` (`DkImageFormat_R16_Unorm` + `DkImageFormat_RG16_Unorm`) and `RGB10A2` surface support.
  - 4-slot descriptor ring to eliminate rendering corruption when toggling post-processing off, direct-to-swapchain rendering, and removed redundant CPU/GPU fences & L2 flushes.
  - GPU pass timestamp instrumentation (`handheld::Timing`) without per-frame CPU stalls.
  - Fixed NVDEC / `nvMap` teardown order on exit to eliminate the Switch orange-screen crash when closing a stream.

---

## 2. Sub-Frame Latency & Input Responsiveness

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

---

## 3. High-Bitrate Switch Networking (`140 Mbps` Wi-Fi)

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

---

## 4. Thermal-Aware NVDEC DFS & Clean UI

- **Closed-Loop Thermal NVDEC DFS (`HandheldFilter.hpp`)**:
  - Replaces static `979.2 MHz` NVDEC max-clock pinning with adaptive scaling targeted to the **`384–716.8 MHz` efficiency knee** (step up `> 8.0 ms`, step down `< 6.0 ms`, emergency `844.8 MHz` only if `> 10.5 ms`), keeping Tegra X1 off the high-voltage fan cliff.
  - Removed periodic SD card polling so the microSD controller stays idle during gameplay.
- **Clean Overlay UI & Persistent Settings (`ingame_overlay_view.cpp`, `options_tab.xml`, `Settings.hpp`, `Settings.cpp`, `main.cpp`)**:
  - Streamlined handheld toggles to 4 clean controls: `True 4:4:4 RGB / Lanczos-3`, `10-bit HEVC Main10 (next stream)`, `NVDEC adaptive clock (DFS)`, and `Latency HUD`.
  - Clean first-run Switch defaults (`1440p`, `100 Mbps`, `RCAS OFF`, `10-bit HEVC ON`).
  - Uses `/switch/Artemis-444/` config & pairing directory (with automatic seamless fallback to `/switch/Artemis-Lanczos/` if upgrading from an earlier build).
