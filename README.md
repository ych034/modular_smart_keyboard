# Modular Smart Keyboard

WIP custom mechanical keyboard project. The goal is to build an 87-key tri-mode keyboard (8 kHz wired USB-HS, 2.4 GHz, BLE) with a detachable FOC haptic knob module and an isolated serial port for automated input testing.

Currently finishing pre-PCB verification before starting schematic capture in Altium Designer.

## Hardware Architecture

The first prototype has two main boards linked through magnetic `2×8P` pogo-pin connectors running half-duplex RS-485 (`THVD1450DR`, 4–10 Mbps):

- **Main 87-key board (`AT32F405RCT7`, LQFP-64)**
  - `FE1.1s` 4-port USB HS hub (Port 1 to MCU, Ports 2–3 to top USB-C expansion slots, Port 4 to a hidden slot under the stand)
  - `12× SN74HC165` daisy-chained on `SPI1` (~33.6 kHz scan for 87 keys, pointing stick buttons, macro keys, wheel click, and status pins)
  - `E73-2G4M08S1C` (`nRF52840`) for BLE 5.0 and 2.4 GHz dongle mode (1000 / 500 / 250 / 125 Hz polling)
  - `SK8707` pointing stick (PS/2), `1.9"` `ST7789` LCD, `CEN97/EC10E` scroll wheel, `W25Q64` 8 MB Flash, and `103× SK6812MINI-E RGBW (4000K)` LEDs (high-side `AO3401A` power cutoff when wireless/asleep)
  - Separate isolated `Control USB-C` (`CH340K/CP2102N` + `CA-IS3722` isolator + physical kill switch) wired to `USART6` so the control PC shares no ground with the target PC
  - `BQ24075` power-path charger + `SY8088AAC` buck + `MAX17048` fuel gauge + 4000 mAh LiPo

- **Knob & macropad module (`STM32G431RBT6`, LQFP-64)**
  - Left `1.54"` `ST7789` LCD, right FOC haptic knob (`GM2804` motor + `MT6701CT` encoder + `TMC6300` driver + `FP6298` 8 V boost), and a 4×4 keypad
  - Standalone USB-C port (USB FS) + `3× LM66100` ideal diodes for power ORing + 1800 mAh 1S LiPo + `E73-2G4M08S1C` wireless module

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
- [x] Shared binary protocol (`shared_protocol.h`) & C state-machine tests
- [ ] 4-layer PCB schematics and layout (Altium Designer)
- [ ] Enclosure CAD (Fusion 360) and prototype bring-up