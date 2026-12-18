# Modular Smart Keyboard

WIP custom mechanical keyboard project. The goal is to build an 84-key compact 75% tri-mode keyboard (8 kHz wired USB-HS, 2.4 GHz, BLE) with a detachable FOC haptic knob module and an isolated serial port for automated input testing.

Pre-PCB verification and industrial/mechanical design are now frozen; starting schematic capture in Altium Designer next.

## Hardware Architecture

The first prototype uses a split-PCB host and a detachable keypad/knob module linked through `2.0 mm` pitch `8P` magnetic pogo-pin connectors (recessed inside a `4 mm` full-length matte-black side beltline with hidden `N52` magnets) running half-duplex RS-485 (`THVD1450DR`, 4–10 Mbps):

- **Main 84-key Host (`AT32F405RCT7`, LQFP-64 — split-PCB architecture)**
  - `FE1.1s` 4-port USB HS hub (Port 1 to MCU, Ports 2–3 to flush rear USB-C expansion ports with internal `±10 mm` `N52` magnets for generic USB-C or magnetic snap-on modules like `Card 1`, Port 4 to a horizontal USB-C inside the magnetic center cover bay with a `40 mm` plug runway)
  - `12× SN74HC165` daisy-chained on `SPI1` (~33.6 kHz scan for 84 keys, pointing stick 3-buttons, 2 screen/macro buttons, wheel click, and status pins)
  - `E73-2G4M08S1C` (`nRF52840`) for BLE 5.0 and 2.4 GHz dongle mode (1000 / 500 / 250 / 125 Hz polling)
  - `SK8707` pointing stick (PS/2) with 45° front-bevel metal 3-buttons, `1.47"` `172×320` `ST7789V3` LCD (unified with Phase 2 side screen) + 2 CNC micro-dot buttons + 4 pinhole LEDs, far-right scroll wheel, `W25Q64` 8 MB Flash, and `100× SK6812MINI-E RGBW (4000K)` LEDs total (84 Host + 16 Mod A; high-side `AO3401A` power cutoff when wireless/asleep)
  - Separate isolated `Control USB-C` (`CH340K/CP2102N` + `CA-IS3722` isolator + physical kill switch) wired to `USART6` so the control PC shares no ground with the target PC
  - `BQ24075` power-path charger (with `SYSOFF` switch hidden in the magnetic cover bay alongside `BOOT`/`RESET`/`2× SH1.0 SWD`) + `SY8088AAC` buck + `MAX17048` fuel gauge + 4000 mAh flat LiPo + right-routed `Target USB-C` and bottom-notch magnetic `Dongle` bay

- **Knob & macropad module (`STM32G431RBT6`, LQFP-64)**
  - Diagonal-offset upper control bay (top-left `1.54"` `ST7789` LCD, lower-right `GM2804` FOC haptic knob with `MT6701CT` encoder + `TMC6300` driver + `FP6298` 8 V boost), flush 4×4 keypad, and bottom service hatch (`BOOT0`/`RESET`/`SWD`/`SYSOFF`)
  - Standalone USB-C port (USB FS) + `3× LM66100` ideal diodes for power ORing + 1800 mAh 1S LiPo + `E73-2G4M08S1C` wireless module

## Mechanical & Industrial Design

- **Footprint & Profile**: Seamless 84-key Host (`~313 × 147 mm`) + equal-depth 4×4 Mod A (`~85 × 147 mm`, docked `~398 × 147 mm`), ultra-slim CNC aluminum unibody (`15.5 mm` front → `17.5 mm` rear) with flush folding 6°/9° kickstands and a `23.6 mm` top bar.
- **Split-PCB Host Architecture**: Rigid 4-layer upper core board (`~305 × 22 mm`, keeping all 480 Mbps USB HS pairs, `GND_CTRL` isolation, power, and RF on one solid board) linked via a `20-pin 0.5 mm` shielded FFC (`~4 mm` U-loop) to an O-Ring suspended 2-layer keywell board (`~305 × 114 mm`), plus `2×` side beltline pogo sub-boards (shared with Mod A) and `1×` 45° front-bevel 3-button sub-board.
- **Keycaps, Optics & Acoustics**: Standard MX hot-swap with `F1`/`F5`/`F9` tactile micro-dots; semi-recessed flat keycaps over a light matte diffuser plate (`1.5 mm` plate + `3.5 mm` light Poron + `0.5 mm` IXPE + `1.6 mm` PCB + `1.8 mm` sockets + `0.2 mm` PET anti-puncture sheet + bottom foam) for glare-free 4000K daylight underglow.
- **RF & Seamless Docking**: Dual matte-black `≥15 × 8 mm` RF windows on Host and Mod A rear walls; `4.0 mm` side beltline hides `N52` magnets behind `0.3 mm` trim strips (no external side dust covers).

