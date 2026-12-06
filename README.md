<p align="center">
  <img src="docs/logo.png" width="160" alt="Next SF-Box logo">
</p>

<h1 align="center">Next SF-Box</h1>

<p align="center">
  A bare metal Super Nintendo emulator for the Raspberry Pi.<br>
  No Linux underneath: the Pi boots straight into your games.
</p>

---

Next SF-Box runs [Snes9x 1.63](https://github.com/snes9xgit/snes9x) directly
on the hardware, through its **libretro** interface, with
[Circle](https://github.com/rsta2/circle) and
[circle-stdlib](https://github.com/smuehlst/circle-stdlib). It shares its
base with Advice OS: video through the GPU, sound on its own CPU core, and a
complete power-off.

- A home screen in the style of a mini console, with box art, folders and
  the media from your scraper (`gamelist.xml`).
- An in-game menu: save states, button setup, display, per-game options.
- USB gamepads, with buttons you can remap for 2 players.
- `.zip` support, cartridge saves (SRAM), PAL and NTSC.
- Runs alone on the SD card, or next to other systems with
  [emuBoot](#with-emuboot).

### Made for the VideoCore IV

Next SF-Box is designed for the Raspberry Pi models that are built around
the **VideoCore IV** GPU and use it fully: Pi 1, Zero, Zero W, Pi 2, Pi 3,
3+ and Zero 2 W. Video goes straight through the VideoCore IV (scaling,
filters, vertical sync), with no Linux driver in between. The Pi 4 and Pi 5
use a different GPU (VideoCore VI and VII) and are not supported.

### Predictable emulation, low input lag

Like Advice OS, Next SF-Box is designed to reduce the chances of random
emulator behaviour and of input lag. There is no operating system in the
background: no services, no scheduler, nothing that can steal time from the
emulator at the wrong moment. Each job has its own place:

- the emulator runs on core 0, paced by the screen's vertical sync, so
  every frame takes the same path;
- sound is mixed on core 1, so a busy frame doesn't cause crackling;
- box art is read and decoded on cores 2 and 3, away from the emulator;
- gamepads are read during each emulated frame, right when the game asks
  for them, and the picture goes to the screen at the next vertical sync.

## Screenshots

| | |
|---|---|
| ![Boot screen](docs/splash.jpg) | ![Home screen](docs/home.jpg) |
| Boot screen | Home screen, with Skraper media |
| ![Folders](docs/home-folder.jpg) | ![Top icons](docs/home-icons.jpg) |
| Folders come first | Top icons: emulator menu, restart, power off |
| ![Emulator menu](docs/menu.jpg) | ![Display and sound](docs/menu-display.jpg) |
| In-game menu (Select + Start) | Display & sound |
| ![Game settings](docs/menu-game.jpg) | ![Button setup](docs/menu-buttons.jpg) |
| Per-game settings | Button setup |

*The games in these screenshots are fictional, made up for this page. The
screenshots come from the PC test bench, which runs the same interface code.*

## Building

Requirements (Debian or Ubuntu):

```sh
sudo apt install gcc-arm-none-eabi make git texinfo
```

```sh
git clone <repository-url>    # no --recursive: setup.sh only fetches what it needs
cd next-sf-box
./setup.sh                    # asks for the action, the Pi model and the folder
./setup.sh -m 3               # or directly: Pi 3
./setup.sh -h                 # all options
```

The options are the same as for Advice OS (`-m`, `-a`, `-b`, `-c`, `-d`, `-o`,
plus `-e` for emuBoot). The result is a `NextSFBox/` folder, ready to copy to
the root of a FAT32 SD card. It contains the contents of `boot/`, the
kernel, `frontend/` (font, backgrounds, icons) and `roms/snes/`. Settings go
to `nextsfbox/config.cfg`, which is created automatically. Saves stay next
to the games.

| Kernel | Models | Note |
|---|---|---|
| `kernel8-32.img` | Pi 3, 3+, Zero 2 W | main target |
| `kernel7.img` | Pi 2 | tight for demanding games |
| `kernel.img` | Pi 1, Zero, Zero W | builds, but Snes9x 1.63 is too slow there |

The Pi boot files (`bootcode.bin`, `start.elf`, `fixup.dat`) go in `boot/`.
They come from the
[raspberrypi/firmware](https://github.com/raspberrypi/firmware) repository.

## Using it

Games go in `roms/snes/`, and subfolders are allowed. Supported files are
`.sfc`, `.smc`, `.fig`, `.swc`, `.bs`, `.st`, and `.zip`. For a `.zip`, the
first SNES game in the archive is loaded. Stored and deflated archives both
work; encrypted ones don't.

| Where | Button | Action |
|---|---|---|
| Home | Left / Right | Choose a game or folder (hold to scroll) |
| | A or Start | Open the folder / start the game |
| | B | Parent folder |
| | L / R | Jump 5 games forward / back |
| | Up | Top icons: Left / Right to choose, A to confirm, Down or B to go back to the games |
| Top icons | Gear | Emulator menu (without a game) |
| | Circular arrow | Restart (A to confirm, B to cancel) |
| | Power button | Power off (A to confirm, B to cancel) |
| In game | Select + Start, or Guide / PS / Home | Menu (game paused) |
| Menu | Up / Down | Choose |
| | Left / Right | Change a value (slot, filter, aspect ratio) |
| | A, Start (or Right on a row without a value) | Confirm |
| | B (or Left on a row without a value) | Go back one level: button screen -> menu -> game / home |

Like on the mini consoles, the home screen only shows the main controls in
its bottom bar. This table lists all of them.

In the menu, the D-pad works everywhere. So even if a gamepad is badly
recognized (A, B or Start in the wrong place), you can still remap it.

### Emulator menu

| Entry | Action |
|---|---|
| Resume (*Back* without a game) | Back to the game (or to the home screen) |
| Save state | Slots 1 to 10: `<game>.st0` to `<game>.st9`, next to the game |
| Load state | Loads the chosen slot and resumes the game |
| Player 1 / 2 buttons | One row per SNES button; *Default layout* |
| Display & sound | Filter, aspect ratio, audio interpolation (for every game) |
| Game settings | Overclock, Super FX, flickering, hires blend, region, cropping (per game) |
| Reset game | Like the console's Reset button |
| Quit game | Writes the SRAM and goes back home |

The gear on the home screen opens the same menu without a game. Rows that
need a game are greyed out and skipped.

**Display & sound** (saved in `config.cfg`):

| Setting | Values |
|---|---|
| Filter | Sharp (integer), sharp-bilinear, smooth |
| Aspect ratio | 4:3 (CRT TV), 8:7 (square pixels), full screen |
| Audio interpolation | Gaussian (like the console, a bit muffled), Cubic, Sinc (clearer), Linear, None (bright, a bit metallic) |

**Game settings** (saved in `<game>.cfg` next to the game, only when
different from the defaults):

| Setting | Values |
|---|---|
| CPU overclock | Off, Light, Compatible, Max (*unsafe*): removes the original slowdowns (Gradius III, Super R-Type...) |
| SuperFX clock | 50% to 500% (Star Fox, Yoshi's Island...); below 100% lightens the load on the Pi |
| Reduce flickering | Lifts the per-line sprite limit (less flicker in beat'em ups and shoot'em ups) |
| Hires blend | Off, Merge, Blur: blends the columns of the high resolution mode (Kirby's Dream Land 3, Jurassic Park) |
| Region | Auto, NTSC (60 Hz), PAL (50 Hz); the game restarts when you leave the screen |
| Crop top | Off, 4 to 48 lines: removes the black band at the top of some games |
| Crop bottom | Off, 4 to 48 lines |
| Crop left/right | Off, 8 pixels on each side (the black column many games leave on the left) |

Everything applies right away, except the region. If an overclock makes a
game crash, set it back to *Off*. A PAL game keeps its real speed on a 60 Hz
screen (one frame in six is shown twice). Many European games also run fine
at 60 Hz in *NTSC*.

The console's sound (32,040 Hz) is resampled to 48 kHz with a 16-tap
windowed sinc filter, so the treble doesn't crackle.

### Buttons

To remap a button, choose its row with the D-pad and press any button (or
Right). The row shows "press a button...", then press the button you want.
It replaces the old one right away. If you press nothing for 5 seconds, the
current setup is kept. Left or *Back* goes back. Buttons are read straight
from the gamepad, so this works even when the current setup is wrong. The
D-pad always stays the D-pad.

Buttons are named by their position, as on the SNES pad: B at the bottom, A
on the right, Y on the left, X at the top. On an Xbox pad, that's A, B, X, Y.
On a PlayStation pad, that's cross, circle, square, triangle. The LT/RT
triggers also act as L/R.

Cartridge saves (SRAM) are written to `<game>.srm` next to the game when you
leave the game. Use *Quit game* before powering off. For a `.zip`, saves are
named after the archive.

## Scraped games: box art, screenshots and logos

The home screen shows the media written by a scraper, through the
**`gamelist.xml`** file that Skraper, EmulationStation, Batocera, Recalbox
and others create. The scraper's name (`<name>`) replaces the file name on
screen and is used for sorting. The `gamelist.xml` of the current folder is
read first, then the one in `roms/snes/` (with paths like
`./RPG/game.sfc`).

<p align="center">
  <img src="docs/skraper-mix.jpg" width="420" alt="Skraper mix: screenshot, box and logo">
  <br><em>A Skraper "mix" image: screenshot, box and logo in one picture</em>
</p>

All image tags are read: `<image>`, `<box>`, `<boxart>`, `<cover>`,
`<thumbnail>`, `<marquee>`, `<wheel>`. The image is chosen by tag and path,
in this order:

1. `<image>`: with Skraper, the mix (screenshot + box + logo,
   `media/images/`);
2. the box (`<box>`, `media/boxes/`, `box2dfront`...);
3. a plain screenshot;
4. a logo (`media/wheels/`, `marquee`), only when there is nothing else.

Absolute paths from another machine (`/userdata/roms/snes/images/x.png`) are
mapped to the `images/` folder next to the `gamelist.xml`. `<folder>`
entries also give folders their name and image.

### Scraping with Skraper

1. Download [Skraper](https://www.skraper.net/) (Windows, or Linux and
   macOS with Mono) and create a free
   [ScreenScraper](https://www.screenscraper.fr/) account.
2. Copy your games to a folder on your PC (or put the SD card in the PC),
   with the same layout as on the card: `roms/snes/`.
3. In Skraper, choose the **EmulationStation** (or Recalbox) front end, then
   add the *Super Nintendo* system with `roms/snes/` as its game folder.
4. In the media settings, set the image to a **mix** (for example
   *Mix V1* or *Mix RBV2*). You can also enable the box (`<box>`) and the
   logo (`<thumbnail>` or `<wheel>`). Keep the media in `./media/` and the
   `gamelist.xml` in the game folder.
5. Start scraping, then copy `roms/snes/` (with `gamelist.xml` and `media/`)
   to the SD card.

On the Pi, images are decoded on cores 2 and 3, downscaled to 512 pixels at
most. Only the images around the selected game are kept in memory.

### Without a scraper

Without a `gamelist.xml` (or for a game that isn't in it), the image is
looked up by the game's name, without its extension, as `.png` then `.jpg`,
in this order:

```
roms/snes/RPG/Chrono Trigger.png                    next to the game
roms/snes/RPG/boxart/Chrono Trigger.png
roms/snes/RPG/covers/Chrono Trigger.png             ES-DE (covers folder copied)
roms/snes/RPG/media/box2dfront/Chrono Trigger.png   Skraper, Recalbox
roms/snes/RPG/media/images/Chrono Trigger.png
roms/snes/RPG/images/Chrono Trigger-thumb.png       EmulationStation, Batocera
roms/snes/RPG/images/Chrono Trigger-image.png
roms/snes/RPG/images/Chrono Trigger.png
roms/snes/boxart/Chrono Trigger.png                 boxart/ of the top folder
```

For a folder, the image is `RPG.png` (or `.jpg`) next to it, or
`RPG/folder.png` inside it. Otherwise the folder icon is shown. A game
without an image gets a dark card with its name. The scrapers' media
folders (`boxart`, `covers`, `images`, `media`, `videos`, `manuals`) are
hidden from the list. The box art from
[libretro-thumbnails](https://github.com/libretro-thumbnails/Nintendo_-_Super_Nintendo_Entertainment_System)
(`Named_Boxarts`) works too, once renamed like the games.

## With emuBoot

emuBoot (a separate repository) is a system selector: the Pi boots into it
and starts the chosen system. `setup.sh` prepares the card in one of two
ways:

- **this system alone** (choice 1, the default): everything goes at the
  root of the card, with the classic layout (firmware, `config.txt`, kernel,
  `frontend/`, `roms/`);
- **with other systems** (choice 2, or `./setup.sh -m 3 -e`): the kernel is
  built to look for its data in `/os/NextSFBox/` (`EMUBOOT=1`,
  `src/os_paths.h`). The `NextSFBox-emuBoot/` folder then only holds what
  this system adds to an emuBoot card:

```
os/NextSFBox/kernel8-32.img     the kernel (kernel7.img on Pi 2, kernel.img on Pi 1)
os/NextSFBox/os.cfg             description for emuBoot (emuboot/os.cfg + build date)
os/NextSFBox/frontend/          the theme
os/NextSFBox/config.cfg         settings (created automatically)
roms/snes/                      the games
```

Copy its contents to the root of a card that already holds emuBoot. There
is no `config.txt`, `cmdline.txt` or firmware: emuBoot's are shared by all
systems. Several systems can target the same folder with `-o` (an absolute
path), to prepare the whole card in one go.

## Theme

The on-screen name is `OS_NAME` in `src/circle_os.h`. The name of the SD
card folder is `OUTPUT_DEFAULT` in `setup.sh`.

- `frontend/splash.png`: the boot screen (1920x1080, cropped to fill the
  screen). `tools/make_splash.py` makes it from the icon
  `tools/splash_icon.jpg`:
  `python3 tools/make_splash.py tools/splash_icon.jpg sdcard/frontend/splash.png`.
- `frontend/home_bg.png`, `gear.png`, `restart.png`, `power.png`,
  `folder.png`, `pad_*.png`: the home screen. Light grey bars at the top and
  bottom like a console shell, with a graphite circuit board between them as
  a nod to development consoles. They are drawn by
  `tools/make_home_assets.py RussoOne-Regular.ttf sdcard/frontend`.
- `frontend/menu_bg.png`: the emulator menu background (stripes, an ancient
  Egypt scene, a red "NEXT SF-BOX / SNES EMULATOR · SNES9X" banner), drawn by
  `tools/make_menu_bg.py`.
- `frontend/font.ttf`: the Press Start 2P pixel font (OFL, `font-OFL.txt`).
- `frontend/badge.png`: the menu badge, at the bottom left, in place of the
  "Seal of Quality" found on game boxes. It's optional; its proportions are
  kept, at most 190 x 170.

The "NEXT SF-BOX" title font is Russo One (OFL). It's only used to generate
the images.

## How it works

```
src/app_main.c   home -> game -> menu -> game or home
src/browser.c    home screen: box art, folders, gear
src/bgload.c     images read and decoded on cores 2 and 3
src/menu.c       emulator menu (in game or from the home screen)
src/lr_host.c    libretro host: video -> GPU, sound -> sound device, gamepads,
                 SRAM, states (retro_serialize), .zip
src/zipfile.c    .zip reader (stb_image's deflate, no zlib)
src/config.c     settings (config.cfg)
src/os_paths.h   folders: classic, or /os/NextSFBox/ for emuBoot
src/theme.c      background, font, badge, menu colours
src/pad.c        Circle USB gamepads -> SNES buttons, remappable
src/kernel.cpp   Circle kernel (from Advice OS)
src/vc4_video.c  video through the GPU, sharp-bilinear, 4:3
src/sound_core.* sound on core 1
patches/         snes9x-uint32.patch (see below)
```

- **Sound**: Snes9x outputs about 32,040 Hz. `lr_host.c` resamples it to
  48,000 Hz, adjusting the ratio by up to 0.5% depending on how full the
  sound device queue is (about 30 ms), so it never runs dry or overflows.
- **Timing**: emulation follows the screen's vertical sync (about 60 Hz).
- **Patch**: on `arm-none-eabi`, `uint32_t` is a `long`. Two Snes9x
  signatures written with `unsigned int` no longer matched.

Tested on PC (same core, same host, simulated GPU and sound device) with the
free demos from [PeterLemon/SNES](https://github.com/PeterLemon/SNES): video,
sound, browser, `.zip` (same picture as the raw ROM), save states (reloaded
identical to the pixel), menu and buttons. Tested on a Pi 3 B+.

## Licences

- Snes9x: its own non-commercial licence (`snes9x/LICENSE`).
- Circle and circle-stdlib: GPLv3.
- Press Start 2P font: SIL Open Font License (`sdcard/frontend/font-OFL.txt`).
- Menu background: original work made for this project.
- stb_image, stb_truetype: public domain.
