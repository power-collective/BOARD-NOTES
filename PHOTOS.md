# Photo to-do list

Four views per device. Put them in `<board>/photos/` and link them from the board's README.

| View | What it should show |
|---|---|
| **Intact** | The device before disassembly: brand, product name, flavour/variant and any model number printed on it. This is the only way to fill in "Sold as". |
| **Top** | Main PCB, component side, square-on, every chip marking readable. |
| **Bottom** | Main PCB, other side, square-on. |
| **Angled** | The assembly in 3D: how the PCB, cell, coil/pod contacts, LEDs/display and switch fit together. |

Tips: fill the frame with the board, light it evenly (no flash glare on chips), put the ruler or a
grid underneath for scale, and keep hands out of frame. One extra close-up of any chip whose marking
is not readable in the top/bottom shot is worth more than another overview.

Legend: ✅ have · ⬜ needed · ~ partial (see note)

| Board | Sold as | Intact | Top | Bottom | Angled | Also wanted |
|---|---|---|---|---|---|---|
| [alpha-led-m](alpha-led-m/) | **unknown** | ⬜ | ⬜ | ⬜ | ⬜ | close-up of the 12/16/20 W markings |
| [bd0027](bd0027/) | **unknown** | ⬜ | ~ schematic only ([PDF](bd0027/BD0027.pdf)) | ⬜ | ⬜ | coil FET area (schematic and egg-timer spec disagree on the coil pins) |
| [bd0053](bd0053/) | Geekbar "Galaxy" / "Pulse X"-type (**exact product?**) | ⬜ | ~ in the separate `BD0053_tracing` repo | ~ in `BD0053_tracing` | ⬜ | |
| [bd0069](bd0069/) | **unknown** | ⬜ | ⬜ | ⬜ | ⬜ | |
| [bd0073](bd0073/) | **unknown** (Pulse-X class) | ⬜ | ⬜ | ⬜ | ⬜ | heater gate area (polarity differs from BD0053: inverter stage?) |
| [bd0084](bd0084/) | **unknown** | ⬜ | ⬜ | ⬜ | ⬜ | is RGB LED B fitted? |
| [bd0085](bd0085/) | Geekbar Pulse 2 | ⬜ | ✅ [main board](bd0085/photos/bd0085_mainboard_top.jpg) | ⬜ (retake exists, not added) | ✅ [assembly](bd0085/photos/bd0085_assembly_angle.jpg), [top](bd0085/photos/bd0085_assembly_top.jpg) | |
| [bd0099](bd0099/) | Geekbar pod for a "fogger" base (**product name?**) | ⬜ | ✅ [board](bd0099/bd0099.png) | ⬜ | ⬜ | the base too, and its contacts |
| [dxw-mn30](dxw-mn30/) | **unknown** | ⬜ | ⬜ | ⬜ | ⬜ | (LED-map captures in `live/` are not board photos) |
| [geekbar-clio](geekbar-clio/) | Geekbar Clio Platinum (battery pod) | ⬜ | ⬜ | ⬜ | ⬜ | SPI-NOR chip marking; what PA4 drives; the pogo daughter board |
| [lostbar](lostbar/) | LOST BAR (**model? "MT 25000 TURBO"?**) | ⬜ | ⬜ | ⬜ | ⬜ | display FPC pinout (is PD5 the panel CS?) |
| [raz-xd0007](raz-xd0007/) | RAZ TN9000 / KRAZE | ⬜ | ⬜ | ⬜ | ⬜ | the "w" board's marking |
| [sky-v1.4](sky-v1.4/) | **unknown** | ⬜ | ⬜ | ⬜ | ⬜ | |
| [xd0011](xd0011/) | RAZ / KRAZE (**exact model?**) | ⬜ | ⬜ | ⬜ | ⬜ | charger chip marking (LP4068 vs LP4086); what PB4, PA12, PC14, PC15 connect to (the V1.1 board is out of its case) |
| [xf0013mb](xf0013mb/) | **unknown** (pod on a dock) | ⬜ | ⬜ | ⬜ | ⬜ | the dock too |
| [xd0022](xd0022/) | **unknown** (asset header `XD0022V1`) | ⬜ | ⬜ | ⬜ | ⬜ | MCU marking (illegible so far); the TFT FPC |
| [xl577](xl577/) | NORTH BAR (**model?**) | ⬜ | ⬜ | ⬜ | ⬜ | |
| [zsw-99152](zsw-99152/) | **unknown** | ⬜ | ⬜ | ⬜ | ⬜ | |

**Bold** in "Sold as" = still needs the brand / product name from the intact device.
