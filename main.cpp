/*
 * picoOutRun - OutRun arcade port (Cannonball engine) for RP2350.
 *
 * Boots the pico_shared framework, finds the game data and runs Cannonball on
 * core0 from processPerFrame(). The engine glue lives in port/; this file wires
 * up the clocks, the settings menu, input, and the loading and error screens.
 *
 * Deliberately different from the sibling emulators, and it stays that way:
 *   - no ROM browser. menu() is never called; only the settings menu (SELECT +
 *     START, or SELECT alone without a game) is used.
 *   - a missing/unmountable SD card is NOT fatal on its own. Settings simply
 *     fall back to defaults - and if the game data has been flashed, which is
 *     the normal case, nothing else on the card is needed either.
 *
 * The game data comes from one of two places, tried in this order: the data
 * .uf2 in flash, or - as a failsafe - a raw OutRun romset in /roms/ORUN, packed
 * and decoded into PSRAM at boot. See port/outrun_data.h. When neither is
 * present the board shows an error screen that says what is missing.
 */

#include <cstdio>
#include <cstring>

#include "pico/stdlib.h"
#include "hardware/vreg.h"

#include "ff.h"
#include "tusb.h"

#include "FrensHelpers.h"
// pico-bootLoader attract mode may start this application when its set is on the card,
// on a board with PSRAM (bootloader builds only, see pico_shared/attract.h).
FRENS_ATTRACT_DIRS_PSRAM("/roms/ORUN");
#include "arcade_ui.h"
#include "gamepad.h"
#include "menu.h"
#include "menu_settings.h"
#include "nespad.h"
#include "settings.h"
#include "vumeter.h"
#include "wiipad.h"

#include "outrun_audio.hpp"
#include "outrun_data.h"
#include "outrun_pack.h"
#include "outrun_screen.hpp"
#include "glue.hpp"
#include "sdl2/input.hpp"

// ---------------------------------------------------------------------------
// Clocks.
//
// Cannonball runs single-core on core0. core1 is owned by the display driver
// (coreFB_main on PicoDVI, video_output_core1_run on HSTX), and on HSTX it also
// runs the sound chain from the driver's background task, so all the engine
// and render headroom has to come out of the core clock. These are the pairings
// pico_shared/FlashParams.cpp knows about.
// ---------------------------------------------------------------------------
#if !HSTX
#define OUTRUN_CLOCKFREQ_KHZ 324000
#define OUTRUN_MAX_CLOCKFREQ_KHZ 324000
#define OUTRUN_VOLTAGE VREG_VOLTAGE_1_30
#define OUTRUN_MAX_VOLTAGE VREG_VOLTAGE_1_30
#else
/* 384 MHz / 1.50 V on every HSTX board: 8 x 48 MHz, so USB runs from PLL_SYS and
 * PLL_USB is the 126 MHz HSTX clock (pico_shared setClocksAndStartStdio). The
 * limits allow 504 MHz / 1.70 V, as in pico_snesPlus, but that opt-in is not
 * offered here. This port only has the in-game menu, and pico_shared shows
 * Overclock there only when its visibility is 2 (menu.cpp skips MOPT_OVERCLOCK
 * when calledFromGame and the visibility is below 2). MOPT_OVERCLOCK is 0 below,
 * so the entry stays hidden.
 *
 * Should it ever be exposed: 504 MHz needs 1.70 V - snesPlus records that
 * 1.60-1.65 V hardfaults in heavy scenes - and its comment warns that 1.7 V
 * "CAN CAUSE DAMAGE", being above the RP2350's nominal core voltage. So it has
 * to stay a deliberate choice rather than the value everyone gets. */
#define OUTRUN_CLOCKFREQ_KHZ 384000
#define OUTRUN_VOLTAGE VREG_VOLTAGE_1_50
#define OUTRUN_MIN_CLOCKFREQ_KHZ 384000
#define OUTRUN_MIN_VOLTAGE VREG_VOLTAGE_1_50
#define OUTRUN_MAX_CLOCKFREQ_KHZ 504000
#define OUTRUN_MAX_VOLTAGE VREG_VOLTAGE_1_70
#endif

#ifndef OUTRUN_MIN_CLOCKFREQ_KHZ
#define OUTRUN_MIN_CLOCKFREQ_KHZ OUTRUN_CLOCKFREQ_KHZ
#define OUTRUN_MIN_VOLTAGE OUTRUN_VOLTAGE
#endif

static uint32_t CPUFreqKHz = OUTRUN_CLOCKFREQ_KHZ;

