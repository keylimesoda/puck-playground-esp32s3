# Puck Playground — 7-in-1 Arcade Pinball, Tilt Games & Physics Suite for ESP32-S3

<p align="center">
  <img src="https://img.shields.io/badge/MCU-ESP32--S3%20(Xtensa%20LX7%20240MHz)-E7352C?style=for-the-badge&logo=espressif&logoColor=white" alt="ESP32-S3" />
  <img src="https://img.shields.io/badge/Board-Waveshare%20ESP32--S3--Touch--AMOLED--1.75C-0A66C2?style=for-the-badge" alt="Waveshare ESP32-S3-Touch-AMOLED-1.75C" />
  <img src="https://img.shields.io/badge/Display-CO5300%20466%C3%97466%20Round%20AMOLED-111111?style=for-the-badge" alt="CO5300 466x466 AMOLED" />
  <img src="https://img.shields.io/badge/Touch-CST9217%202--Finger%20Multi--Touch-2E7D32?style=for-the-badge" alt="CST9217 Multi-Touch" />
  <img src="https://img.shields.io/badge/IMU-QMI8658%206--Axis%20Tilt%20%26%20Nudge-6A1B9A?style=for-the-badge" alt="QMI8658 IMU" />
  <img src="https://img.shields.io/badge/Audio-ES8311%20DAC%20%2B%20ES7210%20Dual%20Mic-D84315?style=for-the-badge" alt="ES8311 + ES7210 Audio" />
  <img src="https://img.shields.io/badge/Framework-ESP--IDF%20v5.5%20(C)-007ACC?style=for-the-badge" alt="ESP-IDF v5.5" />
</p>

<p align="center">
  <img src="docs/media/clockwork_theatre_preview.gif" width="320" alt="The Clockwork Theatre Gameplay Preview" />
</p>

<p align="center">
  A bare-metal C <strong>7-in-1 arcade &amp; physics suite</strong> built specifically for the circular 1.75" AMOLED <strong>Waveshare ESP32-S3-Touch-AMOLED-1.75C</strong> — headlined by <strong><em>The Clockwork Theatre</em></strong> (a full-scale 512×840 scrolling arcade pinball machine with Williams/Bally <em>Italian Bottom</em> geometry, 720 Hz physics, 6 Illusion Acts, 4 Time Epochs, 4-ball Wizard Mode, Match Sequence &amp; 6-track FM synth), paired with <strong>Wooden BRIO Maze</strong>, <strong>Isometric Marble Madness</strong>, <strong>Marbles</strong>, <strong>Liquid</strong>, <strong>Falling Sand</strong>, and a live <strong>Dual-Mic Music Visualizer</strong>.
</p>

<p align="center">
  <a href="docs/media/clockwork_theatre_gameplay.mp4"><strong>▶ Watch Full 466×466 @ 30fps Pinball Gameplay Video (with Synthesized Music &amp; SFX)</strong></a>
</p>

