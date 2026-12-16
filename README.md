# Underwater piezo transmitter

Two ESP32 boards that send commands through water with sound, using 27 mm piezo discs. The
transmitter is controlled from a phone. The receiver sits in a sealed glass jar and shows an
animated eye on a round display.

Videos: [Part 1](https://youtu.be/eRAA0moBhho), [Part 2](https://youtu.be/T-l57FBq-F4).
The breadboard version from Part 1 is under the
[`part1` tag](https://github.com/whiletruegeek/underwater-piezo-transmitter/tree/part1).

| Path | What it is |
|---|---|
| `firmware/transmitter/` | Firmware for the transmitter ESP32, with the phone page |
| `firmware/receiver/` | Firmware for the receiver ESP32 in the jar |
| `schematics/` | Wiring sheets, as SVG and PNG |
| `schematics/boards/` | Perfboard layouts, component side and solder side |

## Parts

Transmitter:

- ESP32 dev board (the original ESP32 with 4 MB flash, PlatformIO board `esp32dev`)
- DRV8833 motor driver module
- 1 kΩ resistor
- 27 mm passive piezo disc, and epoxy resin to coat it
- power bank, and 2 m of wire to the disc

Receiver:

- ESP32 dev board, same type
- 27 mm passive piezo disc
- MCP6022 op amp, 8 resistors, 6 capacitors, 2 × 1N4148 diodes (values on the
  [receiver sheet](schematics/receiver.png))
- 1.28 inch round display with the GC9A01 driver, one or two
- reed switch (normally open) and a magnet
- leak sensor board with exposed traces
- 18650 battery, charging and protection board, switch, step-up board set to 5 V
- glass jar with a rubber gasket and a tight-fitting lid, ballast, silica gel

The through-hole MCP6022-I/P is the easiest to solder. The surface-mount version needs a SOIC-8 to
DIP adapter, or a wire on each leg.

## Build the transmitter

![Transmitter wiring](schematics/transmitter.png)

1. Wire the ESP32, the DRV8833 and the disc as on the sheet. Perfboard layout:
   [component side](schematics/boards/transmitter-top.png),
   [solder side](schematics/boards/transmitter-bottom.png).
2. Coat the disc and its solder joints with epoxy. Cover both faces and the rim: salt water on bare
   metal stops it from working.

Without a motor driver you can wire the disc straight to the ESP32 (section 2 of the sheet) and
remove `-DDRIVE_BRIDGE=1` from `firmware/transmitter/platformio.ini`. It is quieter that way.

## Build the receiver

### Amplifier

![Receiver amplifier wiring](schematics/receiver.png)

Perfboard layout: [component side](schematics/boards/receiver-top.png),
[solder side](schematics/boards/receiver-bottom.png). Keep the disc wires short and twisted
together. Power the MCP6022 from 3V3, not from 5 V.

### Jar

![Jar wiring](schematics/jar.png)

1. Glue the disc to the inside of the glass lid. It stays dry there, so it needs no coating.
2. Fix the reed switch against the inside of the glass and mark the spot on the outside.
3. Put the leak sensor at the lowest point of the jar, and the electronics above it.
4. Add the ballast and the silica gel.

### Before the first power-on

1. Measure the step-up board's output with nothing connected to it. Connect the ESP32 only when it
   reads 5.0 to 5.2 V.
2. Keep the battery switch off whenever USB is plugged in. On many ESP32 boards `VIN` is joined to
   USB, and the two supplies would push against each other.
3. After power-on, check that `3V3` reads 3.3 V and that MCP6022 pins 1, 3, 5, 6 and 7 read about
   1.65 V.

Charge the battery with the jar open and the switch off, never inside the closed jar.

## Flash the firmware

1. Install [PlatformIO](https://platformio.org/) (the VS Code extension is easiest).
2. In `firmware/transmitter/src/main.cpp`, change the Wi-Fi password (`Password`, at least
   8 characters).
3. Open `firmware/transmitter/` as a project, connect the transmitter board and press Upload.
   Then do the same with `firmware/receiver/` and the receiver board.
4. Open the serial monitor at 115200 baud. Each board prints its firmware name at startup and
   again when you send `?`.

The platform is pinned to `espressif32@7.1.3`. Newer Arduino cores changed the API for the tone
generator (LEDC) and won't compile this code without changes.

On Windows, boards with a CP2102 USB chip need the
[Silicon Labs CP210x driver](https://www.silabs.com/software-and-tools/usb-to-uart-bridge-vcp-drivers).

## Use the firmware

### Connect

Power both boards. On your phone, join the Wi-Fi network **PiezoModem-TX** (password **piezo1234**
unless you changed it) and open **http://192.168.4.1/**. The phone may say the network has no
internet; stay connected.

### Calibrate

Calibration finds the two tones and the shortest tone length that work with your discs. Do it before
the first use, and again whenever you change the discs, the distance or the angle. It takes about
seven minutes, and both boards must be within Wi-Fi range of each other the whole time.

1. Place the disc and the jar the way you will use them.
2. Turn on the receiver's radio: hold a magnet at the reed switch for 3 seconds, or hold the BOOT
   button for 3 seconds. Once the boards have been calibrated, **Wake receiver (sound)** on the page
   does it too.
3. Press **Start calibration** and wait until both stages, the frequency sweep and the symbol
   timing, have passed.
4. The receiver goes back to listening within 15 seconds. To do it at once, press
   **Release receiver (radio off)**.

If the second stage fails, choose **Symbol timing only** and start again. Until both stages have
passed, the receiver doesn't listen and the transmitter doesn't send commands.

The results are saved in flash and survive a restart.

### Send commands

Under **Eyes**, press a command. Each one is sent as sound, and the receiver must be listening
(radio off) to hear it. The commands are: Wake up, Sleep, Look left, Look right, Blink, Happy,
Angry, Sleepy, Surprised, Sad, Confused, Where, Yes, No, and Wake in 5 s.

### Other tools on the page

- **Send test frames** sends random test messages. The receiver's LED blinks three times for each
  one it decodes.
- **Start link test** shows the Wi-Fi signal between the phone and the transmitter live, and can
  save it as CSV.

### Leak alarm

When the leak sensor gets wet, the eye switches to an alarm face and stays there until you restart
the receiver. Open the jar and turn off the battery.

### LEDs

| Board | LED | Meaning |
|---|---|---|
| Receiver | off, then three quick blinks | listening; a frame arrived |
| Receiver | one short blink per second | radio on, waiting for the phone |
| Receiver | fast blinking | calibration running |
| Receiver | two short blinks / one long flash | calibration passed / failed |
| Transmitter | steady | the receiver is connected |
| Transmitter | short blink per second | no receiver connected |
| Transmitter | fast blinking | calibration running |

### Receiver serial commands (115200 baud)

| Key | Action |
|---|---|
| `?` | print the firmware name and status |
| `c` | turn the radio on and wait for the phone (same as the magnet or BOOT) |
| `l` | back to listening, radio off |
| `1` / `2` / `3` | after `c`: start a frequency / timing / full calibration without the phone |
| `x` | cancel the running calibration |
| `n` | measure the background noise for 3 seconds |
| `e` then `a` to `o` | play one of the 15 eye commands without sound |
| `t` | display test: left eye red, right eye green |
| `w` | read the leak sensor once |

The transmitter checks its drive pins at startup (you hear a short click) and prints
`DRIVE_TEST=PASS` or `FAIL`. That checks the ESP32 side only, not the driver or the disc.

## License

MIT, see [LICENSE](LICENSE). You can use this for anything, including commercial projects, as
long as the copyright notice stays with the code. If you build something with it, I'd love a
link back to the video.
