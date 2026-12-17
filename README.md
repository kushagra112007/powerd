# powerd

A lightweight, zero-dependency Linux power management daemon written in pure POSIX C. Designed to enforce hard silicon power ceilings across both modern `systemd` distributions and minimal Puppy Linux / BusyBox systems without Python, D-Bus, or runtime library bloat (`<1 MB` RSS).

## Features (v1.5.0)

- **Portable Static `musl` x86-64 Binary:** Compiled with `musl-gcc -O2 -static -march=x86-64 -mtune=generic` so there are zero shared-library dependencies and zero AVX-512 `SIGILL` crashes on non-AVX-512 CPUs (such as Raptor Lake H-series chips).
- **6-Mode Power Scaling (`auto` + 5 Manual Profiles):**
  - `ultra-low-power` (`4T` / `8W` Intel, `5W` AMD)
  - `low-power` (`6T` / `12W` Intel, `7W` AMD)
  - `balanced` (All threads / `20W` Intel, `15W` AMD)
  - `performance` (All threads / `50W` Intel, `54W` AMD — recommended over USB-C PD charging on higher-wattage laptops)
  - `ultra-performance` (All threads unlocked / `115W` PL1, `135W` PL2 Intel; `100W` STAPM/fast/slow via `ryzenadj` on AMD)
- **Intel Hybrid E-Core Priority Parking (`topology/core_type`):** On hybrid Intel CPUs, `powerd` scans `/sys/devices/system/cpu/cpuX/topology/core_type` for `"Atom"` and keeps E-cores online first in `ultra-low-power` and `low-power` modes while parking P-cores to cut package draw.
- **Dual Intel RAPL + MMIO Enforcement (`intel-rapl:0` & `intel-rapl-mmio:0`):**
  - Continuously re-applies PL1/PL2 power limits every **`2s`** (on a **`500ms`** daemon tick) across both MSR and MMIO RAPL domains so OEM firmware (`asusd` / DPTF) cannot override active watt caps.
  - Samples live Intel package wattage directly from `/sys/class/powercap/intel-rapl:0/energy_uj` deltas (`>= 0.4s` window).
- **AMD Ryzen Control (`amdgpu` / `zenpower` + `ryzenadj`):**
  - Auto-detects `amdgpu` or `zenpower` hwmon `power1_average` / `power1_input` for live wattage telemetry.
  - Applies STAPM, fast, and slow limits via `ryzenadj` when installed—with zero hard external dependencies.
- **Autonomous AC / Battery Switching:** When set to `auto`, `powerd` polls `/sys/class/power_supply/*/online` (`type == "Mains"`) and switches seamlessly between `balanced` (AC) and `low-power` (Battery), while honoring explicit manual overrides in `/run/powerd/mode`.
- **Self-Extracting `.run` Installer, Polkit & 6-Mode GNOME Extension:**
  - Single offline-capable `.run` bundle that auto-elevates via `pkexec` (GUI prompt) or `sudo`.
  - Installs `/etc/polkit-1/rules.d/49-powerd.rules` supporting both **`wheel`** (Arch/CachyOS/Fedora) and **`sudo`** (Ubuntu/Debian) groups for passwordless `powerctl` execution, and restarts `polkit`.
  - Automatically installs and enables the 6-mode GNOME Shell extension (`gnome-extension/powerd-toggle@local/`) when `gnome-shell` is detected.

---

## Verified Hardware Benchmarks

Measured under sustained multi-threaded OpenSSL `rsa2048` workloads comparing Stock defaults against `powerd`.

### 1. Intel Core 5 205H — ASUS TUF F16 (`FX607VJR`) *(RTX 3050, No iGPU)*

| Mode | Active Threads | CPU Draw | Battery Draw | RSA-2048 Sign | Efficiency (`s/s/W`) |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **STOCK (NO POWERD)** | 12T | ~15–16 W* | 24.14 W | 3,689.9 s/s | ~238 s/s/W* |
| **`ultra-low-power`** | 4T | 11.72 W | 19.96 W (-17.3%) | 2,821.5 s/s | 240.7 s/s/W |
| **`low-power`** | 6T | 13.69 W | 20.65 W (-14.5%) | 3,430.5 s/s | 250.6 s/s/W |
| **`balanced` (`powerd`)** | 12T | 25.04 W | 29.09 W | **7,931.8 s/s (2.15× stock)** | **316.8 s/s/W (+33%)** |
| **`performance` (`powerd`)** | 12T | 38.02 W | 38.90 W | **10,638.0 s/s (2.88× stock)** | 279.8 s/s/W |