> Part of the **Waveshare 1.75C 5-Slot Multiboot Suite** ([waveshare-175c-multiboot](https://github.com/keylimesoda/waveshare-175c-multiboot)) alongside [movado-watch-esp32s3](https://github.com/keylimesoda/movado-watch-esp32s3) and [gemini-live-puck-esp32s3](https://github.com/keylimesoda/gemini-live-puck-esp32s3). Works standalone or in `ota_1` with 1-tap switching.

---

## All 7 Interactive Modes & Games

Press **`PWR`** (or double-tap / `BOOT`) to open the **Visual Radial App Launcher** and jump between all 7 built-in modes, zero-level flat IMU calibration, or sibling OTA firmware slots (`HEX | GEM | MUSE | WATCH`):

| 1. Marbles Sandbox | 2. Sloshing Liquid | 3. Cellular Falling Sand |
| :---: | :---: | :---: |
| ![Marbles](docs/media/mode_01_marbles.png) | ![Liquid](docs/media/mode_02_liquid.png) | ![Sand](docs/media/mode_03_sand.png) |
| Tilt-driven glossy spheres with elastic collisions & realistic glass/steel clack SFX. Tap to burst or scatter. | Real-time metaball fluid particle sim responding smoothly to wrist tilt & slosh acceleration. | Multi-hue cellular falling-grain hourglass sandbox; tap/hold to pour new chromatic sand streams. |

| 4. Wooden BRIO Labyrinth | 5. Isometric Marble Madness | 6. Dual-Mic Music Visualizer |
| :---: | :---: | :---: |
| ![Wooden Maze](docs/media/mode_04_wooden_maze.png) | ![Marble Madness](docs/media/mode_05_marble_madness.png) | ![Music Visualizer](docs/media/mode_06_music_visualizer.png) |
| Classic wooden tilt labyrinth with machined chrome ball bearing, multi-level courses, holes, brass goal cup & flat-zero calibration. | Complete **6-race 1984 Atari tribute** (*Practice → Ultimate*) with Half-Pipe bonuses, Black Steelies, Munchers, Hammers, Waves, Catapults, Vacuums, Acid Birds, Disappearing Bridges & 6 Brad Fuller–inspired FM tracks. | Live 64-band logarithmic radial spectrum analyzer driven by the onboard **ES7210** dual microphones with floating peak-hold dots & dB readout. |

---

## 5. *Marble Madness* — Complete 6-Race 1984 Atari Tribute

All **6 classic races** rebuilt from scratch in bare-metal C with 2:1 isometric projection, smooth QMI8658 tilt physics, authentic carryover clock rules (Practice time does *not* carry into Beginner), and **6 distinct real-time 4-voice FM + percussion tracks** (`madness_music.c`) with `<12s` hurry-up tempo acceleration:

| 1. Practice Race | 2. Beginner Race | 3. Intermediate Race |
| :---: | :---: | :---: |
| ![Practice Race](docs/media/madness_01_practice.png) | ![Beginner Race](docs/media/madness_02_beginner.png) | ![Intermediate Race](docs/media/madness_03_intermediate.png) |
| Wide emerald terraces, **Half-Pipe `+3K` / `+5K`** corner bonus pads, zigzag narrow pipe & turbo descent. | Steep S-ramps, patrolling **Black Steelies** (ram off edges for `+2000 KO`!), **Hopping Marble Munchers** (*"Stuffed Olives"*), and an ice chicane. | Forking acid chutes, animated **Rolling Floor Waves**, **Pounding Mechanical Hammers**, bubbling acid pools & helpful **Magic Wand (`+5s`)**. |

| 4. Aerial Race | 5. Silly Race | 6. Ultimate Race |
| :---: | :---: | :---: |
| ![Aerial Race](docs/media/madness_04_aerial.png) | ![Silly Race](docs/media/madness_05_silly.png) | ![Ultimate Race](docs/media/madness_06_ultimate.png) |
| Sky bridges, **2 Springboard Catapults** vaulting 3-tile chasms, **Swirling Vacuum Hoovers** & oscillating neon piston bumpers. | **Reversed slopes!** Hot-magenta **Square Steelie Rink**, sweeping **Acid Birds**, and a **Mischievous Magic Wand (`-5s`!)**. | Ice gauntlet, flashing **Disappearing Floor Bridges**, catapult chasm, Acid + Vacuum + Hammer citadel, rolling waves & Grand Goal. |

- **Controls:** Tilt puck to roll (respects calibrated flat-zero), **double-tap** to jump to the next race anytime, or tap to advance after clearing a race.

---

## 7. Flagship Game: *The Clockwork Theatre* — Pinball Owner's Manual

Inspired by story-driven Williams/Bally classics (*Theatre of Magic*, *Tommy*, *Twilight Zone*, *Time Machine*), **The Clockwork Theatre** is a full `512 × 840` scrolling vertical arcade pinball table engineered from first principles in bare-metal C.

### Pinball Screenshots

| Plunger Pan (`cam_x` Right) | Full-Width Active Play (`cam_x = 0`) | Upper Cathedral & T-O-M Rollovers |
| :---: | :---: | :---: |
| ![Plunger Pan](docs/media/01_plunger_pan.png) | ![Italian Bottom Play](docs/media/02_italian_bottom_play.png) | ![Upper Cathedral](docs/media/03_upper_cathedral.png) |

| Rotating Magic Trunk Portal | Act II: *The Silver Mirror* (Blind) | Act VI: *Midnight Madness* (Spotlights) |
| :---: | :---: | :---: |
| ![Magic Trunk Portal](docs/media/04_magic_trunk_portal.png) | ![Silver Mirror](docs/media/05_act2_silver_mirror.png) | ![Midnight Spotlights](docs/media/06_act6_midnight_spotlights.png) |

| 3-Ball Multiball (*2099 Epoch*) | 4-Ball *Grand Finale* Wizard Mode | End-of-Game Match (`00–90` + Replay) |
| :---: | :---: | :---: |
| ![2099 Multiball](docs/media/07_2099_multiball.png) | ![Astral Wizard Finale](docs/media/08_astral_wizard_finale.png) | ![Match Sequence](docs/media/09_match_sequence.png) |

### Controls
| Action | Input |
| --- | --- |
| **Plunge Ball** | Touch & drag downward on the right side of the screen, then release (pull depth controls Skill Shot lane!) |
| **Left / Right Flippers** | Touch left or right half of screen (**true 2-finger CST9217 multi-touch** — hold one flipper to cradle while aiming with the other!) |
| **T-O-M Lane Change** | Tap Left/Right flipper while ball is upfield to rotate lit `T-O-M` rollover lanes |
| **Physical Nudge & Tilt** | Bump or shake the puck (QMI8658 IMU) to save near-drains — **3 hard nudges = `TILT!`** (disables flippers & forfeits end-of-ball bonus) |
| **Fast-Forward Bonus / Skip Match** | Tap anywhere on the screen during Bonus Tally or Match Sequence |

### Table Layout & Shot Guide
- **Spring Plunger & Top-Left One-Way Deflector:** Launches smoothly over the top brass arch into the 3 upper **`T-O-M`** rollover lanes (`T`, `O`, `M`) and the **3-Bumper Cathedral Nest**.
  - **Skill Shot (+25,000):** Watch the flashing `T-O-M` lane before plunging (or shift it with flippers) and drop your launch straight into the flashing lane!
  - **Completing `T-O-M`:** Advances your End-of-Ball **Bonus Multiplier** (`1× → 2× → 3× → 4× → 5× → 6×`, +15,000).
- **Centerpiece 4-Sided Rotating Magic Trunk:**
  - Every direct bash rotates the Trunk **90°** (+15,000) through 3 gilded brass sides until Side 4 swings open: the glowing cyan **Crystal Portal** (with live magnetic pull!).
  - Shooting the open Crystal Portal **starts a queued Illusion Act** OR **locks a ball** toward **3-Ball Trunk Multiball** (`3` locks = Multiball!).
- **Left & Right Sweeping Elevated Wireform Ramps:**
  - **Grand Balcony (Left Ramp)** & **Time Vortex (Right Ramp)** carry balls overhead on elevated Catmull-Rom brass rails and drop them cleanly into the Left/Right inlanes right onto your flippers for chained combos (+20,000; **+100,000** during Time Warp or Multiball Jackpots!).
- **Left Orbit & High-Speed Brass Spinner:** Rip the left orbit to spin the brass vane (+1,030 per revolution; **+5,030/rev** during Time Warp!).
- **Left 4-Bank `T-I-M-E` Drop Targets:** Drop all 4 targets (+12,000 each, +50,000 clear) to **relight Left Outlane Kickback**, **queue the next Illusion Act**, and automatically swing the Magic Trunk Portal open!
- **Captive Silver Ball & Time Crystal (Left-Mid):** Smack the captive steel ball up its inclined channel into the glowing cyan Time Crystal (+25,000). **3 Crystal charges** advance the entire cabinet to the next **Time Epoch**!
- **Right 5 `M-A-G-I-C` Standups & Basement Trapdoor Scoop:** Light all 5 crimson `M-A-G-I-C` standups (+8,000 each, +35,000 clear) to open the **Basement Trapdoor** scoop, awarding cycling Mystery Prizes: *Instant Illusion Act*, *Instant Trunk Lock (+50,000)*, *+100,000 Mystery Jackpot*, or *15s Ball Save + Kickback*!
- **Left Kickback & Center Ball Save (`S`):** Ball 1 starts with Left Kickback lit (fires draining balls back upfield at 960 px/s!), and every ball launch arms a **12-second pulsing emerald Ball Save**.

### The 6 Playable Illusion Acts (35s Each · +75,000 Clear Bonus)
Complete **`T-I-M-E`** (or hit the **Basement Trapdoor**) and shoot the open **Magic Trunk Portal** to launch the next Act:

| Act | Name | Objective & Special Mechanics |
| :---: | --- | --- |
| **I** | **The Vanishing** | Trunk magnet stays energized; shoot **3 Shard shots** (Ramps or open Trunk Portal) to complete. |
| **II** | **The Silver Mirror** | *Tommy*-inspired **blinded flippers!** A pleated crimson velvet theatre curtain drops over the lower arena leaving only ghostly cyan flipper outlines — **all scoring is 3×!** Complete **2 Ramps** to shatter the mirror! |
| **III** | **Gearworks Storm** | Arcing cyan Tesla lightning links the 3 Cathedral Bumpers (+6,030/hit); bash the Magic Trunk **4 times** to force an instant **Time Epoch Shift**! |
| **IV** | **Time Warp** | Gravity & physics dilate cleanly to **0.60× slow-motion** while Ramps and Spinner pay **5× points**! Hit **4 Ramps / Spinner bursts** to clear. |
| **V** | **Hocus Pocus** | Crackling cyan **rescue magnets** electrify BOTH outlanes (automatically bouncing near-drains back into play!) + **2× Bumper/Sling Frenzy** (`10` hits to clear). |
| **VI** | **Midnight Madness** | The theatre plunges into velvet darkness with live circular **tracking spotlights** following the Trunk and every active ball — **instant 2-ball multiball**! Shoot **3 Ramps or Portal shots** to clear. |

### The 4 Pre-Baked Time Epochs
Charge the **Time Crystal** 3 times (via the Captive Silver Ball) or clear **Act III: Gearworks Storm** to shift the entire pre-baked playfield artwork, lighting palette, and rail finish (+50,000):
1. **1895 Grand Opera** — Varnished mahogany planks, warm gilded brass, crimson velvet
2. **1969 Electric Mirror** — Art-deco sunburst rays, burgundy, mirror chrome & cyan
3. **2099 Neon Automata** — Brushed obsidian circuit grid, ultraviolet & cyber mint
4. **Astral Singularity** — Deep starfield cosmos & blinding gold (also triggered automatically during Wizard Mode!)

### Multiball, Grand Finale Wizard Mode & End-of-Game Match
- **3-Ball Trunk Multiball:** Lock 3 balls in the open Trunk Portal → **15s Ball Save**, Ramps score **+100,000 Jackpots**, open Trunk scores **+150,000 Super Jackpots**!
- **4-Ball Grand Finale Wizard Mode:** Play all **6 Illusion Acts** in one game to unlock the **45-second 4-Ball Astral Singularity Wizard Mode** — animated rainbow cabinet bezel, electrified Hocus Pocus outlane saves, **2× global scoring**, and escalating **+150,000 / +200,000 / +250,000+ Astral Super Jackpots**!
- **End-of-Ball Bonus Tally:** Counts `(Illusions × 25,000 + Ramps × 10,000 + 5,000) × Bonus Multiplier (1×–6×)` (forfeited on `TILT`).
- **End-of-Game Arcade Match Sequence (`00–90`):** After Ball 3, a decelerating clockwork match wheel spins through `00..90` and compares against the last two digits of your final score. A match fires a loud wooden-cabinet **Replay Knocker (`SFX_KNOCKER`)** and awards an automatic **Free Replay**!

### Dynamic 6-Track Real-Time FM + Percussion Soundtrack (`pb_music.c`)
Every mode dynamically shifts the live 16 kHz 4-voice FM synthesizer:
1. **Plunger Suspense** — Bass pulse & high-hat tension while aiming Skill Shot
2. **Grand Stage Swing** — Upbeat theatrical playfield groove
3. **Illusion Shadows** — Mysterious minor-key arpeggios (*Vanishing* / *Hocus Pocus*)
4. **Act Rush** — High-tempo adrenaline drive (*Silver Mirror* / *Gearworks* / *Time Warp*)
5. **Multiball Overdrive** — Driving syncopated bass & stabs (*3-Ball Multiball* / *Midnight*)
6. **Grand Finale Wizard** — Epic 4-ball climax fanfare (with hurry-up tempo boost in final 12s!)

### Pinball Engineering Notes
- **Williams/Bally "Italian Bottom" Geometry:** `27.8 px` (`1.26×` ball diameter) center flipper gap, `41.4°` slingshot faces (`0/40` direct slingshot-to-opposite-outlane drains), raised divider posts, inward-kicking upper shields, and `24.8°` inlane guides matched to the `24°` resting flippers.
- **Full-Width Symmetrical Playfield + Dynamic Plunger Pan:** Virtual `512 × 840` canvas pans right (`cam_x = +46`) to reveal the vertical spring plunger on launch, then glides back to `cam_x = 0` so the `398 px` playfield fills the circular glass symmetrically edge-to-edge.
- **Hand-Rolled Hot Loops:** Pre-baked PSRAM epoch decks with chord-only circular row copies, precomputed wireform/bezel/rainbow/pleat LUTs, fixed-point 16.16 Magic Trunk rasterizer, single-pass tapered capsule flippers, and zero-`sqrtf` integer spotlights — saturating the CO5300 40 MHz QSPI DMA ceiling (~38.9 FPS).

---

## Target Hardware Specifications

Built and tuned for the **Waveshare ESP32-S3-Touch-AMOLED-1.75C**:

| Subsystem | Component / Spec | Details & Verified Pinout |
| --- | --- | --- |
| **Processor (SoC)** | **Espressif ESP32-S3** (rev v0.2) | Dual-core Xtensa LX7 @ **240 MHz**, 32 KB I-Cache, 64 KB D-Cache |
| **Memory** | **8 MB Octal PSRAM** (80 MHz) + **32 MB QIO Flash** | 32-bit flash cache enabled (`CONFIG_BOOTLOADER_CACHE_32BIT_ADDR_QUAD_FLASH=y`) for >16 MB multi-slot OTA |
| **Display** | **CO5300** 1.75" Round AMOLED (`466 × 466`) | 4-lane QSPI @ **40 MHz** (`CS=12`, `PCLK=38`, `D0..3=4,5,6,7`, `RST=1`, `TE=13`, `X_GAP=6`) |
| **Touch Controller** | **CST9217** Capacitive Touch (I2C) | Native **2-finger multi-touch** (`SCL=14`, `SDA=15`, `RST=2`, `INT=11`) |
| **Motion Sensor (IMU)** | **QMI8658** 6-Axis Accel + Gyro (I2C) | Pinball nudge/tilt, Wooden Maze, Marble Madness, Marbles, Liquid, Sand + NVS flat calibration |
| **Audio Output** | **ES8311** Mono DAC + Speaker PA (I2S) | 16 kHz FM music + procedural SFX (`MCLK=16`, `BCLK=9`, `WS=45`, `DOUT=8`, `PA=46`) |
| **Audio Input** | **ES7210** Dual Microphone ADC (I2S) | `DIN=10` — drives the 64-band Music Visualizer |
| **Power / PMIC** | **AXP2101** PMIC + LiPo & USB-C | Battery gauge + `BOOT` (`GPIO 0`) & `PWR` (`GPIO 3`) navigation |

---

## Building & Flashing (ESP-IDF v5.5)

```bash
# 1. Build firmware for ESP32-S3 via Docker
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

> **Multi-Slot OTA (`ota_1`):** To install alongside other apps using the shared 32 MB [`partitions.csv`](partitions.csv), flash only `0xa00000 /b/puck_playground.bin`.

---

## Automated Host Playtest & Screenshot Suite (Linux x86_64)

```bash
# Run the Marble Madness 6-race verification suite (6/6 BFS paths, all 7 catapult
# pad lanes, 6 distinct FM music tracks + hurry mode, and 6 race PNG renders)
gcc -O2 -Wall -Wextra -DMADNESS_HOST_TEST \
  -Itests/host_stubs -Imain \
  tests/test_madness_playtest.c main/gfx.c \
  main/app_madness.c main/madness_music.c -lm -lz -o /tmp/test_madness_playtest
/tmp/test_madness_playtest

# Run the full automated pinball verification suite (20 launches, 10-shot matrix,
# Williams/Bally outlane & slingshot audit, 60-ball AI marathon, Match WIN/MISS, 6 music tracks)
mkdir -p tests/out
gcc -O2 -Wall -Wextra -DPINBALL_HOST_TEST \
  -Itests/host_stubs -Itests -Imain -Imain/pinball \
  tests/test_pinball_playtest.c main/gfx.c \
  main/pinball/pb_app.c main/pinball/pb_physics.c \
  main/pinball/pb_rules.c main/pinball/pb_music.c \
  main/pinball/pb_render.c -lm -lz -o /tmp/test_pinball_playtest
/tmp/test_pinball_playtest
```

---

## License

MIT — see [LICENSE](LICENSE).