// OUTRUN_WIDTH / OUTRUN_HEIGHT / OUTRUN_YOFFSET, the framebuffer line accessor
// and the RGB packer all come from port/outrun_screen.hpp.

// Margins are a PicoDVI line-buffer concept and are forced to 0 when a
// framebuffer is in use; pass 0 explicitly so the intent is visible.
#define MARGINTOP 0
#define MARGINBOTTOM 0

// The raw romset failsafe on the SD card (see outrun_data_init()).
#define ROMDIR "/roms/ORUN"

// Must be a power of two - util::RingBuffer::setBuffer asserts it. 1024 is the
// framebuffer-path convention; 256 has caused intermittent startup deadlocks.
#define AUDIOBUFFERSIZE 1024

// ---------------------------------------------------------------------------
// Settings menu wiring.
//
// Positional, indexed by MenuSettingsIndex - append only, never reorder.
// 1 = shown, 0 = hidden, -1 = never shown. 0 and -1 differ only for Exit, Save/
// Restore state and Reset, which the in-game menu shows unless they are -1.
// Every entry is listed: C++ designated initializers may not skip members, so a
// gap is a compile error, not a zero.
// ---------------------------------------------------------------------------
int8_t g_settings_visibility_outrun[MOPT_COUNT] = {
    [MOPT_EXIT_GAME] = -1,               // nowhere to exit to: there is no ROM browser
    [MOPT_RESET_GAME] = 1,               // only while the game runs, see processPerFrame()
    [MOPT_REBOOT_TO_LOADER] = BOOTLOADER_BUILD, // bootloader builds only; Phase 2, not verified
    [MOPT_SAVE_RESTORE_STATE] = -1,      // no save states
    [MOPT_SCREENMODE] = 1,
    [MOPT_SCANLINES] = 0,               // covered by the screen modes below
    [MOPT_SCANLINE_TYPE] = HSTX,
    [MOPT_FPS_OVERLAY] = 1,
    [MOPT_AUDIO_ENABLE] = 0,            // settings.flags.audioEnabled is not wired to the engine
    [MOPT_FRAMESKIP] = 0,
    [MOPT_DISPLAY_MODE] =  HSTX && ENABLEDVI,
    [MOPT_EXTERNAL_AUDIO] = EXT_AUDIO_IS_ENABLED,
    [MOPT_FONT_COLOR] = 1,
    [MOPT_FONT_BACK_COLOR] = 1,
    [MOPT_FRUITJAM_VUMETER] = ENABLE_VU_METER,
    [MOPT_VOLUME_CONTROL] = FRENS_VOLUME_CONTROL,
    [MOPT_DMG_PALETTE] = 0,             // Game Boy
    [MOPT_BORDER_MODE] = 0,             // Game Boy
    [MOPT_RAPID_FIRE_ON_A] = 0,
    [MOPT_RAPID_FIRE_ON_B] = 0,
    [MOPT_AUTO_INSERT_FDS_DISK_A] = 0,  // Famicom Disk System
    [MOPT_AUTO_SWAP_FDS_DISK] = 0,      // Famicom Disk System
    [MOPT_FDS_DISK_SWAP] = 0,           // Famicom Disk System
    [MOPT_OVERCLOCK] =  0,              // 2 would offer it in-game; kept off, see the clock notes above
    [MOPT_FM_AUDIO] = 0,                // Master System YM2413
    [MOPT_ENTER_BOOTSEL_MODE] = 1,
    [MOPT_CONTROLLER_TEST] = 1,
    [MOPT_RECENT_GAMES] = 0,            // ROM browser only
    [MOPT_USB_DRIVE_MODE] = 0,          // shown regardless: FRENS_FORCE_USB_MSC_IN_SETTINGS in CMakeLists.txt
    [MOPT_CASSETTE] = 0,                // TI-99/4A
    [MOPT_DISK] = 0,                    // TI-99/4A
    [MOPT_SERIAL_KEYBOARD] = 0,         // TI-99/4A
    [MOPT_SPRITE_LIMIT] = 0,            // NES
    [MOPT_MENU_OVERSCAN] = 0,           // shown regardless: menu.cpp lists it below the menu colors
    [MOPT_GENESIS_PAD] = 0,             // Genesis
    [MOPT_NES_PALETTE] = 0,             // NES
    [MOPT_BUTTON_LAYOUT] = 0,
    [MOPT_TATE_MODE] = 0,               // the game is horizontal
    [MOPT_DISABLE_PSRAM] = 0,           // the game needs it
    [MOPT_DATE_TIME] = 0,               // ROM browser only
    [MOPT_TEAR_FREE] = 0,
    [MOPT_REBOOT] = 0,                  // shown regardless
    [MOPT_BOX_ART] = 0,                 // ROM browser only
    [MOPT_MENU_TUNE] = 1,               // no ROM browser that offers it
};