*(Note: Because the `FX607VJR` has no enabled iGPU, the discrete RTX 3050 adds ~6–8 W baseline idle draw to total battery wattage. `*` = `energy_uj` is `0400` root-only on stock Ubuntu/Debian kernels when `powerd` is stopped.)*

### 2. Cross-Platform Power & Performance-Per-Watt Scaling

| Platform & Silicon | Profile | Sustained Power | RSA-2048 Sign Speed | Efficiency (Sign/s per Watt) | Power Delta vs. Stock |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Intel Core i5-13420H**<br>*(8C / 12T: 4P+4E, H-Series)*<br>BookwormPup64 (`intel_pstate`) | Stock (12T) | 25.90 W | 4,861.7 sign/s | 187.7 sign/s/W | Baseline |
| | **`powerd` Balanced (`15W` PL1, 1s tau)** | **15.01 W** | **8,171.2 sign/s** | **544.4 sign/s/W (2.9x)** | **-42.0% (-10.89 W)** |
| | **`powerd` Low-Power (`10W` PL1, 8C)** | **10.00 W** | **1,638.0 sign/s** | **163.8 sign/s/W** | **-61.4% (-15.90 W)** |
| **HP ProBook 440 G9**<br>*Intel Core i5-1235U (2P+8E / 12T)*<br>BookwormPup64 (`intel_pstate`) | Stock (12T) | 11.02 W | — | — | Baseline |
| | **`powerd` Low-Power** | **5.12 W** | — | — | **-53.5% (-5.90 W)** |
| **HP Pro Tower 280 G9**<br>*Intel Core i7-12700H (14C / 20T)*<br>Puppy Linux 6.1 (`intel_pstate`) | Performance (`35W` PL1) | 35.20 W | — | — | Baseline |
| | **`powerd` Low-Power (14C)** | **11.06 W** | — | — | **-68.6% (-24.14 W)** |
| **ASUS TUF Gaming A15 (FA507UV)**<br>*AMD Ryzen 7 8845HS (8C / 16T, H-Series, Zen 4)*<br>CachyOS (`amd-pstate-epp` / `ryzenadj`) | Stock (Unclamped) | 28.67 W | 31,296.0 sign/s | 1,091.6 sign/s/W | Baseline |
| | **`powerd` Performance (`54W` Burst)** | **27.91 W** | **31,037.7 sign/s** | **1,112.1 sign/s/W** | **-2.7% (-0.76 W)** |
| | **`powerd` Balanced (`15.5W` STAPM + EPP)** | **15.35 W** | **22,338.3 sign/s** | **1,455.3 sign/s/W** | **-46.5% (-13.32 W)** |
| | **`powerd` Low-Power (`7.5W` STAPM, 6C)** | **7.45 W** | **7,118.7 sign/s** | **955.5 sign/s/W** | **-74.0% (-21.22 W)** |
| | **`powerd` Ultra-Low-Power (`5.5W` STAPM, 4C)** | **5.35 W** | **5,990.7 sign/s** | **1,119.8 sign/s/W** | **-81.3% (-23.32 W)** |

### 3. Why Dual RAPL (`MMIO`) + `1s` `tau` Matters on Intel H-Series

On 12th/13th Gen Intel H-series laptops, writing only `/sys/class/powercap/intel-rapl:0` leaves the processor pinned to its `25W` PL2 ceiling under sustained load due to OEM MMIO RAPL limits and long default `tau` windows. Mirroring limits to `intel-rapl-mmio:0` clamps sustained wattage immediately:

```text
[powerd] CPU Vendor    : Intel (8c/12t, H-Series)
[powerd] Telemetry Path: /sys/class/powercap/intel-rapl/intel-rapl:0/energy_uj

v1.1 (sysfs RAPL only, default tau) -> 25.04 W | 25.01 W | 25.02 W | 24.97 W | 25.00 W
v1.2.0 (MSR + MMIO RAPL, 1s tau)    -> 15.06 W | 15.02 W | 15.00 W | 15.00 W | 15.00 W
```

<details>
<summary>Additional Raw Hardware Verification Logs</summary>

#### Intel Core i5-1235U (HP ProBook 440 G9 — BookwormPup64)
```text
[powerctl] Mode switched to: low-power
Online Cores : 0,2,4-11
RAPL PL1 uW  : 6000000
BEFORE powerd (Load) : 11016 mW
AFTER  powerd (Load) : 5118 mW
```

