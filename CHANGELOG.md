# Changelog

<!--
Format, read by openpete-website/tools/gen_changelog.py, which renders the
changelog on openpete.com from this file:

  ## vX.Y.Z - YYYY-MM-DD (Status)

  ### Area

  - One item per bullet. A bullet continues onto following lines indented
    by two or more spaces; the lines are joined with one space.

Every item sits under an area heading, each area once per version, in this
order: General, Spyro 1, Spyro 2, Spyro 3, Linux, Windows, Mods, Mod SDK,
Development. An item that applies to some but not all games goes under
General and opens with the games it applies to ("Spyro 2 and 3: ").
Newest version first. The date and the "(Status)" label are each optional;
the status is shown as a pill ("Unreleased", "Current"). Items take inline
code (`x`), links ([text](url)), emphasis (*x*), and raw inline HTML where
Markdown has none (<kbd>M</kbd>, &times;). A link whose whole text is one
code span renders as <code><a>...</a></code>. A documentation page is linked
by its full https://openpete.com/docs/ URL, which resolves on GitHub and on
openpete.com; the changelog page of the shipped docs makes it relative.
-->

## Unreleased

## General

- Improved GPU performance by about 50%, and up to 75% with extended LOD
- Reduced memory usage by 20%
- Added [player documentation](https://openpete.com/docs/user/)
- Added [bug reports](https://openpete.com/docs/user/help/reporting-a-bug.html): <kbd>F9</kbd> saves a zip of the last 30 to 60 seconds of play along with your settings and logs
- Settings menu changes now save automatically
- Holding Start on a controller opens the settings menu, and holding Select opens the dev overlay
- Added controller navigation for the dev overlay (default: <kbd>M</kbd>)
- Added key and controller rebinding to the dev overlay
- Added [`fog` setting](https://openpete.com/docs/user/graphics/quality.html#fog): `auto`, `original`, `per-pixel` or `off`
- Added [`gpu` setting](https://openpete.com/docs/user/graphics/display.html#graphics-device) for which graphics card to use
- Added [`monitor` setting](https://openpete.com/docs/user/graphics/display.html#window) for which display the game opens on
- Added [`vrr` setting](https://openpete.com/docs/user/graphics/display.html#variable-refresh) for displays with variable refresh (G-SYNC, FreeSync, HDMI VRR)
- Added [`resolution` setting](https://openpete.com/docs/user/graphics/quality.html#resolution) to specify internal resolution: the window's size (default), a multiple of the original picture, or an exact WxH
- Added `pad-unfocused` setting to keep controller inputs even when the window loses focus
- Analog sticks now have the same [response curve](https://openpete.com/docs/user/customizing/controllers.html#stick-response) as on the original console
- Support DexDrive (`.gme`), VGS (`.mem`) and PSP/PS3 (`.vmp`) memory cards (read-only)
- The `logs` folder now keeps the logs of the last 15 runs
- Added [`sector-visibility` setting](https://openpete.com/docs/user/graphics/quality.html#sector-visibility): `auto`, `original`, `frustum` or `filled`
- Fixed sound falling behind the picture after the game slows down
- Fixed taking a screenshot (<kbd>F12</kbd>) causing a brief stutter

## Launcher

- New launcher design supporting all 3 games
- The executable is now named `openpete`/`openpete.exe`
- Added shader precompilation step
- Warn when trying to add an [unsupported disc](https://openpete.com/docs/user/getting-started/dumping-your-disc.html#unsupported-discs).
- Launcher [update notifications](https://openpete.com/docs/user/getting-started/updates.html)
- EXIT GAME in the settings menu returns to the launcher
- An unknown setting or invalid value in `openpete.toml` now shows a warning and uses the default instead of not booting
- Error messages now include an error ID that links to its entry in the [troubleshooting guide](https://openpete.com/docs/user/help/troubleshooting.html)

## Spyro 1

- Fixed fog in Beast Makers, Misty Bog and Jacques with extended LOD
- Fixed a crash about 18 minutes in with the music volume set to 0
- Fixed near gems semitransparent rendering
- Fixed mobys rendering partly sunk into the ground
- Fixed mobys very close to the camera rendering with warped textures
- Fixed some double-sided walls disappearing when seen from behind
- Fixed neighboring texture rendering along the edges of some surfaces
- Fixed animated terrain standing still beyond the original game's draw range
- Fixed particles and shadows disappearing near the left and right edges of the screen in widescreen
- Fixed interpolation of cutscene letterbox bars
- Fixed interpolation of moby color shifts
- Fixed interpolation of fog applied to distant mobys

## Spyro 2

- Initial release

## Spyro 3

- Initial release

## Linux

- Fixed Wayland display scaling
- Fixed dev overlay position saving
- Fixed certain mods not compiling by defining `_GNU_SOURCE` and shipping its own C library headers

## Windows

- Fixed settings, memory cards and mods not loading when the path contains non-English characters
- Fixed controller input being read up to 15 ms late
- Fixed graphics card selection on systems with both an AMD iGPU and NVIDIA dGPU

## Mods

- Moved the Mods to a separate tab in the dev overlay
- Added an **Open folder** button

## Mod SDK

- Mods can target more than one game
- Added [game-neutral APIs](https://openpete.com/docs/modding/reference/api.html#api-game_id): `game_id`, `gameplay_live`, `player_pose`, `level_id`
- Added [per-save mod data](https://openpete.com/docs/modding/reference/api.html#api-save_register) (`save_register`)
- Added [`texture_register`](https://openpete.com/docs/modding/reference/api.html#api-texture_register) to register textures from code
- Added [`register_shutdown_hook`](https://openpete.com/docs/modding/reference/api.html#api-register_shutdown_hook) to stop a mod's own threads on exit
- Added [`override_ovl`](https://openpete.com/docs/modding/reference/api.html#api-override_ovl) for overrides inside one overlay
- Added APIs for reading other games' discs: `read_sector`, `game_disc_path`, `game_installed`, and the manifest keys `requires_games` and `optional_games`
- Added [buses and service tables](https://openpete.com/docs/modding/buses.html) for mods to communicate with each other
- Added [host controls](https://openpete.com/docs/modding/host-controls.html) to read/write OpenPete's settings
- Raised mod memory from one 8 MiB arena to a 14 MiB pool plus a 480 MiB general pool (`OP_GALLOC_NO_DMA`)
- Added [shader material composition](https://openpete.com/docs/modding/shaders.html#compose-materials)

## v0.4.3 - 2026-10-29 (Current)

### General

- Fixed a crash at startup on AMD Radeon RX 9000-series graphics cards (RDNA4)

## v0.4.2 - 2026-09-29

### Spyro 1

- Fixed Sparx, gems and other mobys near Spyro drawing behind him when they are in front of him

## v0.4.1 - 2026-09-22

### Spyro 1

- Fixed the HUD eggs swimming between each other with interpolation active
- Fixed a black line along the bottom of the screen on the pause menu

## v0.4.0 - 2026-09-22

### General

- Fixed subtle flickering with interpolation active
- Added field of view (FOV) option
- Split out wobble and pixelation options
- Reduced VRAM usage
- Fixed the dev menu (default: <kbd>M</kbd>) opening and closing the first time
- Implemented mouse support for the in-game menu, freecam and bindings (<code>mouse:left</code>, <code>mouse:wheel_up</code>, <code>mouse:x</code>)

### Spyro 1

- Fixed some near-camera terrain rendering the low-poly geometry in the end credits
- Fixed the interpolation of text mobys in the end credits
- Fixed big boi mobys being culled near the edges of the screen in widescreen
- Fixed the bulls in town square shrinking when changing animation poses with interpolation active
- Fixed fanning chests' fans rendering pure black at large distances with extended LOD
- Fixed 2 missing polys on Stone Hill with extended LOD
- Fixed the green pause framebuffer effect not updating with wobble enabled
- Fixed moby positioning being slightly off with interpolation active

### Mod SDK

- Added [mouse APIs](https://openpete.com/docs/modding/reference/api.html#mouse)
- Added [controller APIs](https://openpete.com/docs/modding/reference/api.html#pads)
- Added [api->disc_path](https://openpete.com/docs/modding/reference/api.html#api-disc_path)
- Dynamically allocate asset arrays to remove fixed capacities
- Added PSYQ types in the generated struct header with a <code>PSX\_</code> prefix

## v0.3.0 - 2026-09-10

### General

- Fixed a crash when pressing <kbd>F12</kbd> to screenshot
- Fixed post-processing passes reading the wrong parameters, slightly mis-shading a few pixels per-frame
- Support overriding `gamecontrollerdb.txt` by `--controller-db`, `OPENPETE_CONTROLLER_DB`, `controller_db` in `openpete.toml`, or `$XDG_CONFIG_HOME/openpete/gamecontrollerdb.txt` in the Linux AppImage distribution
- Updated `gamecontrollerdb.txt` to latest
- Support for up to 4 controllers
- Removed SSAA 2&times; from the default configuration

### Spyro 1

- Fixed mobys incorrectly appearing at the edges of the screen during dragon cutscenes in widescreen

### Linux

- Bundle `libsndio` in the AppImage distribution

### Mods

- Fixed installing a `.zip` made by compressing the mod folder itself, where `mod.toml` sits inside a wrapper directory

### Mod SDK

- Full support for ImGui via [`dear_bindings`](https://github.com/dearimgui/dear_bindings)
- Fixed shader materials rendering corruption (white flashing) caused by a race between the simulation and presentation threads
- Support dragon, gem, and egg counts in custom levels

## v0.2.0 - 2026-09-04

### General

- Improved overall performance by 2-5x, depending on scene and settings
- Significantly improved sim-tick pacing and consistency (99.75% of ticks begin within 250 µs of the target)
- Significantly improved frame pacing and consistency
- Significantly reduced animation error
- Improved texture pack performance
- Improved relative audio volume and stereo mixing
- The game no longer pauses simulation when the window is dragged, resized or fullscreen is toggled
- Improved input handling and responsiveness
- The cursor now hides when inside the game window
- Added a notifications OSD
- Added support for controller vibration
- Various other graphical fixes and improvements

### Spyro 1

- Fixed the portal cyclorama not interpolating when entering a portal
- Fixed Sparx's glow being incorrectly visible in dragon rescue cutscenes
- Added an easter egg when entering the Crash 3 demo code (instead of just *crash*ing)

### Linux

- Initial release of AppImage distribution

### Mod SDK

- Initial release

## v0.1.4 - 2026-08-17

### General

- Lowered the CPU requirement to plain x86-64, so pre-2013 processors without AVX2 can run the build
- Fixed in-game menu not saving certain settings

### Spyro 1

- Fixed semi-transparent terrain showing through the ground and through the dragon during rescue cutscenes

## v0.1.3 - 2026-08-14

### General

- Capped SSAA to 4&times;

### Spyro 1

- Fixed a crash when opening a locked chest in Lofty Castle. The same issue caused silent memory corruption in Peace Keepers, Dry Canyon and Tree Tops

## v0.1.2 - 2026-08-13 (Initial release)

### General

- Initial public release
