# pico-outRun

**v0.9** adds a graphical menu, with settings that open over the running game, three color themes and a splash screen with a tune.

pico-outrun is a port of the arcade game OutRun to RP2350 boards with PSRAM, based on the
Cannonball engine.
Besides HDMI, LCD screens are supported, starting with the Fruit Jam Touch Deck.

# Changelog

## v0.9

<img src="https://github.com/PicoPlus-devel/pico-outrun/raw/main/docs/screenshots/graphical-menu.png" alt="The splash screen, the settings over a running game, the settings of the menu and a message about the game files">

- **Settings.** The settings open in a panel, and the game stays visible behind it. The controller test and USB drive mode have a new look as well, and *System info* shows the version, the board and the free space. Changes are saved when the settings are closed.
- **Select button.** When the game data is not on the SD card, Select now opens the settings, where you find USB drive mode. During the game, Select+Start still opens them.
- **Themes.** Choose Dark, Light or NES grey with *Theme* in the settings menu.
- **Splash screen.** A new splash screen, with a game playing on the arcade cabinet, a short 8-bit tune and a small firework. *Startup tune* in the settings menu turns it off.
- **Button clicks.** With *Button clicks* in the settings menu, a short click is heard when a button is pressed in the settings. It is off by default.
- **Sound.** The music and the engine now stop while the settings are open and continue afterwards. The button clicks and the tune of *Volume* can then be heard.
- **Frame rate.** The numbers are easier to read, and no part of them stays on the screen after changing the screen mode or switching them off.
- **Loading.** The screens shown while the game data is prepared, or when it is missing, have a new look.
- **SD card.** When the board was reset while it read the SD card, the card was sometimes not found until the next reset.

See [Graphical menu](https://github.com/PicoPlus-devel/pico-outrun#graphical-menu).

## v0.8

- **Adafruit Fruit Jam Touch Deck.** The game now runs on an Adafruit Fruit Jam with the [Fruit Jam Touch Deck 2.8"](https://www.adafruit.com/product/6562) display instead of a monitor, with sound from the speaker or the headphone jack of the Fruit Jam. See [Fruit Jam Touch Deck](https://github.com/PicoPlus-devel/pico-outrun#fruit-jam-touch-deck) in the readme.
- **USB controllers.** A USB controller that briefly stopped responding stayed unresponsive until it was plugged in again. It now recovers by itself.
- **Volume.** *Fruit Jam Volume Control* in the settings menu is now called *Volume* and also sets the level of the Feather RP2350 with the TLV320DAC3100 and the audio jack of the Olimex RP2040-PICO-PC. A short tune plays while it is selected, so you can hear the level.
- Includes the changes of v0.7_bl (see [HISTORY.md](https://github.com/PicoPlus-devel/pico-outrun/blob/main/HISTORY.md)), which so far were only in pico-bootLoader's SD-card archive.

## previous changes

See [HISTORY.md](https://github.com/PicoPlus-devel/pico-outrun/blob/main/HISTORY.md)

## Supported boards

| Board | File |
| --- | --- |
| Adafruit Fruit Jam | `picoOutRun_AdafruitFruitJam_arm_piousb.uf2` |
| Adafruit Fruit Jam with the Fruit Jam Touch Deck | `picoOutRun_AdafruitFruitJamTouchDeck_arm_piousb.uf2` |
| Pimoroni Pico Plus 2 with Adafruit DVI and microSD breakouts, or on the PicoNES PCB (v2.6 or v2.8) | `picoOutRun_AdafruitDVISD_pico2_arm.uf2` |
| Murmulator M2 | `picoOutRun_MurmulatorM2_arm.uf2` |
| Adafruit Feather RP2350 with HSTX port and TLV320DAC3100 | `picoOutRun_AdafruitFeatherRP2350_TLV320DAC3100_arm_piousb.uf2` |
| Olimex RP2040-PICO-PC with a Pico 2 compatible board that has 8 MB of PSRAM | `picoOutRun_OlimexPicoPC_arm.uf2` |
| Pico Computer 3 | `picoOutRun_PicoComputer3_arm.uf2` |
| PCB for the Waveshare RP2350-PiZero, with an 8 MB PSRAM chip soldered onto the RP2350-PiZero | `picoOutRun_WaveShareRP2350PiZeroLiuPCB_arm_piousb.uf2` |

A board with 8 MB of PSRAM is required. A plain Raspberry Pi Pico 2 does not work.

## Game data

The OutRun ROMs are copyright SEGA and are not included. You need the MAME `outrun`
(revision B) ROM set, unzipped. There are two ways to use it:

- Copy the ROM files to `/roms/ORUN` on the SD card. The board then prepares the game data
  itself on every start, which takes a few seconds.
- Or convert them on a PC into `outrun-data.uf2` and flash that once, next to the
  application. The game then starts immediately and no SD card is needed.

See the README for details.

## Controls

USB gamepads and keyboards, NES and SNES controllers, and Wii Classic controllers are
supported. SELECT + START opens the settings menu, which also offers USB drive mode for
copying the ROM files onto the SD card without taking it out of the board.

## Known limitations

- The game speed still varies.
- Steering with an analog stick is not proportional; the stick works like the d-pad.
- High scores are not saved, and there are no save states.