#### Intel Core i7-12700H (HP Pro Tower 280 G9 — Puppy Linux 6.1.148 Bookworm64)
```text
[low-power]   Cores=0,2,4,6,8,10,12,14,16-19 | PL1=6000000 uW  | 15s Load Avg=11.06 W
[performance] Cores=0-19                     | PL1=35000000 uW | EPP=performance | 15s Load Avg=35.20 W
```

#### AMD Ryzen 7 8845HS (ASUS TUF FA507UV — CachyOS)
```text
[powerctl] Mode switched to: balanced
Active Mode    : balanced (15.5W STAPM, amd-pstate-epp)
Online Cores   : 16 / 16 threads
Ryzen 7 8845HS Stock Load   : 28,670 mW (31,296.0 sign/s)
Ryzen 7 8845HS Balanced     : 15,350 mW (22,338.3 sign/s | +33.3% perf/W)
Ryzen 7 8845HS Low-Power    :  7,450 mW ( 7,118.7 sign/s | 6C)
Ryzen 7 8845HS Ultra-Low    :  5,350 mW ( 5,990.7 sign/s | 4C, boost OFF)
```
</details>

---

## Installation

### Option 1: Download Executable Installer (Recommended — Works Offline)

Download **`powerd-installer-x86_64.run`** from the [Releases page](https://github.com/kushagra112007/powerd/releases/latest), then run it:

```sh
chmod +x powerd-installer-x86_64.run
./powerd-installer-x86_64.run
```

*(Auto-elevates via `pkexec` or `sudo`, installs `powerd`, `powerctl`, `powerd-prompt`, Polkit rules for `wheel`/`sudo`, and the 6-mode GNOME Shell extension if GNOME is installed.)*

### Option 2: One-Line `curl` Install

```sh
curl -4 -fL [https://raw.githubusercontent.com/kushagra112007/powerd/main/scripts/install.sh](https://raw.githubusercontent.com/kushagra112007/powerd/main/scripts/install.sh) | sudo sh
```

*(On GNOME Wayland, log out and back in once after installing so the 6-mode top-bar extension appears.)*

---

## Usage

`powerctl` accepts case-insensitive, multi-word, hyphenated, and shorthand aliases:

```sh
powerctl auto               # Automatic AC (balanced) / Battery (low-power) switching
powerctl ultra-low-power    # 4T (E-cores first on Intel), 8W Intel / 5W AMD, EPP: power
powerctl low-power          # 6T (E-cores first on Intel), 12W Intel / 7W AMD, EPP: balance_power
powerctl balanced           # All threads, 20W Intel / 15W AMD, EPP: balance_performance
powerctl performance        # All threads, 50W Intel / 54W AMD (recommended over USB-C PD on H-series)
powerctl ultra-performance  # All threads unlocked, 115W/135W Intel / 100W AMD (high-wattage AC)
powerctl status             # Display active mode, online cores, and live package wattage
```

| Canonical Mode | Accepted Aliases |
| :--- | :--- |
| `auto` | `auto`, `default` |
| `ultra-low-power` | `ultra-low-power`, `ultra low power`, `ultra battery saver`, `super power saving mode`, `ultimate power saver`, `ultra`, `ultralow`, `ubs` |
| `low-power` | `low-power`, `low power`, `low power mode`, `battery saver`, `low battery mode`, `low power saving mode`, `low`, `bs` |
| `balanced` | `balanced`, `balanced mode`, `balance`, `bal` |
| `performance` | `performance`, `performance mode`, `perf` |
| `ultra-performance` | `ultra-performance`, `ultra performance`, `ultra performance mode`, `max`, `unlocked`, `turbo`, `up` |

You can also control the daemon directly without `powerctl` via `/run/powerd/`:

```sh
echo balanced > /run/powerd/mode   # Switch active mode
cat /run/powerd/watts               # Read live package power draw in Watts
```

## Building from Source

```sh
# Portable static musl build (recommended — avoids glibc AVX-512 SIGILL)
musl-gcc -O2 -static -march=x86-64 -mtune=generic -Wall -Wextra src/powerd.c -o bin/powerd-x86_64
strip bin/powerd-x86_64

# Build self-extracting .run installer
./scripts/build-installer.sh

# Native GLIBC build
gcc -O2 -march=x86-64 -mtune=generic -Wall -Wextra src/powerd.c -o /usr/local/bin/powerd
```

## License

Licensed under the [MIT License](LICENSE).
