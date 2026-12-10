# GBA Cartridge Edge Adapter to WeAct RP2350B Core — Design Draft v0.2

Prepared 2026-11-19, reviewed 2026-11-20, for WeAct RP2350B Core (RP2350B0A4, onboard 16 MB QSPI Flash). Hardware concept, **not fabrication-validated Gerbers or a guaranteed working cartridge**.

## Goal / scope

- Plug a **GBA-mode** 32-contact cartridge PCB into a real GBA / GBA SP, and route ROM bus to the WeAct RP2350B Core using a short on-board connection.
- The first prototype emulates a **read-only, small homebrew GBA ROM**. Do not implement save memory, PHI clock, or /REQ initially.
- The adapter is a 2-layer, 0.8mm thick **AGB-002 geometry** board with connector pad pitch **1.50mm**, copied from an existing proven KiCad template; manufacturer mechanical validation is still required.
- USB is for programming **only with the GBA disconnected**. Power comes from GBA pin 1, nominal 3.3V, when inserted.

## Proposed architecture

```text
GBA 32-position edge / 3.3V bus
         | 0.8mm PCB (matching AGB mechanical outline)
         | 24 addr/data + 3 controls (direct connections)
         +--- GBA VDD -> SW1 pin 1 -> common (pin 2) -> WeAct 3V3
         +--- GBA GND -> WeAct GND
         +--- C1 10uF radial aluminum electrolytic (>=6.3 V, + to module 3V3) + C2 0.1uF leaded ceramic across VDD/GND near edge and WeAct power entry
         |
WeAct RP2350B0A4 Core, 16 MB QSPI (firmware + homebrew ROM)
         PIO window GPIO16–47 (PIO base 16)
         AD0–15  = GP24–39 ; A16–23 = GP40–47
         /CS=GP20 ; /RD=GP21 ; /WR=GP22
```

### Why use GPIO24–47 (rather than GPIO0–23)?

- These 24 pins are **contiguous**, which is valuable for a single PIO `in pins, 24` address latch and a 16-bit output window (`GP24–39`).
- GPIO23 on the WeAct board is coupled to the onboard USER button; choosing GPIO0–23 would require isolating the button branch for a clean bus.
- GP25 does have the WeAct user LED circuit via a **5.1k series resistor (R19)**. It imposes a small load on AD1; it can be de-populated **only if measurements or timing indicate the need**, and must be verified on the as-received board. Do not press the USER button if using GP23 in another revision.
- RP2350B PIO accesses only 32 pins per instance. Configure the PIO instance with GPIO base **16**, so its window covers **GPIO16–47**, including GP20–22 (control) and GP24–47 (bus). Requires adapting the RP2040 PIO implementation (no drop-in guarantee).

## Exact net mapping (logical connector numbers, not a solder-side orientation drawing)

| GBA pin | GBA signal | WeAct target | Notes |
|---:|---|---|---|
|  1 | VDD 3.3V | 3V3 via SW1 | Power input, NO 5V / VBUS |
|  2 | PHI | TP_PHI only | Optional clock; not needed for ROM read |
|  3 | /WR | GP22 | Input to RP2350B |
|  4 | /RD | GP21 | Input to RP2350B |
|  5 | /CS | GP20 | Input to RP2350B |
|  6 | AD0 | GP24 | Bidirectional, PIO bus |
|  7 | AD1 | GP25 | Bidirectional, PIO bus |
|  8 | AD2 | GP26 | Bidirectional, PIO bus |
|  9 | AD3 | GP27 | Bidirectional, PIO bus |
| 10 | AD4 | GP28 | Bidirectional, PIO bus |
| 11 | AD5 | GP29 | Bidirectional, PIO bus |
| 12 | AD6 | GP30 | Bidirectional, PIO bus |
| 13 | AD7 | GP31 | Bidirectional, PIO bus |
| 14 | AD8 | GP32 | Bidirectional, PIO bus |
| 15 | AD9 | GP33 | Bidirectional, PIO bus |
| 16 | AD10 | GP34 | Bidirectional, PIO bus |
| 17 | AD11 | GP35 | Bidirectional, PIO bus |
| 18 | AD12 | GP36 | Bidirectional, PIO bus |
| 19 | AD13 | GP37 | Bidirectional, PIO bus |
| 20 | AD14 | GP38 | Bidirectional, PIO bus |
| 21 | AD15 | GP39 | Bidirectional, PIO bus |
| 22 | A16 | GP40 | Address input; also SRAM data in other modes |
| 23 | A17 | GP41 | Address input; also SRAM data in other modes |
| 24 | A18 | GP42 | Address input; also SRAM data in other modes |
| 25 | A19 | GP43 | Address input; also SRAM data in other modes |
| 26 | A20 | GP44 | Address input; also SRAM data in other modes |
| 27 | A21 | GP45 | Address input; also SRAM data in other modes |
| 28 | A22 | GP46 | Address input; also SRAM data in other modes |
| 29 | A23 | GP47 | Address input; also SRAM data in other modes |
| 30 | /CS2 | TP_CS2 (option GP18) | Future save RAM; first prototype unpopulated |
| 31 | /REQ | NC / TP_REQ | Do not drive for first prototype |
| 32 | GND | GND | Common ground |