## MCU Pinout & Clock Setup

Both boards use a `12 MHz` crystal and `USART2` (`PA1/PA2/PA3`) with hardware RS-485 `DE`. Config files and exported pin tables are in `hardware/pinout_config/`.

| Board | MCU | Clock | USB | DMA Used |
| :--- | :--- | :--- | :--- | :---: |
| Mainboard | `AT32F405RCT7` | 216 MHz | On-chip HS PHY (`OTGHS_R` 12 kΩ 1%) | 12 / 14 ch |
| Knob Module | `STM32G431RBT6` | 170 MHz | USB FS (`HSI48` + `CRS`) | 9 / 12 ch |

A few things I ran into while setting up AT32 WorkBench and STM32CubeMX:
- On `AT32F405RCT7` LQFP-64, `PB11/13/14/15` are not available because the pins are used by the internal USB HS PHY, so `SPI2` goes to `PB1/PA10` and `USART1_RX` moves to `PB3`.
- Running `74HC165` on `SPI1` needs Mode 2 (`CPOL=1, CPHA=0`) so the first rising clock doesn't shift out bit 7 before sampling.
- `SK6812` locks `TMR3` to 800 kHz (`ARR=269`), so LCD backlight PWM is split to `TMR14` on `PA7` (20 kHz). Charge LED is driven directly by `BQ24075 CHG#` instead of an MCU pin.
- On `STM32G431`, 170 MHz comes from a 340 MHz VCO which can't divide cleanly to 48 MHz, so USB uses `HSI48` synced to USB SOF via `CRS`.
- `TMC6300 DIAG` goes straight to `PB12` (`TIM1_BKIN`) for hardware PWM shutoff. Since `FP6298` is a non-synchronous boost (`VOUT ≈ VSYS - 0.3 V` when disabled), sleep pulls `TMC6300 VIO` low and `V_MOTOR` sensing uses a `1 MΩ / 470 kΩ + 10 nF` divider with long ADC sample time (`640.5` cycles).

## Pre-PCB Simulation Notes

- **LTspice (power & `SBU1`)**: `100 µF` on `VSYS` keeps `3V3 ≥ 3.00 V` across a `10 µs` power switchover. Adding a `BLM18PG601SN1` + `10 µF` pi-filter drops the 1.2 MHz ripple on the `nRF52840` rail from `13.4 mVpp` down to `~24 µVpp`. Pulsed `SBU1` ID sensing (`4.7 kΩ + 100 nF`, sampled at `7 ms`) gives ≥367 ADC counts between all 6 ID steps without the `300 µA` idle pull-up leak.
- **MATLAB (FOC knob)**: Stepping motor voltage from `3.7 V` up to `8.0 V` bumps holding torque from `25.3 mNm` to `54.8 mNm` and cuts 25 mNm end-stop penetration from `70.5°` to `12.6°`. Keeping RMS current `≤ 0.45 A` and damping `Kd ≤ 0.018 N·m/(rad/s)` stays stable at a 100 Hz velocity observer.

## Progress

- [x] LTspice power, RF filter, and `SBU1` RC simulations
- [x] MATLAB FOC torque and damping stability model
- [x] `AT32F405` & `STM32G431` pinout, clock tree, DMA, and NVIC configs
- [x] Shared binary protocol (`shared_protocol.h`) & C state-machine tests (27/27 passing)
- [x] Industrial design, 1:1 port layout, ultra-slim `15.5→17.5 mm` Z-stack, and split-PCB architecture freeze
- [ ] 4-layer PCB schematics and layout (Altium Designer)
- [ ] Enclosure CAD (Fusion 360) and prototype bring-up