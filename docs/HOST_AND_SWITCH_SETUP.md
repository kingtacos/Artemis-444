# Host & Nintendo Switch Setup Guide

Step-by-step instructions to reproduce the full **Artemis-444 `v1.2.0`** pipeline (`2560×1440 → 1280×720 @ 60 fps`, True `4:4:4` 4-Plane `sRGB → BT.709 Tri2Y + S-Chroma`, `175–180 Mbps` zero-hitch Wi-Fi, 100 Hz handheld gyro, Joy-Con anti-deadzone, and whisper-quiet fans).

---

## 1. Windows PC Host (Sunshine)

### Requirements
- Windows 10/11 PC with **Sunshine** installed (wired Ethernet strongly recommended)
- NVIDIA RTX GPU (tested on RTX 3080; any NVENC HEVC 10-bit or H.264 GPU works)
- A physical or virtual display (e.g. `Virtual Display Driver` / `ZakoHDR`) capable of **`2560×1440 @ 60 Hz`** with **Windows HDR turned OFF** for SDR `4:4:4`.

### Step A: Install the True `4:4:4` (`Tri2Y + S-Chroma`) Shaders
> [!WARNING]
> **Upgrading from `v1.1.x` or `v1.0.0`?** You **must** install both the new `v1.2.0` host shaders and the new `v1.2.0` Switch `Artemis-444.nro` together — `v1.2.0` switches from 6-plane `SqrtRGB Tri4Y/3C` to 4-plane `sRGB → BT.709 Tri2Y + S-Chroma` (`Flat U/V = 0.5`).