**Orientation:** Use the actual edge-contact footprint and symbol's pad numbering. A mirrored PCB or a top/bottom-view confusion can apply power to a data pin. Pin 1–32 numbering and geometry MUST be cross-checked with a genuine GBA cartridge and footprint prior to production.

## PCB design, mounting and routing

1. Start from the **GameBoy_GamePak_AGB-002** KiCad template of djedditt/kicad-gamepaks. It includes board outline and GBA edge footprint; original GBA PCB width is about 57mm, GBA board stock ~0.8mm. Do not substitute the GB/GBC pinout even though the physical slot shares 32 contacts.
2. Keep the genuine AGB insertion contour and shoulder. Some GBA variants use a mechanical GB/GBC-mode switch that can select **5V** if a wrong PCB shape operates it. Check mechanical engagement and voltage before plugging an electrically populated board into a console.
3. On the exposed end, mount two **2x15 2.54mm mating header/socket footprints** to receive the WeAct board's pin banks. **Footprint centers/row separation are provisional** until checked against manufacturer STEP model or measured board; do not fab a fixed-mechanical plug without measuring.
4. Put the WeAct board outside the console (the assembly will protrude). The exposed length has no specified upper limit. Use one common insertion geometry for GBA and GBA SP. Require full seating and clearance between the console housing and the module, sockets and supports. Add standoffs / strain relief. Place USB-C outward for access **only when unplugged from GBA**. Do not force a 1.6mm-thick module into the 0.8mm edge slot.
5. Keep all fast signals short and routed mostly on one PCB, preferably ~30–50mm board traces rather than 100mm+ Dupont cables. Use GND fill on the opposite layer where possible and several ground vias. Avoid trace stubs at optional test points.
6. Reserve TP_VDD, TP_GND, TP_CS, TP_RD, TP_WR, TP_AD0, TP_AD15 and optionally TP_A23. Keep test pads small and away from card insertion surfaces.
7. Reserve optional no-load series resistor footprints only where useful; initially place 0-ohm links or direct traces. 22–47Ω series damping is a conditional signal-integrity experiment, not a validated requirement; don't populate every line blindly.
8. Expose the edge contacts with the KiCad template mask openings. ENIG is the baseline for powered tests. The first prototype order uses ENIG. HASL leaves an uneven solder coating on the contacts. **Hard gold** is more durable if repeatedly inserting/removing. The first order specifies 0.8 mm thickness with no bevel.

### Prototype finish and spare boards

On 2026-11-22, five bare 51.0 × 91.7 mm boards were ordered from JLCPCB. The order uses two layers, 0.8 mm thickness, ENIG, Gold Fingers enabled, no bevel, and tented vias. The order screen showed US$21.10 for five boards and US$4.51 estimated shipping, for a subtotal of US$25.61. Check the mechanical fit on arrival, then populate one board and keep four bare spares. [Prototype order details](hardware/README.md)

## Bill of materials

See the [adapter BOM](hardware/BOM.md) for the assembly quantities and footprint specifications.

## Power and electrical safety — mandatory gates

- The first trace cut separated H2-5 from the boot flash supply. With SW1 set to GBA and power removed, U6 pin 8 measured 1.8 Ω to TP11 and rose past the 2 MΩ meter range to H2-5. After the second cut, U3 pin 5 measured 1 Ω to each original output capacitor and TP11, and 2 MΩ to H4 3V3. H4 measured 1 Ω to the flash supply. The builder fitted the H2-5 to H4 3V3 jumper. The first trial showed no cartridge in the DS menu. The second showed the GBA startup screen followed by a white screen. [Repair wiring and switch checks](hardware/WeAct-U3-output-isolation.md)
- Both power options use the existing adapter PCB and SW1. The repair preserves USB-only programming with SW1 set to USB. Option A for an otherwise uncut module uses a removed U3 and an external regulated 3.30 V supply at H4 for programming, with TP11 open. Disconnect USB and external power and select GBA before insertion. [Assembly guide](hardware/README.md)
- **Never attach a USB cable with the adapter inserted in a console.** Even an isolated cartridge supply does not fully protect from signal pin back-powering when the module is externally powered.
- During firmware reset and power-up all AD0–AD15 GPIO must start Hi-Z. Only drive AD data when `/CS=0` AND `/RD=0`, and release to inputs promptly on `/RD` deassertion. The exact timing must be checked against GBA wait-state behavior.
- Ensure no 5V from GB/GBC mode is exposed to the RP2350B. Test the GBA cartridge voltage with an electrically passive, correct-shape PCB first.
- A current-limited bench supply can be used to characterize 3.3 V load current and startup dip. This measurement is outside the agreed first-boot sequence. The GBA cartridge current budget is NOT established in this draft.
- The on-board Flash 16MB is shared by firmware and ROM image; full 16MB ROM storage isn't generally available. Test a small homebrew program first.

