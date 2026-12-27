# The Clockwork Theatre — Arcade Pinball & Physics Playground for ESP32-S3

<p align="center">
  <img src="https://img.shields.io/badge/MCU-ESP32--S3%20(Xtensa%20LX7%20240MHz)-E7352C?style=for-the-badge&logo=espressif&logoColor=white" alt="ESP32-S3" />
  <img src="https://img.shields.io/badge/Board-Waveshare%20ESP32--S3--Touch--AMOLED--1.75C-0A66C2?style=for-the-badge" alt="Waveshare ESP32-S3-Touch-AMOLED-1.75C" />
  <img src="https://img.shields.io/badge/Display-CO5300%20466%C3%97466%20Round%20AMOLED-111111?style=for-the-badge" alt="CO5300 466x466 AMOLED" />
  <img src="https://img.shields.io/badge/Touch-CST9217%202--Finger%20Multi--Touch-2E7D32?style=for-the-badge" alt="CST9217 Multi-Touch" />
  <img src="https://img.shields.io/badge/IMU-QMI8658%206--Axis%20Nudge%20%26%20Tilt-6A1B9A?style=for-the-badge" alt="QMI8658 IMU" />
  <img src="https://img.shields.io/badge/Audio-ES8311%20DAC%20%2B%20ES7210%20Dual%20Mic-D84315?style=for-the-badge" alt="ES8311 + ES7210 Audio" />
  <img src="https://img.shields.io/badge/Framework-ESP--IDF%20v5.5%20(C)-007ACC?style=for-the-badge" alt="ESP-IDF v5.5" />
</p>

<p align="center">
  <img src="docs/media/clockwork_theatre_preview.gif" width="320" alt="The Clockwork Theatre Gameplay Preview" />
</p>

<p align="center">
  <strong>Full-scale 512×840 scrolling arcade pinball</strong> built from first principles in bare-metal C for the circular 1.75" AMOLED <strong>Waveshare ESP32-S3-Touch-AMOLED-1.75C</strong> — featuring Williams/Bally <em>Italian Bottom</em> geometry, 720 Hz rigid-body physics, 2-finger multi-touch flippers, IMU nudge &amp; mechanical tilt, 6 Illusion Acts, 4 Time Epochs, 4-ball Wizard Mode, an End-of-Game Match Sequence with replay knocker, and a real-time 4-voice FM + percussion synthesizer — bundled with 6 bonus physics &amp; audio toys.
</p>

<p align="center">
  <a href="docs/media/clockwork_theatre_gameplay.mp4"><strong>▶ Watch Full 466×466 @ 30fps Gameplay Video (with Synthesized Music &amp; SFX)</strong></a>
</p>

---

## Target Hardware

Built and tuned specifically for the **Waveshare ESP32-S3-Touch-AMOLED-1.75C** round development board:

| Subsystem | Component / Spec | Details & Verified Pinout |
| --- | --- | --- |
| **Processor (SoC)** | **Espressif ESP32-S3** (rev v0.2) | Dual-core Xtensa LX7 @ **240 MHz**, 32 KB I-Cache, 64 KB D-Cache |
| **Memory** | **8 MB Octal PSRAM** (80 MHz) + **32 MB QIO Flash** | 32-bit flash cache addressing enabled for >16 MB multi-slot OTA |
| **Display** | **CO5300** 1.75" Round AMOLED (`466 × 466`) | 4-lane QSPI @ **40 MHz** (`CS=12`, `PCLK=38`, `D0..3=4,5,6,7`, `RST=1`, `TE=13`, `X_GAP=6`), ~38.9 FPS DMA ceiling |
| **Touch Controller** | **CST9217** Capacitive Touch (I2C) | Native **2-finger multi-touch** (15-byte dual-point reads for independent Left + Right flippers!), `SCL=14`, `SDA=15`, `RST=2`, `INT=11` |
| **Motion Sensor (IMU)** | **QMI8658** 6-Axis Accel + Gyro (I2C) | Real physical pinball **nudge & 3-strike mechanical tilt** + tilt physics in Labyrinth / Marble Madness / Marbles |
| **Audio Output** | **ES8311** Mono DAC + onboard Speaker PA (I2S) | 16 kHz live 4-voice FM music + procedural arcade SFX (`MCLK=16`, `BCLK=9`, `WS=45`, `DOUT=8`, `PA=46`) |
| **Audio Input** | **ES7210** Dual Microphone ADC (I2S) | `DIN=10` — drives the real-time Music Visualizer mode |
| **Power / PMIC** | **AXP2101** PMIC + LiPo battery & USB-C | Battery gauge + `BOOT` (`GPIO 0`) & `PWR` button navigation |

---

