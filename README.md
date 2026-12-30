# MoreOrLessSoftware Moonlight PC

This is a fork of the original Moonlight PC (https://github.com/moonlight-stream/moonlight-qt). Builds for Windows and Linux are on the [releases page](https://github.com/MoreOrLessSoftware/moonlight-qt/releases).

It is the companion to [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine), the host. Some features are designed to work with it, but this client should work well with any Sunshine-compatible host. Where a feature needs the host's help, it is linked to the matching section of the Sunshine README below.

There is also a [MoreOrLessSoftware Moonlight for Android](https://github.com/MoreOrLessSoftware/moonlight-android) client; see its README for which of these features it has.

## New In This Fork

### Overlay Menu

An in-stream menu, drawn over the stream without interrupting it.

- Open it by holding a gamepad button combination (configurable, e.g. Start / Menu, Select / Back / View, Guide / Home or LB + RB) or with Ctrl+Alt+Shift+O. Navigate it with a gamepad, the keyboard or the mouse.
- Custom commands: buttons that press key combinations on the host, set up in the settings with a key recorder and an icon chooser.
- Host commands: MoreOrLessSoftware Sunshine hosts can define their own [client commands](https://github.com/MoreOrLessSoftware/Sunshine/blob/mlsoft-custom/docs/client_commands.md), including groups for the program in the foreground, and commands added by [plugins](https://github.com/MoreOrLessSoftware/Sunshine/blob/mlsoft-custom/docs/plugins.md). They appear in the menu automatically.
- With PyroWave, Late Frames changes how frames that aren't all here when they're due are shown, for the rest of the session.
- Disconnect and Quit Session. With the setting to quit the app on the host after the stream (or `--quit-after`), Quit Session is the main button and Disconnect is behind it.

[![Overlay Menu](./screenshots/v1.0.0/overlay_menu.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.0.0/overlay_menu.webp)

### Launch Arguments

`--launch-arg <plugin>.<name>=<value>` passes an argument to one of the [plugins](https://github.com/MoreOrLessSoftware/Sunshine/blob/mlsoft-custom/docs/plugins.md) of a MoreOrLessSoftware Sunshine host as the stream starts, such as which game to run: `moonlight stream <host> Desktop --launch-arg playnite.game=Tinykin`. It can be given more than once. If the host is already running the app with other arguments, Moonlight asks to quit it first. In a [split screen](docs/split_screen.md#starting-a-split-screen-from-the-command-line), `--launch-arg1` and `--launch-arg2` are for one host each.

### Video Presets

Save the Video Settings (resolution, frame rate, codec, bitrate, FPS limit, display mode, V-Sync, frame pacing, HDR and 4:4:4) as named presets, then switch between them from the settings page or the toolbar, or launch an app with a preset from its context menu. Presets can be renamed, reordered and deleted, and `--preset <name>` selects one from the command line.

[![Settings](./screenshots/v1.9.0/settings.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.9.0/settings.webp)

### FPS Limit

The **FPS limit** setting, below the bitrate, picks the frame rate the host limits games to while streaming:

- **Match stream** (the default) sends no limit of its own, so the host uses the stream's frame rate.
- **VRR** is 3 FPS under the stream's frame rate, such as 97 for a 100 FPS stream, which avoids the extra latency games can get running right at it.
- **Custom** is any rate from 1 to 1000 FPS, with up to three decimals.

It only works on supported hosts, like [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine) with its RTSS Frame Limit plugin turned on. From the command line, use `--fps-limit match`, `--fps-limit vrr` or a rate such as `--fps-limit 78.5`.

### Frame Pacing

With frame pacing on, frames are presented on the host's own capture cadence instead of the display's V-blank, which reduces latency. The host's timing jitter is smoothed out and frames wait only as long as recent network jitter requires. Works in both borderless windowed (recommended) and full-screen modes. It works best with MoreOrLessSoftware Sunshine, which [captures frames as soon as the desktop presents them](https://github.com/MoreOrLessSoftware/Sunshine#latency-and-frame-pacing) and can smooth the uneven frames that frame generation produces.

> **VRR clients:** frame pacing should generally be on with a variable refresh rate (G-SYNC / FreeSync) display, which refreshes the moment each frame arrives, so frames appear evenly spaced at the host's frame rate even when it doesn't match the display's refresh rate. On a fixed refresh rate display, the Tearing setting is what lowers latency, at the cost of visible tearing.

Frame Pacing settings:
- **Tearing**: tear for the lowest latency until the stream reaches a chosen share of the refresh rate, or never.
- **Network jitter tolerance**: Lowest latency, Balanced or Smoothest.
- **Cadence smoothing**: on or off.

### AMF Decoding

On AMD GPUs on Windows, HEVC is decoded with AMD's AMF decoder in its low latency mode, which roughly halves decode time compared with D3D11VA on recent APUs. It falls back to D3D11VA where AMF isn't available.

### Split Frame Decoding

With AMF decoding, H.264 and HEVC frames can be decoded as a top half and a bottom half on two decoders. The top half is decoded while the bottom half is still being encoded and sent, and the halves are joined in the copy AMF frames already take, so the frame is ready sooner. Requires a host that splits frames this way, such as [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine#sequential-halves) with **Split frame encoding** set to **Sequential halves** (NVENC). Other hosts send whole frames as usual.

On a Radeon 760M streaming a game at 4K and 65 FPS, decoding after the last packet went from 7.8 ms to 4.3 ms, and capture to present from 19.2 ms to 16.3 ms. Set `ML_SPLIT_FRAMES=0` to turn it off.

### PyroWave

Support for [PyroWave](https://github.com/Themaister/pyrowave), an experimental wavelet codec for very low latency at very high bitrates on a wired LAN. Decoding runs in Vulkan compute on the GPU, with 4:2:0 and 4:4:4 and HDR support, on Windows and Linux. Requires a host that can encode PyroWave, such as [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine#pyrowave), which encodes it on Windows only. Late frames are shown partially decoded at their deadline rather than dropped.

The **Late frames** setting, beside the video codec when PyroWave is chosen (and in the overlay menu), picks how frames that aren't all here when they're due are shown: Off (no blur) never shows a frame before it has all arrived, Balanced (the default) shows a frame still arriving at its deadline if at least half of it is here, and Smoother does that with less of it here and shows frames that lost more of their packets, so more frames blur but fewer are held on screen.

### Bitrate and Error Correction

- Bitrates up to 1000 Mbps on the slider, with no limit to unlock; any value can be typed in.
- An error correction setting chooses how much FEC the host sends: the host's setting, off, or a custom percentage (requires a compatible host, such as [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine#error-correction)).
- A video send rate setting chooses how fast the host sends each frame's packets: the host's setting, or a custom rate to stay under the slowest link on the way, like a 1 Gbps adapter (requires a compatible host, such as [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine)).

### Performance Stats Overlay

- Capture-to-present latency (using the host's clock, which MoreOrLessSoftware Sunshine [answers sync requests for](https://github.com/MoreOrLessSoftware/Sunshine#latency-and-frame-pacing)), frame receive time, and video and network bitrates.
- Decode and render times measured to when the GPU finishes, so the latency figures add up.
- A choice of layouts: Minimal and Compact (one line, optionally with total latency), Basic and Detailed. Pick one in the settings or from the overlay menu; Ctrl+Alt+Shift+S toggles it.
- A choice of text color, and a *Detailed (offset from top)* layout that moves the overlay for camera-based latency tests. Sunshine's *Latency Test* plugin shows the test pattern for these, and its per-frame latency trace and CSV can be matched against this client's traces.
- What each line means, and how PyroWave differs: [Reading the Stats Overlay](docs/stats_overlay.md).

[![Stats](./screenshots/v1.0.0/stats.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.0.0/stats.webp)

### Split Screen

Two players share one display, side by side or one above the other, each with their own gamepad, picture and sound. Windows only. There are two ways to use it:

#### Two Streams

Stream from two hosts at once, one on each side. Each player's gamepad goes to their own host, and this PC only has to decode the video.

- Each side streams at the resolution of its half of the display, so it suits hosts with a virtual display that follows the client's mode.
- Each side can have its own resolution, frame rate, codec and bitrate.
- With MoreOrLessSoftware Sunshine's Steam or Playnite plugin, each host can start its own game.

#### A Stream and a Game on This PC

Stream from one host on one side, and play a game installed on this PC on the other, so two players need only one other PC.

- Pick a game from Steam or Playnite, or add any other program. Its window is moved to its half of the display.
- The streaming player's gamepads are hidden from the local game with [HidHide](https://github.com/nefarius/HidHide/releases), which is installed separately.
- The game can have its own launch arguments, and PowerShell scripts to run before it starts and after it closes, such as to switch it to windowed mode and back.

[![A split screen with a game on this PC on the left and a stream on the right](./screenshots/v1.8.0/split_screen_ingame.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.8.0/split_screen_ingame.webp)

#### In Both

- A full-screen chooser lets each player push their gamepad to a side and confirm, then both sides start together.
- Each side can have its own audio device, speakers and volume.
- The split can be moved during the stream, to give one side up to 70% of the display.
- Split screens can be saved as profiles, to start, edit or duplicate from a list.

Start one from the split-screen button in the top bar of the PC list, from an app's menu, or from the command line:

```
MoonlightStream.exe split "<profile name>"
MoonlightStream.exe split <host1> <app1> <host2> <app2>
MoonlightStream.exe split <host> <app> local <game>
```

See [Split-Screen Streaming](docs/split_screen.md) for setup, all the options and the limitations.

[![Split screen setup page, with a stream on the left and a game on this PC on the right](./screenshots/v1.9.0/split_screen_setup.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.9.0/split_screen_setup.webp)

### PC List

The PCs are shown as a list, each with its address, its codecs and a button to open, pair or wake it. The host software and its version are shown for MoreOrLessSoftware Sunshine and Rubylight. **Open Web Console** in a PC's menu opens the web console of Sunshine and hosts based on it.

### Input

- GameInput support for Xbox controllers on Windows, for lower input latency, the Guide and Share buttons, Elite paddles and impulse trigger rumble.
- Player LEDs set by the host are shown on the controller (and the mic mute LED on DualSense), and the controller's exact battery level and charging state are sent to the host.
- Ctrl+Alt+Shift+W disconnects without quitting the host app.

### Per-Gamepad Settings

Settings for each gamepad, on the Input tab. Gamepads are remembered by their serial (a Bluetooth controller's address), so two of the same model keep separate settings.

- Rename a gamepad; default names include the end of its address.
- Swap A/B and X/Y (a Nintendo-style layout) for each gamepad.
- Forget a gamepad's settings, or open **Saved Gamepads…** to forget any gamepad with saved settings, connected or not.

[![Input Settings](./screenshots/v1.9.0/settings_input.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.9.0/settings_input.webp)

### Gyro Filtering

Optional filtering of gyro and accelerometer readings for gamepads with a gyro, for controllers too noisy or drifty to use (or for Steam to calibrate) as they are. Off unless turned on for a gamepad.

- Removes drift while the gamepad is held still.
- Smooths small movements and applies a small deadzone, leaving fast movements untouched.
- Corrects the accelerometer's scale.

**Calibrate…** opens a live view with a crosshair and graphs of raw and filtered readings, to tune the smoothing and deadzone while moving the gamepad.

[![Gyro Calibration](./screenshots/v1.1.0/gyro_calibration.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.1.0/gyro_calibration.webp)

### Other

- Reorganized settings page.
- Linux build (AppImage) with frame pacing and PyroWave.
- The machine's host name is sent as the device name when pairing.

## Building

See instructions from the base repository: https://github.com/moonlight-stream/moonlight-qt#building

## Downloads

[Download for Windows and Linux from releases](https://github.com/MoreOrLessSoftware/moonlight-qt/releases)

## Updates

Moonlight can look for a new release daily or weekly. That's off until you turn it on with **Automatically check for updates**, under **App Updates** in the settings. **Check Now** looks right away. The Windows zip and the AppImage can install a new release themselves: it's downloaded, checked against the SHA-256 that GitHub lists for it, and put in place of the old one, keeping your settings. Other installs open the release's page instead.

### In Your Own Fork

Releases built by [release.yml](.github/workflows/release.yml), which runs for `vX.X.X` tags, look for updates in the repository they were built in, so there's nothing to set. For other builds, change `UPDATE_URL` in [common.pri](app/common.pri) or pass it to qmake:

```
qmake moonlight-qt.pro UPDATE_URL=https://api.github.com/repos/<owner>/<repo>/releases/latest
```

It can be any HTTPS address that returns JSON in the format of [GitHub's latest release API](https://docs.github.com/en/rest/releases/releases#get-the-latest-release), with `tag_name`, `html_url`, and each file's `name`, `browser_download_url`, `size` and `digest` under `assets`. GitHub leaves out drafts and pre-releases. The files are found by name: `Moonlight-Windows-x64-*.zip` and `Moonlight-LinuxAppImage-*.AppImage`. Only builds made from a version tag know their version, so any other build checks only when asked to. `CONFIG+=disable-update-check` builds without updates.

## Credits

This is a fork of [Moonlight PC](https://github.com/moonlight-stream/moonlight-qt), authored by [Cameron Gutman](https://github.com/cgutman) and others. PyroWave decoding uses [PyroWave](https://github.com/Themaister/pyrowave) by Hans-Kristian Arntzen.