## Project sequence and acceptance criteria

The first prototype was flashed before the trace cut and tried with TP11 open in an original Nintendo DS. The DS displayed its menu but did not recognize the cartridge. TP11 was subsequently wired and the module booted on USB. The two subsequent console trials used the repaired power path described above. The numbered items below are the original qualification plan. [Current assembly and test sequence](hardware/README.md). Items 3, 4 and 7 (GBA and GBA SP, bench current) and the follow-on work of item 8 are tracked in [remaining work](remaining-work.md).

1. **Freeze the prototype scope and logical pin map.** Target a small read-only homebrew ROM on GBA and GBA SP. The 32 logical contacts agree with the companion CSV. The WeAct schematic exposes GP20–22 and GP24–47 on its headers and shows the GP25 LED branch through R19 (5.1 kΩ).
2. **Capture the schematic and mechanical design.** Map each GPIO net to an actual H1/H2 pad number. Cross-check pin 1, mating faces, board thickness, finger numbering and header spacing against the module, AGB template and a genuine cartridge. Include the case or supports in the insertion model.
3. **Check insertion and voltage before committing the populated design.** A junk GBA is available for unpowered fit checks. Fit and cartridge voltage still require verification on each console. Make a passive mock-up with the final insertion geometry and accessible VDD/GND contacts. With each console powered off, insert it, power on, and measure pin 1 against pin 32. Require nominal 3.3 V on both GBA and GBA SP. If either selects 5 V, revise the mechanics and repeat. Check the module and USB connector clear both consoles.
4. **Qualify the modified module on the bench.** After the selected module modification and unpowered short checks, apply current-limited 3.3 V at the cartridge supply input with SW1 set to GBA with USB disconnected. Measure startup and running current, rail dip, and voltage on 5V and VBUS. Confirm console supply margin separately before connecting the console. See hardware/README.md for the procedure.
5. **Develop firmware in parallel with hardware checks.** Copy a small test ROM from onboard flash to internal SRAM before enabling the bus interface. Serve halfwords from SRAM by DMA. On a bus fixture, present one start address and pulse /RD four times with /CS held low. Require four distinct expected halfwords in order. Repeat at a nonzero, nonsequential start address to catch address scaling and stale FIFO data. Check data validity at the sampling edge and bus release before the host drives the next address.
6. **Release and assemble the adapter PCB.** Check schematic ERC, layout DRC, connector mirroring and fabricated contact geometry. Inspect the bare board, test continuity and shorts, then fit the module. Repeat the fixture tests through the assembled adapter.
7. **Validate cold boot on both consoles.** Insert with console power off and USB disconnected. Capture VDD, /CS, /RD and representative AD lines from power-on. Verify that firmware is ready for the first header read, that the first halfword after a jump and subsequent halfwords meet timing, and that the test ROM reaches a visible success screen. Repeat cold starts separately on GBA and GBA SP and record results.
8. **Extend only after the small ROM passes.** Evaluate larger images and flash-backed reads with independent latency tests. Save memory and other peripherals are separate follow-on work.

## Firmware migration notes

The RP2040 pico-gba-cart reference (`lib/gba-cart.pio`, `lib/gbacart.cpp`) assumes data at GPIO0–15 and addresses starting at 0, plus /WR at 24, /RD at 25, /CS at 26. This design intentionally changes those assignments. Updates required:
- `pio_set_gpio_base(pio_instance, 16)` and proper RP2350B SDK build settings.
- For the address state machine, use `sm_config_set_in_pins(&cfg, 24)` and `sm_config_set_in_shift(&cfg, false, true, 25)` when retaining the reference sequence `in pins, 24` followed by `in null, 1`. The appended zero converts the 24-bit halfword address to a byte offset. A threshold of 24 pushes the address before this conversion.
- For the read-data state machine, use `sm_config_set_out_pins(&cfg, 24, 16)` for GP24–39. Latch the start address once per /CS assertion, advance by one halfword per read during a burst, and discard pending data on deselection before accepting a new start address.
- Re-map /CS to 20, /RD to 21, /WR to 22, including how PIO `wait pin` encodes physical vs window indices on RP2350B. **Do not assume changing constants alone is sufficient.**
- Port DMA and RP2350 PIO sync bypass behavior; check `PICO_PIO_USE_GPIO_BASE` and 64-bit pin mask helpers.
- RP2350 speed-up over RP2040 is not guaranteed; independently measure setup/hold timing.

## References

- WeAct schematic/step/pinout: https://github.com/WeActStudio/WeActStudio.RP2350BCoreBoard/tree/main/HDK
- RP2350B PIO GPIO base: https://www.raspberrypi.com/documentation/pico-sdk/hardware.html
- GBA cartridge bus: https://www.hardwarebook.info/Game_Pak and https://github.com/jojolebarjos/gba-cartridge
- KiCad card outline/edge library: https://github.com/djedditt/kicad-gamepaks
- RP2040 cartridge firmware and PCB: https://github.com/Daft-Freak/pico-gba-cart