## Flagship Game: *The Clockwork Theatre* (Arcade Pinball)

Inspired by classic Williams/Bally story-driven tables (*Theatre of Magic*, *Tommy*, *Twilight Zone*, *Time Machine*):

### Screenshots

| Plunger Pan (`cam_x` Right) | Full-Width Active Play (`cam_x = 0`) | Upper Cathedral & T-O-M Rollovers |
| :---: | :---: | :---: |
| ![Plunger Pan](docs/media/01_plunger_pan.png) | ![Italian Bottom Play](docs/media/02_italian_bottom_play.png) | ![Upper Cathedral](docs/media/03_upper_cathedral.png) |

| Rotating Magic Trunk Portal | Act II: *The Silver Mirror* (Blind) | Act VI: *Midnight Madness* (Spotlights) |
| :---: | :---: | :---: |
| ![Magic Trunk Portal](docs/media/04_magic_trunk_portal.png) | ![Silver Mirror](docs/media/05_act2_silver_mirror.png) | ![Midnight Spotlights](docs/media/06_act6_midnight_spotlights.png) |

| 3-Ball Multiball (*2099 Epoch*) | 4-Ball *Grand Finale* Wizard Mode | End-of-Game Match (`00–90` + Replay) |
| :---: | :---: | :---: |
| ![2099 Multiball](docs/media/07_2099_multiball.png) | ![Astral Wizard Finale](docs/media/08_astral_wizard_finale.png) | ![Match Sequence](docs/media/09_match_sequence.png) |

### Engineering & Pinball Design Highlights
- **Full-Width Symmetrical Playfield + Dynamic Plunger Pan:** Virtual playfield (`512 × 840`) centers the `398 px` active table dead-on inside the `466 px` circular glass (`cam_x = 0`). When a ball sits on the spring plunger, the camera smoothly pans right to expose the vertical shooter tube, then glides back to dead-center the instant you launch — zero wasted screen width during play.
- **Williams/Bally "Italian Bottom" Geometry:**
  - **Flipper Center Gap:** `27.8 px` (`1.26×` ball diameter — right in the `1.20–1.30×` Williams/Bally golden ratio) with `24°` resting slope matching the `24.8°` inlane guide rails for seamless live catches and cradles.
  - **`41.4°` Slingshot Triangles:** Kicks briskly up-and-across *above* the opposite outlane mouth (`0/40` direct slingshot-to-outlane death kicks in automated testing), paired with raised divider posts and inward-kicking upper wall shields.
  - **True 720 Hz Rigid-Body Physics:** 12 substeps per 60 Hz tick, time-scaled flipper rolling friction + `28.5 rad/s` solenoid snap, Catmull-Rom elevated brass wireforms, rotating OBB Magic Trunk collision, and Newton's-cradle Captive Silver Ball.
- **Deep Arcade Ruleset & Storytelling:**
  - **6 Playable Illusion Acts:** *The Vanishing* (Trunk magnet), *The Silver Mirror* (crimson-velvet blinded flippers + 3×), *Gearworks Storm* (arcing bumper lightning), *Time Warp* (0.60× slow-motion dilation + 5× ramps/spinner), *Hocus Pocus* (electrified outlane rescue magnets + frenzy), and *Midnight Madness* (dark stage + live tracking ball spotlights + 2-ball).
  - **4 Pre-Baked Time Epochs:** *1895 Grand Opera* → *1969 Electric Mirror* → *2099 Neon Automata* → *Astral Singularity* (charged via the Captive Silver Ball & Time Crystal).
  - **3-Ball Trunk Multiball** & **4-Ball Grand Finale Wizard Mode** (unlocked after completing all 6 Acts, with animated rainbow bezel).
  - **End-of-Game Arcade Match Sequence (`00–90`):** Decelerating clockwork wheel comparing against the last two digits of your final score — landing a match fires a loud wooden-cabinet replay knocker (`SFX_KNOCKER`) and awards an automatic **Free Replay**!
- **6 Distinct Real-Time Synthesized Music Tracks (`pb_music.c`):** Plunger Suspense, Grand Stage Swing, Illusion Shadows, Act Rush, Multiball Overdrive, and Grand Finale Wizard — plus procedural cabinet SFX (bumpers, flippers, slingshots, wireform ramps, brass spinner, replay knocker).
- **Hand-Optimized Rendering (`pb_render.c`):** Pre-baked PSRAM epoch decks with chord-only circular row copies, precomputed wireform/bezel/rainbow/pleat LUTs, fixed-point 16.16 Magic Trunk rasterizer, single-pass tapered capsule flippers, and zero-`sqrtf` integer spotlights — saturating the CO5300 40 MHz QSPI DMA ceiling (~38.9 FPS).