1. Open an **Administrator PowerShell** window inside [`host-sunshine/`](../host-sunshine/).
2. Run:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode on
   ```
   - Automatically backs up stock `convert_yuv420_planar_y_ps.hlsl` and `convert_yuv420_packed_uv_type0_ps.hlsl` as `.stock.bak` and restarts `SunshineService`.
   - **Safe for multi-client households:** The shaders only activate when Sunshine encodes an exact `1:1` `2560×1440` stream. Any `1080p`, `4K`, or scaled client transparently receives normal stock Sunshine output.
   - To uninstall and restore stock shaders at any time:
     ```powershell
     powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode off
     ```

### Step B: Tune NVENC in `sunshine.conf`
Merge [`host-sunshine/sunshine.conf.example`](../host-sunshine/sunshine.conf.example) into `C:\Program Files\Sunshine\config\sunshine.conf` and restart `SunshineService`:

```ini
nvenc_preset = 7
nvenc_twopass = full_res
nvenc_spatial_aq = disabled
fec_percentage = 5
nvenc_vbv_increase = 150
```

- **Why `nvenc_spatial_aq = disabled`?** Spatial AQ pulls bits away from high-variance blocks, which degrades folded `Tri2Y` triangle-wave planes. Disabling SAQ improves both overall and dark-scene quality.
- **Tip:** Disable in-game **Film Grain**, **Chromatic Aberration**, and **Motion Blur** — artificial film grain burns encoder bitrate without adding real detail.

---

## 2. Nintendo Switch Client Setup

### Step A: Install `Artemis-444.nro`
1. Copy `Artemis-444.nro` to `/switch/Artemis-444/Artemis-444.nro` on your SD card.
   - Completely isolated from stock `/switch/Artemis-Switch/` (does not overwrite stock settings or pairing keys).
   - If upgrading from an earlier `Artemis-Lanczos` build, it automatically reads your existing `/switch/Artemis-Lanczos/settings.json` so you do not need to re-pair.
2. Launch in **full-memory title mode** (hold `R` while launching a title) or via a **Home Screen forwarder**.
   - **Important (Forwarder Core Count):** Build your Home Screen forwarder with **3 cores (default)** — do **not** enable 4-core unlock! Keeping Core 3 free allows HOS `bsdsockets` and the Wi-Fi driver to service `140–200 Mbps` UDP bursts without contention.

### Step B: Configure In-App Stream & Control Settings
In Artemis-444 → **Settings**:
- **Resolution:** `2560×1440`
- **FPS:** `60`
- **Video Codec:** `HEVC (H.265)` *(recommended; 8-bit `H.264` is also supported by `v1.2.0` `Tri2Y + S-Chroma`)*
- **Bitrate:** **`175–180 Mbps`** recommended sweet spot with the HOS Wi-Fi/BSD patches below (`100–140 Mbps` works great out of the box; slider allows up to `300 Mbps` for testing)
- **Frames Queue Size:** **`2`** *(Switch default in `v1.2.0` for zero-hitch frame pacing)*
- **Force Full Range Video:** `ON`
- **Low Latency Pacing:** `ON`
- **RCAS Sharpening:** `OFF` (neutral reference, `~1.8 ms` GPU) or **`20–25%`** (optional crispness — now zero-shimmer with static spatial IGN in `v1.2.0`, `~2.8 ms` total GPU @ `153 MHz`)
- **Dithering:** `OFF` (Pass 1 and RCAS automatically apply zero-shimmer static spatial IGN dithering on `4:4:4` and 10-bit streams)
- **Dead zones → Anti-Deadzone (Left / Right):** **`14%`** default on Switch (cancels Horizon OS ~15% Joy-Con deadzone stacking with PC game deadzones; tune `0–45%` per stick)
- **Gyro / Motion:** Attached official handheld Joy-Con SixAxis now works natively at **100 Hz** with corrected `9.80665 m/s²` gravity scaling (enable **Use Motion Sensors** / DS4 emulation in Sunshine to use gyro in Steam Input / games).

In the **In-Game Overlay → Options → Artemis Settings**:
- **True 4:4:4 RGB / Lanczos-3:** `ON`
- **10-bit HEVC Main10 (next stream):** `ON` *(turn `OFF` to use 8-bit H.264)*
- **NVDEC adaptive clock (DFS):** `ON`
- **Latency HUD:** `OFF` (turn on briefly to confirm `4:4:4 RGB 10b   60 fps` and full GPU pass `~1.8–2.8 ms`)
- **Pacing metrics log (`pacing.csv`):** `OFF` (turn `ON` temporarily to log per-second `dt`, decode, GPU, drop, hitch, and skip stats to `/switch/Artemis-444/pacing.csv`)

---

## 3. Switch OS Wi-Fi & `bsdsockets` Tuning (For `140–200 Mbps` Zero-Drop Wi-Fi)

### A. Set MTU = 1500
In Switch **System Settings → Internet → Internet Settings → [Your 5 GHz Wi-Fi] → Change Settings → MTU**, change from `1400` to **`1500`**.

### B. Unlock 80 MHz 802.11ac PHY (Atmosphère)
Merge [`switch-extras/atmosphere/config/system_settings.ini.example`](../switch-extras/atmosphere/config/system_settings.ini.example) into `/atmosphere/config/system_settings.ini`:
```ini
[wlan_config]
force_enable_80mhz_support = u8!0x1
```

### C. Optional HOS 22.1.0 ExeFS IPS Patches (`switch-extras/atmosphere/exefs_patches/`)
> **Warning:** ExeFS IPS patches are **strictly tied to the exact HOS firmware Build ID** (here, **HOS 22.1.0**). Atmosphère ignores IPS files whose Build ID does not match your firmware, so they are safe to remove or leave if you update HOS, and will only activate on matching `bsdsockets`/`wlan` Build IDs.

Copy the folders under `switch-extras/atmosphere/exefs_patches/` to `/atmosphere/exefs_patches/` on your SD card and reboot:
1. **`bsd_lowlatency/82E8F5E56B40BA17D4373EAEA0A85303126661A2.ips`** (`SHA-256: 73e51a05e55c08efc959c34fdf045f5fa056ed9e26c34bb66db00ff92b045759`)
   - Raises FreeBSD `net.isr.defaultqlimit` from `256 → 1024` (prevents UDP drop storms above ~35–40 Mbps).
   - Adds a packed-batch UDP `recv` IPC fast path automatically detected by Artemis-444.
2. **`wlan_lowlatency/CB93DC8123432C1C14269C6817B2F29CE4008525.ips`** (`SHA-256: 3e25dcc26d8472dbdbeb490c008eba87a8f716308c3604d6cca7d64fb5e4b9f8`)
   - Forces `WLC_SET_PM = 0` while awake, eliminating 10–100 ms Wi-Fi power-save beacon jitter spikes.

To revert, simply delete those two folders under `/atmosphere/exefs_patches/` and reboot.

---

## 4. Quiet-Fan Mariko `sys-clk` Profile

Merge [`switch-extras/config/sys-clk/config.ini.example`](../switch-extras/config/sys-clk/config.ini.example) into `/config/sys-clk/config.ini` using your forwarder's 16-digit Title ID:

```ini
[<YOUR_FORWARDER_TITLE_ID>]
handheld_cpu=918
handheld_gpu=153
handheld_mem=1331
handheld_charging_cpu=1020
handheld_charging_gpu=153
handheld_charging_mem=1331
docked_cpu=1020
docked_gpu=307
docked_mem=1331
```

Why these exact clocks?
- **`918 MHz` CPU:** Lowest tested Mariko CPU step that handles `140–200 Mbps` bursts with `0` drops.
- **`153 MHz` GPU:** Single-pass 4-plane `Tri2Y + S-Chroma` unpacker completes in `~1.8 ms` (`~2.8 ms` with RCAS enabled; GPU voltage already floors at `153 MHz`, while `76 MHz` misses 60 fps).
- **`1331 MHz` MEM:** Lowest valid Mariko handheld DRAM clock above `204 MHz` in upstream `sys-clk`.
- **NVDEC:** Automatically scaled in-app by `NvdecDfs` (`537.6–716.8 MHz` knee, `652.8 MHz` start, 1-tick step-up), keeping the Switch fan near-silent with zero decode-ramp stutters.

---

## 5. Building from Source

Requires a `devkitPro` (`devkitA64` + `uam`) Linux/Docker/WSL2 environment (matching upstream `.github/workflows/docker-image.yml`):

```bash
git clone --recursive https://github.com/kingtacos/Artemis-444.git
cd Artemis-444

# If you modify Deko3D fragment shaders, recompile them first:
uam -s frag app/src/streaming/video/deko3d/texture_fsh.glsl -o resources/shaders/texture_fsh.dksh
uam -s frag app/src/streaming/video/deko3d/rcas_fsh.glsl -o resources/shaders/rcas_fsh.dksh

cmake -B build/switch -DPLATFORM_SWITCH=ON -DUSE_DEKO3D=ON \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake"
cmake --build build/switch --target Moonlight.nro -j"$(nproc)"
```

Deploy safely over Switch FTP with SHA-256 verification:
```bash
python3 scripts/deploy_switch.py --host <SWITCH_IP> --install build/switch/Moonlight.nro
```