const uint8_t g_available_screen_modes_outrun[] = {
    1, // SCANLINE_8_7
    1, // NOSCANLINE_8_7
    1, // SCANLINE_1_1
    1, // NOSCANLINE_1_1
};

// Eight SMPTE-ish bars over the 224 active lines, with the 8-line letterbox
// left black, so geometry, colour order and the active area are all verifiable
// at a glance on a real display. Reached only from draw_tile_page below, when a
// region it wanted turns out to be empty; a board with no game data at all gets
// draw_error_screen(), which explains itself.
static void draw_test_pattern(void)
{
    static const uint8_t bars[8][3] = {
        {255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
        {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {0, 0, 0},
    };

    for (int y = 0; y < SCREENHEIGHT; y++)
    {
        uint16_t *dst = outrun_fb_line(y);
        bool active = (y >= OUTRUN_YOFFSET) && (y < OUTRUN_YOFFSET + OUTRUN_HEIGHT);
        for (int x = 0; x < SCREENWIDTH; x++)
        {
            if (!active)
            {
                dst[x] = 0;
                continue;
            }
            const uint8_t *c = bars[(x * 8) / SCREENWIDTH];
            dst[x] = outrun_rgb(c[0], c[1], c[2]);
        }
    }
}

// Fallback tile viewer, shown when outrun_engine_init() fails; LEFT/RIGHT page
// through the tiles.
//
// Draws a page of decoded OutRun tiles straight out of the data image, wherever
// it lives. Each uint32 is one 8-pixel row at 4bpp, leftmost pixel in the
// HIGHEST nibble (hwtiles::init builds it with `val = (val << 4) | pix`), and a
// tile is 8 consecutive words.
//
// The real palette lives in OutRun's palette RAM, which the game fills at
// runtime and no ROM contains, so this uses a synthetic ramp over the 3bpp tile
// values. The point is not correct colour - it is that recognisable arcade
// artwork appearing on screen proves the whole chain: the packer decoded
// correctly, the image landed where it was meant to, and reads from it work.
// That makes it a free acceptance test for the SD path too - recognisable tiles
// mean the on-device decoders ran correctly in PSRAM.
static void draw_tile_page(uint32_t first_tile)
{
    uint32_t size = 0;
    const uint32_t *tiles = (const uint32_t *)outrun_data_region(OUTRUN_REGION_TILES, &size);
    if (!tiles)
    {
        draw_test_pattern();
        return;
    }
    const uint32_t words = size / 4;

    static const uint8_t ramp[8][3] = {
        {0, 0, 0},       {64, 64, 96},    {128, 128, 160}, {192, 192, 224},
        {224, 160, 96},  {224, 96, 96},   {96, 192, 224},  {255, 255, 255},
    };
    uint16_t pal[16];
    for (int i = 0; i < 16; i++)
    {
        const uint8_t *c = ramp[i & 7];
        pal[i] = outrun_rgb(c[0], c[1], c[2]);
    }

    const int cols = SCREENWIDTH / 8;    // 40
    const int rows = OUTRUN_HEIGHT / 8;  // 28

    for (int y = 0; y < SCREENHEIGHT; y++)
    {
        uint16_t *dst = outrun_fb_line(y);
        int ty = y - OUTRUN_YOFFSET;
        if (ty < 0 || ty >= OUTRUN_HEIGHT)
        {
            memset(dst, 0, SCREENWIDTH * sizeof(uint16_t));
            continue;
        }
        for (int cx = 0; cx < cols; cx++)
        {
            uint32_t tile = first_tile + (uint32_t)(ty / 8) * cols + (uint32_t)cx;
            uint32_t idx = tile * 8 + (uint32_t)(ty & 7);
            uint32_t row = (idx < words) ? tiles[idx] : 0;
            for (int px = 0; px < 8; px++)
            {
                dst[cx * 8 + px] = pal[(row >> (4 * (7 - px))) & 0xF];
            }
        }
    }
    (void)rows;
}

// ---------------------------------------------------------------------------
// The loading and error screens, drawn before the engine starts: pico_shared's
// pages (arcade_ui.h), in the graphical menu's look. They fill the picture, of
// which the 8:7 modes show a part, so they stand in a 1:1 mode; main() applies
// the mode of the settings when the game starts.
// ---------------------------------------------------------------------------
#define PROGRAM "picoOutRun"

// Passed to outrun_data_init() and called as each ROM file is read and each
// region decoded, with the number of steps done.
static void loading_progress(int step, int steps, const char *what)
{
    (void)what; // the file or region: the error screen names the bad ones
    static bool painted = false;
    const ArcadeUi::Drawing d;
    if (!d)
        return;
    MenuGfx::Progress p = {"Building the game data", "OutRun", (uint32_t)step, (uint32_t)steps, false,
                           "from the ROM set on the SD card"};
    p.count = true;
    MenuGfx::drawProgress(p, !painted);
    painted = true;
}

// Says what is wrong and what to do about it: the reason in rows 3 to 11, the
// remedy below.
static const char NO_DATA_MORE[] = ", with USB drive mode"; // after "SELECT Settings"
static void draw_error_screen(void)
{
    char buf[48];
    int row = 3;

    ArcadeUi::page(PROGRAM);
    ArcadeUi::settingsLine(NO_DATA_MORE);

    switch (outrun_data_error())
    {
    case OUTRUN_DATA_ERR_NO_PSRAM:
        ArcadeUi::text(1, row++, "This board has no PSRAM.", MenuGfx::WARN);
        ArcadeUi::text(1, row++, "picoOutRun cannot run on it.", MenuGfx::TEXT);
        break;

    case OUTRUN_DATA_ERR_NO_SD:
        ArcadeUi::text(1, row++, "No game data, no SD card.", MenuGfx::WARN);
        break;

    case OUTRUN_DATA_ERR_NO_ROMS:
        ArcadeUi::text(1, row++, "No game data.", MenuGfx::WARN);
        row++;
        ArcadeUi::text(1, row++, "No OutRun ROM files were found in", MenuGfx::TEXT);
        snprintf(buf, sizeof(buf), "  %s", outrun_data_romdir());
        ArcadeUi::text(1, row++, buf, MenuGfx::FOLDER);
        break;

    case OUTRUN_DATA_ERR_MISSING:
        ArcadeUi::text(1, row++, "Incomplete romset.", MenuGfx::WARN);
        row++;
        snprintf(buf, sizeof(buf), "%d of %d ROM files missing:", outrun_data_bad_file_count(),
                 OUTRUN_PACK_FILE_COUNT);
        ArcadeUi::text(1, row++, buf, MenuGfx::TEXT);
        for (int i = 0; i < OUTRUN_DATA_MAX_BAD_FILES && outrun_data_bad_file(i); i++)
        {
            snprintf(buf, sizeof(buf), "  %s", outrun_data_bad_file(i));
            ArcadeUi::text(1, row++, buf, MenuGfx::FOLDER);
        }
        if (outrun_data_bad_file_count() > OUTRUN_DATA_MAX_BAD_FILES)
        {
            snprintf(buf, sizeof(buf), "  ...and %d more",
                     outrun_data_bad_file_count() - OUTRUN_DATA_MAX_BAD_FILES);
            ArcadeUi::text(1, row++, buf, MenuGfx::TEXT);
        }
        break;

    case OUTRUN_DATA_ERR_BAD_CRC:
        ArcadeUi::text(1, row++, "Wrong or corrupt ROMs.", MenuGfx::WARN);
        row++;
        ArcadeUi::text(1, row++, "Checksum failed on:", MenuGfx::TEXT);
        for (int i = 0; i < OUTRUN_DATA_MAX_BAD_FILES && outrun_data_bad_file(i); i++)
        {
            snprintf(buf, sizeof(buf), "  %s", outrun_data_bad_file(i));
            ArcadeUi::text(1, row++, buf, MenuGfx::FOLDER);
        }
        ArcadeUi::text(1, row++, "Use the MAME \"outrun\"", MenuGfx::TEXT);
        ArcadeUi::text(1, row++, "revision B parent set.", MenuGfx::TEXT);
        break;

    case OUTRUN_DATA_ERR_READ:
        ArcadeUi::text(1, row++, "SD card read error.", MenuGfx::WARN);
        row++;
        snprintf(buf, sizeof(buf), "FatFs error %d on:", outrun_data_error_detail());
        ArcadeUi::text(1, row++, buf, MenuGfx::TEXT);
        if (outrun_data_bad_file(0))
        {
            snprintf(buf, sizeof(buf), "  %s", outrun_data_bad_file(0));
            ArcadeUi::text(1, row++, buf, MenuGfx::FOLDER);
        }
        ArcadeUi::text(1, row++, "Reseat the card and reset.", MenuGfx::TEXT);
        break;

    case OUTRUN_DATA_ERR_NO_MEMORY:
        ArcadeUi::text(1, row++, "Not enough free PSRAM to", MenuGfx::WARN);
        ArcadeUi::text(1, row++, "build the game data here.", MenuGfx::WARN);
        row++;
        snprintf(buf, sizeof(buf), "%d KB short.", outrun_data_error_detail());
        ArcadeUi::text(1, row++, buf, MenuGfx::TEXT);
        break;

    default:
        ArcadeUi::text(1, row++, "No game data.", MenuGfx::WARN);
        break;
    }

    /* The remedies. Both routes need the user's own romset, which is never
     * shipped with the port. */
    row = 13;
    ArcadeUi::text(1, row++, "Supply the OutRun rev B", MenuGfx::TEXT);
    ArcadeUi::text(1, row++, "romset yourself, either by:", MenuGfx::TEXT);
    row++;
    ArcadeUi::text(1, row++, "1) copying the ROM files,", MenuGfx::TEXT);
    ArcadeUi::text(1, row++, "   unzipped, to /roms/ORUN", MenuGfx::TEXT);
    ArcadeUi::text(1, row++, "   on the SD card, or", MenuGfx::TEXT);
    ArcadeUi::text(1, row++, "2) building outrun-data.uf2", MenuGfx::TEXT);
    ArcadeUi::text(1, row++, "   with tools/mkoutrundata.sh", MenuGfx::TEXT);
    ArcadeUi::text(1, row++, "   and flashing it.", MenuGfx::TEXT);
}

// ---------------------------------------------------------------------------
// Once per frame: pacing, headphone detect, VU meter, input and the settings
// menu, then one engine tick - or, without the engine, the tile viewer or the
// error screen.
// ---------------------------------------------------------------------------
static bool showSettings = false;
static uint32_t tilePage = 0;
static bool haveData = false;
static bool engineRunning = false;

#define TILES_PER_PAGE ((SCREENWIDTH / 8) * (OUTRUN_HEIGHT / 8)) // 40 x 28

// One GPIO port's pad in io::GamePadState button bits, so a pad in a DE-9
// port drives the same bits as the USB pad with the same buttons on it.
// n is that port's nespad_states_ext[], in SNES serial order: bits 2-7
// (Select, Start, dpad) mean the same on both pad shapes, bits 0-1 do not -
// A/B on a NES pad, B/Y on a SNES pad - so the pad type decides.
//
// The type is read as "SNES or not", never as "NES or not". Only an original
// NES pad announces itself every frame (its 4021's serial input is grounded,
// so the trailing ID nibble reads as all ones); clone and aftermarket pads
// idle that line high and come back as UNKNOWN, bit for bit indistinguishable
// from an idle SNES pad. Testing for NES therefore sent those clones down the
// SNES branch, where their A lands on io B (brake) and their B on io Y
// (nothing) - no accelerator at all, while the settings menu stayed usable
// because menu.cpp's nespadMenuBits() already asks the question this way.
// Bits 8-11 are SNES A/X/L/R and a two-button pad can never set them, so a
// port only becomes SNES by proving it (nespad_decode() latches it until a NES
// ID nibble clears it again). Same rule in pico-infonesPlus's nespadGameBits()
// and pico-duke3D's padIsNes().
static uint32_t nespadGameBits(uint16_t n, uint8_t type)
{
    typedef io::GamePadState::Button B;
    uint32_t b = 0;
    if (n & (1u << 2)) b |= B::SELECT;
    if (n & (1u << 3)) b |= B::START;
    if (n & (1u << 4)) b |= B::UP;
    if (n & (1u << 5)) b |= B::DOWN;
    if (n & (1u << 6)) b |= B::LEFT;
    if (n & (1u << 7)) b |= B::RIGHT;
    if (type != NESPAD_TYPE_SNES)
    {
        if (n & (1u << 0)) b |= B::A;
        if (n & (1u << 1)) b |= B::B;
    }
    else
    {
        if (n & (1u << 0)) b |= B::B;
        if (n & (1u << 1)) b |= B::Y;
        if (n & (1u << 8)) b |= B::A;
        if (n & (1u << 9)) b |= B::X;
    }
    return b;
}

// Merge every pad source into one. Returns pico_shared's io::GamePadState
// button bits. wii is wiipad_read()'s mask, whose bits already carry the
// printed labels.
//
// OutRun has one car, so every source drives it: both DE-9 ports are OR-ed in,
// the way the ROM browser has always merged them, and a pad in either port
// plays. The two ports are translated separately because they can hold
// different pad shapes.
static uint32_t readPads(uint16_t wii)
{
    typedef io::GamePadState::Button B;
    uint32_t b = 0;
    auto &gp = io::getCurrentGamePadState(0);
    if (gp.connected)
    {
        b |= gp.buttons;
    }
#if NES_PIN_CLK != -1
    b |= nespadGameBits(nespad_states_ext[0], nespad_padtype[0]);
#endif
#if NES_PIN_CLK_1 != -1
    b |= nespadGameBits(nespad_states_ext[1], nespad_padtype[1]);
#endif
    if (wii & (1u << 0)) b |= B::A;
    if (wii & (1u << 1)) b |= B::B;
    if (wii & (1u << 2)) b |= B::SELECT;
    if (wii & (1u << 3)) b |= B::START;
    if (wii & (1u << 4)) b |= B::UP;
    if (wii & (1u << 5)) b |= B::DOWN;
    if (wii & (1u << 6)) b |= B::LEFT;
    if (wii & (1u << 7)) b |= B::RIGHT;
    if (wii & (1u << 8)) b |= B::X;
    if (wii & (1u << 9)) b |= B::Y;
    return b;
}

#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
// The Wii-extension pads (Wii Classic, NES/SNES Classic Mini) answer a poll that
// follows the previous one too closely with garbage that wiipad_read() turns
// into every button held - SELECT + START included, so the settings menu opens
// by itself, and again right after it is closed. pico_shared's rule for this
// is "wiipad_read() once per frame" (pico_shared 1624685).
//
// Once per processPerFrame() is not enough here. An engine frame that overruns
// makes hstx_paceFrame() return at once, and at 30 fps the next frame does no
// engine work at all, so two polls can land a fraction of a millisecond apart.
// Hold the last answer instead of polling again within WII_MIN_POLL_US. Same
// 10 ms as pico-doom's doom_wiipad_read(); the normal 16.7 ms cadence never
// hits it.
static constexpr uint64_t WII_MIN_POLL_US = 10000;
static uint64_t wiiLastPollUs = 0;

static uint16_t readWiiPad(void)
{
    static uint16_t last = 0;
    uint64_t now = Frens::time_us();
    if (now - wiiLastPollUs < WII_MIN_POLL_US)
    {
        return last;
    }
    wiiLastPollUs = now;
    last = wiipad_read();
    return last;
}
#endif

static void processPerFrame(void)
{
    Frens::PaceFrames60fps(false);

    /* Polls the TLV320 headphone detect and records the state that
     * port/audio.cpp routes on. Do not poll EXT_AUDIO_POLL_HEADPHONE() again
     * after it: that consumes a pending event without recording it, and the
     * audio would stay on the wrong sink until the next plug event. */
    Frens::pollHeadPhoneJack();

#if ENABLE_VU_METER
    // Fruit Jam Button 2 toggles the VU meter, as in the sibling emulators.
    if (isVUMeterToggleButtonPressed())
    {
        settings.flags.enableVUMeter = !settings.flags.enableVUMeter;
        FrensSettings::savesettings();
        turnOffAllLeds();
    }
#endif
    outrun_audio_vu_feed(); // core0 only - see port/audio.cpp

    nespad_read_start();
    uint32_t frame = Frens::Video::frameCount();
    Frens::blinkLed((frame >> 5) & 1);
    nespad_read_finish();

    tuh_task();
    uint16_t wii = 0;
#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
    wii = readWiiPad(); // boards without the Wii port do not link wiipad at all
#endif

    static uint32_t prevButtons = 0;
    uint32_t buttons = readPads(wii);
    uint32_t pressed = buttons & ~prevButtons;
    prevButtons = buttons;

    if (engineRunning)
    {
        typedef io::GamePadState::Button B;
        input.set_button(Input::LEFT, buttons & B::LEFT);
        input.set_button(Input::RIGHT, buttons & B::RIGHT);
        input.set_button(Input::UP, buttons & B::UP);
        input.set_button(Input::DOWN, buttons & B::DOWN);
        input.set_button(Input::ACCEL, buttons & B::A);
        input.set_button(Input::BRAKE, buttons & B::B);
        input.set_button(Input::GEAR1, buttons & (B::X | B::SELECT)); // SELECT: NES pads have no X
        input.set_button(Input::START, buttons & B::START);
        input.set_button(Input::COIN, buttons & B::SELECT);

        // Analog steering when the pad has a stick; axis[0] is 0x80-centred,
        // which is exactly the range the engine expects in a_wheel.
        auto &gp = io::getCurrentGamePadState(0);
        input.analog = gp.connected ? 1 : 0;
        if (input.analog)
        {
            input.a_wheel = gp.axis[0];
            input.a_accel = (buttons & B::A) ? 0xFF : 0;
            input.a_brake = (buttons & B::B) ? 0xFF : 0;
        }
    }

    /* SELECT + START opens the settings menu. This MUST come before the engine
     * tick below, which returns early: anything placed after it never runs
     * once the engine is going. */
    if ((buttons & io::GamePadState::Button::SELECT) && (buttons & io::GamePadState::Button::START))
    {
        showSettings = true;
    }

    /* Without a game, SELECT pressed and let go alone opens it as well, as in
     * the other emulators' lists. */
    static bool selectAlone = false;
    if (buttons == io::GamePadState::Button::SELECT)
    {
        if (pressed)
            selectAlone = true;
    }
    else
    {
        if (!engineRunning && selectAlone && !buttons)
            showSettings = true;
        selectAlone = false;
    }

    bool repaint = false;

    if (showSettings)
    {
        showSettings = false;

        /* Drop everything the engine thinks is held, or the car drives itself
         * while the menu is up and the combo re-triggers on the way out. */
        if (engineRunning)
        {
            input.init();
        }

        g_settings_visibility_outrun[MOPT_RESET_GAME] = engineRunning ? 1 : -1;
        outrun_audio_pause(true); // the menu writes its own sounds to the same output
        int rval = showSettingsMenu(true);
        prevButtons = ~0u; // held ones do not count
        selectAlone = false;
#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
        // The menu polls the pad itself, up to the frame it closed on.
        wiiLastPollUs = Frens::time_us();
#endif

        /* menu.cpp persists on its own, but only down the SAVE path - B backs
         * out as CANCEL and writes nothing. Write again here: `settings` only
         * ever holds committed values (the menu edits a `working` copy and
         * copies it over on SAVE), so this can never persist a cancelled edit,
         * and it means the file is written even if the menu took an exit path
         * that skips it. savesettings() logs its result, so a genuine SD
         * failure shows up on the UART rather than silently doing nothing. */
        FrensSettings::savesettings();

        // The menu can change screen mode; pico_shared needs this re-applied.
        scaleMode8_7_ = Frens::applyScreenMode(engineRunning ? settings.screenMode : ScreenMode::NOSCANLINE_1_1);

        if (engineRunning)
        {
            if (rval == 5) // Reset Game
            {
                outrun_engine_reset();
            }
            // The engine repaints the image on its next render, but not the
            // bands around it, where the frame rate is shown.
            outrun_blank_bands();
        }
        else
        {
            repaint = true;
        }
        /* Without game data there is nothing to return to. Reboot, so a romset
         * just copied onto the card in USB drive mode is picked up. */
        if ( !haveData) {
            printf("Rebooting due to missing data...\n");
            watchdog_reboot(0, 0, 0);
        }
        outrun_audio_pause(false);
    }

    if (engineRunning)
    {
        outrun_engine_tick();
        return;
    }
    if (!haveData)
        ArcadeUi::settingsLine(NO_DATA_MORE);

    if (haveData && (pressed & io::GamePadState::Button::RIGHT))
    {
        tilePage++;
        repaint = true;
    }
    if (haveData && (pressed & io::GamePadState::Button::LEFT) && tilePage > 0)
    {
        tilePage--;
        repaint = true;
    }

    if (repaint)
    {
        if (haveData)
        {
            printf("tile page %lu (tiles %lu..%lu)\n", (unsigned long)tilePage,
                   (unsigned long)(tilePage * TILES_PER_PAGE),
                   (unsigned long)((tilePage + 1) * TILES_PER_PAGE - 1));
            draw_tile_page(tilePage * TILES_PER_PAGE);
        }
        else
        {
            draw_error_screen();
        }
    }
}

int main()
{
    // Must be first: sets vreg, sys clock, the HSTX clock and stdio.
    vreg_voltage voltage = OUTRUN_VOLTAGE;
    Frens::setOverclockLimits(OUTRUN_MIN_CLOCKFREQ_KHZ, OUTRUN_MAX_CLOCKFREQ_KHZ,
                              OUTRUN_MIN_VOLTAGE, OUTRUN_MAX_VOLTAGE);

    /* A valid clock/voltage pair in flash params wins over the default. Nothing
     * in this port writes one - the Overclock entry is never offered, see the
     * clock notes at the top - so in practice this is the default. Kept in the
     * pico_snesPlus shape so exposing the entry later needs no change here. */
    Frens::FlashParams *flashParams = (Frens::FlashParams *)FLASHPARAM_ADDRESS;
    if (Frens::validateFlashParams(*flashParams))
    {
        CPUFreqKHz = flashParams->cpuFreqKHz;
        voltage = flashParams->voltage;
    }

    Frens::setClocksAndStartStdio(CPUFreqKHz, voltage);

    printf("\npicoOutRun %s (%s %s)\n", SWVERSION, __DATE__, __TIME__);
    printf("HW_CONFIG=%d  HSTX=%d  clk_sys=%lu kHz\n", HW_CONFIG, HSTX, CPUFreqKHz);

    FrensSettings::initSettings(FrensSettings::ARCADE);

    // No ROM is ever selected: the game data comes from outrun_data_init()
    // below. initAll() only looks at this buffer on the ROM browser's
    // watchdog-reboot path, which this port never takes.
    char dummyRom[FF_MAX_LFN];
    dummyRom[0] = 0;
   
    // useFrameBuffer MUST be true. Passing false silently disables
    // framebuffer-direct drawing on the RP2350 PicoDVI path.
    bool sdOk = Frens::initAll(dummyRom, CPUFreqKHz, MARGINTOP, MARGINBOTTOM,
                               AUDIOBUFFERSIZE, false, true);
  
    if (!sdOk)
    {
        // Not fatal: settings fall back to defaults, and with the data image
        // flashed nothing else on the card is needed. Without it,
        // outrun_data_init() reports the missing card on the error screen.
        printf("No SD card - continuing with default settings.\n");
    }
    else
    {
        /* loadsettings() inside initAll validates settings.currentDir and
         * resets EVERY setting if that directory is missing:
         *
         *     Read 280 bytes from /settings_ARC.dat
         *     Directory /roms/arcade does not exist
         *     Resetting settings
         *
         * currentDir is a ROM-browser concept, and this port has no ROM
         * browser, so nothing would ever create it and saved settings would
         * be discarded on every boot. Create it and load again - the second
         * pass passes the check and applies what was saved.
         *
         * Done here rather than in pico_shared because the directory check is
         * correct for the emulators; it is this port that is unusual. */
        f_mkdir("/roms");
        f_mkdir("/roms/arcade"); // FR_EXIST on later boots, which is fine
        f_mkdir(ROMDIR);         // made too, so the user sees where the romset goes
        FrensSettings::loadsettings();
    }
    /* No filebrowser in this port. All arcade games share /settings_ARC.dat
     * and with it currentDir; keep it at /roms/arcade, which every arcade game
     * creates. The romset folder is passed to outrun_data_init() directly. */
    strcpy(settings.currentDir, "/roms/arcade");
    g_settings_visibility = g_settings_visibility_outrun;
    g_available_screen_modes = g_available_screen_modes_outrun;
    // The splash screen and the pages; the game's mode follows when it starts.
    scaleMode8_7_ = Frens::applyScreenMode(ScreenMode::NOSCANLINE_1_1);
    // The saved volume, on the DAC or the PWM output (initAll() sets it as well).
    Frens::setVolume(settings.volumeLevel);

    /* Flash first, then the romset on the SD card. This is the right point in
     * the sequence: initAll has brought up PSRAM, the SD card and the display,
     * so the splash, progress and error screens can be drawn from here on. */
    ArcadeUi::splash(); // it stays until the game or a page takes its place
    haveData = outrun_data_init(ROMDIR, sdOk, loading_progress);
    if (haveData)
    {
        printf("Game data OK at %p (%s) - starting the engine.\n",
               (const void *)outrun_data_base(),
               outrun_data_source() == OUTRUN_DATA_SOURCE_FLASH ? "flash"
                                                                : "PSRAM, built from the SD card");
        Frens::dumpHeapStats("before engine init");
        engineRunning = outrun_engine_init();
        if (engineRunning)
        {
            // black first: the splash screen would show in the game's mode
            for (int y = 0; y < SCREENHEIGHT; y++)
                memset(outrun_fb_line(y), 0, SCREENWIDTH * sizeof(uint16_t));
            scaleMode8_7_ = Frens::applyScreenMode(settings.screenMode);
        }
        Frens::dumpHeapStats("after engine init");
        if (!engineRunning)
        {
            // Fall back to the tile viewer so the board still shows something
            // useful, and say why over UART.
            printf("Engine init failed - falling back to the tile viewer.\n");
            draw_tile_page(0);
        }
    }
    else
    {
        printf("[data] no game data (error %d, detail %d) - showing the error screen\n",
               (int)outrun_data_error(), outrun_data_error_detail());
        draw_error_screen();
    }

    Frens::PaceFrames60fps(true);
    while (true)
    {
        processPerFrame();
    }
}