### Pinball Controls
- **Plunge:** Touch and drag downward on the right side of the screen, then release.
- **Left / Right Flippers:** Tap/hold left or right half of the screen (true **2-finger multi-touch** — hold one flipper to cradle while shooting with the other!).
- **T-O-M Lane Change:** Flipper taps cycle the top `T-O-M` rollover lights for skill shots & bonus multipliers.
- **Physical Nudge & Tilt:** Bump/shake the puck (QMI8658 IMU); 3 hard nudges trigger `TILT!` (forfeiting end-of-ball bonus).
- **Fast-Forward Bonus / Skip Match Wheel:** Tap the screen.

---

## Bonus Modes Included in *Puck Playground*

Press **`BOOT`** (or open the visual **Radial App Launcher** via `PWR` / button press) to switch between all 7 on-device modes:

1. **The Clockwork Theatre** — Full scrolling arcade pinball (flagship)
2. **Marbles** — Responsive IMU steel marble physics sandbox with realistic clack audio
3. **Liquid** — Tilt-driven sloshing fluid particle simulation
4. **Sand** — Falling-grain hourglass & cellular sand physics
5. **Wooden Maze** — Classic wooden BRIO-style tilt labyrinth with holes & flat calibration
6. **Madness** — Isometric *Marble Madness*-inspired tilted 3D marble courses with synth music
7. **Music Vis** — Live dual-microphone (`ES7210`) reactive radial audio visualizer

*(Also includes optional multi-slot OTA switching if you co-host additional firmware on `ota_0`/`ota_2`/`ota_3` using the shared 32 MB [`partitions.csv`](partitions.csv).)*

---

## Building & Flashing (ESP-IDF v5.5)

### Using Official Espressif Docker Image (Recommended)
```bash
# 1. Build firmware for ESP32-S3
docker run --rm -u "$(id -u):$(id -g)" \
  -v "$PWD":/work -w /work \
  espressif/idf:release-v5.5 \
  idf.py build

# 2. Flash standalone to a fresh Waveshare ESP32-S3-Touch-AMOLED-1.75C
docker run --rm --device=/dev/ttyACM0 \
  -v "$PWD/build":/b:ro \
  espressif/idf:release-v5.5 \
  python -m esptool --chip esp32s3 -p /dev/ttyACM0 -b 460800 \
  --before default_reset --after hard_reset write_flash \
  --flash_mode dio --flash_size 32MB --flash_freq 80m \
  0x0 /b/bootloader/bootloader.bin \
  0x8000 /b/partition_table/partition-table.bin \
  0xf000 /b/ota_data_initial.bin \
  0x20000 /b/puck_playground.bin
```

> **Multi-Slot OTA Note:** If flashing into `ota_1` (`0xa00000`) alongside other apps on the 32 MB flash, flash only `0xa00000 /b/puck_playground.bin` so your existing `ota_0`/bootloader/NVS stay untouched.

---

## Automated Host Playtest & Video Suite (Linux x86_64)

The entire pinball physics, ruleset, music synth, and software renderer compile natively on Linux for instant deterministic regression testing and PNG/video rendering:

```bash
mkdir -p tests/out
gcc -O2 -Wall -Wextra -DPINBALL_HOST_TEST \
  -Itests/host_stubs -Itests -Imain -Imain/pinball \
  tests/test_pinball_playtest.c main/gfx.c \
  main/pinball/pb_app.c main/pinball/pb_physics.c \
  main/pinball/pb_rules.c main/pinball/pb_music.c \
  main/pinball/pb_render.c -lm -lz -o /tmp/test_pinball_playtest

/tmp/test_pinball_playtest
```

The test harness verifies:
- **20/20** calibrated spring plunger launches (28%–100% pull) clearing the one-way gate into T-O-M & Cathedral Bumpers
- **10/10** flipper shot matrix reachability (both elevated ramps + inlane feeds, spinner, Trunk bash & open portal, captive ball, T-I-M-E drops, M-A-G-I-C standups, trapdoor)
- **Williams/Bally Italian Bottom checks:** `1.26×` center flipper gap, **2/2** direct outlane pass-throughs (`0` jams), and **0/40** slingshot-to-opposite-outlane death kicks
- **60-ball AI marathon:** `~91.5s` avg rally, `0` NaNs, `0` tunneling, `0` stuck balls
- **Full ruleset & audio verification:** all 6 Illusion Acts, 4 Epochs, Multiball, Wizard Mode, Tilt, Match WIN (`SFX_KNOCKER` + Free Replay) / MISS (`GAME OVER`), and all 6 distinct FM music tracks

---

## License

MIT — see [LICENSE](LICENSE).
