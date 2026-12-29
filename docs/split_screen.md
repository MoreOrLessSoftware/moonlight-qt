# Split-Screen Streaming

Two players share one display, each with half of the screen and their own gamepad. Windows only. There are two kinds:

- **Two streams:** each side streams from its own host, and each player's gamepad goes to their host.
- **A stream and a game on this PC:** one side streams from a host, and the other plays a game installed here. See [A Game on This PC](#a-game-on-this-pc) for what's different about that side.

Everything else here applies to both kinds unless it says otherwise. Start one from Moonlight's split-screen page or from the command line.

[![A split screen with a game on this PC on the left and a stream on the right](../screenshots/v1.8.0/split_screen_ingame.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.8.0/split_screen_ingame.webp)

## Requirements

- `MoonlightStream.exe` next to `Moonlight.exe`, as in every Windows install. The split screen runs in it, whichever of the two you start it from.
- For each stream, a host that makes its display match the resolution the client asks for, such as a virtual display that follows the client's mode. Each side asks for the size of its half (see [Layout](#layout)), so a host that streams its normal display would be scaled down to fit.

For two streams:

- Two different hosts, both paired with this client. One host can't stream two sessions to the same client, so the same host twice is refused.

For a stream and a game on this PC:

- One host, paired with this client.
- [HidHide](https://github.com/nefarius/HidHide/releases), to keep the other side's gamepads out of the game, and Microsoft GameInput for Xbox controllers. The setup page warns when either is missing.

## Starting from Moonlight

The split-screen button in the top bar of the PC list opens the list of your saved split screens, with the last one you used selected. Its **Start** button, or **Start** on a gamepad, starts it. Clicking it anywhere else, or **A** or Enter, opens it on the setup page to edit. The button with three dots (or **X**, the Menu key or a right-click) opens a menu with the rest: **Edit Profile** for the setup page, rename, duplicate, delete, wake a PC that's offline, and **Copy command** for [starting it by name](#starting-a-split-screen-from-the-command-line).

**New split screen profile...** below the list opens the setup page, starting from Moonlight's settings. To start from a saved one instead, duplicate it and edit the copy. **Split Screen with This Game...** in an app's menu also opens the page for a new one, with that PC and app on the left.

The page has a name at the top, filled in from the two sides if you leave it empty, and a column for each side:

[![Split screen setup page, with a stream on the left and a game on this PC on the right](../screenshots/v1.9.0/split_screen_setup.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.9.0/split_screen_setup.webp)

- **Host:** the paired hosts that are online, and **This PC** for [a game installed here](#a-game-on-this-pc). What the other side has isn't listed.
- **App:** what to stream from that host. A host comes up with the app running there, if there is one, which is marked "(running)". If another app is running, starting asks whether to quit it.
- **Game:** a game for the host to start in place of the app, from its Steam or Playnite library. The stream ends when the game does. This needs [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine) with its Steam or Playnite plugin on for that app, and isn't shown for hosts that can't start games.
- **Resolution:** the stream's height. The width keeps its half's shape. The heights are the ones in the resolution list in the settings (720p, 1080p, 1440p, 4K, each display's own and any custom ones), plus the half's own, marked "(native)". Anything but native is scaled to fit.
- **Frame rate**, **Codec** and **Bitrate:** for that side's stream alone.
- **Match the left side's settings** (the top side's, one above the other), on the second side: it takes the first side's resolution, frame rate, codec and bitrate, and follows any change to them. It's on at first. Untick it to set them separately.
- **Audio device** and **Speakers:** where that side plays. See [Audio](#audio).

Under the columns, **Layout**, **Send rate**, **Error correction** and **Stats overlay** apply to both sides. Everything else, such as surround sound, input, and matching the display's exact refresh rate (see [Frame Rate](#frame-rate)), comes from the settings.

**Save** keeps everything on the page, including the local game's launch arguments and scripts. It works while the hosts are offline too. Leaving the page with changes that aren't saved asks about them, but closing Moonlight doesn't. **Start Split Screen** starts what's on the page without saving it.

Under **Start Split Screen**, **Show command line** shows the command line that starts the same split screen (with the hosts by name), with a **Copy** button, for a shortcut or a script. **Start Split Screen** hides Moonlight while the split screen runs, and the gamepad chooser comes up first, as below. Moonlight comes back when both sides have ended, and Ctrl+Alt+Shift+E in either side quits Moonlight too.

With a gamepad, left and right on the D-pad move between the two sides, and **Start** starts the split screen. Hold **A** or **X** to move a slider, with bigger steps for **X**.

## Starting a Split Screen from the Command Line

```
MoonlightStream.exe split "<name>" [options]
```

This starts a split screen saved in Moonlight, by its name in upper or lower case. Options after the name win over what's saved, for this time only: `MoonlightStream.exe split "Couch co-op" --stats-overlay minimal`. `--bitrate`, `--fps` and `--video-codec` then apply to both sides.

Without a saved one:

```
MoonlightStream.exe split <host1> <app1> <host2> <app2> [options]
```

The first host goes on the left (or the top), the second on the right (or the bottom). Hosts and apps are given as for `stream`: a host's name, UUID or IP address, and an app's name.

Either host can be `local`, for a game on this PC. Its app is then the game's name in Steam, its Steam app ID or the path of its executable. For example, a local game on the left and a stream on the right:

```
MoonlightStream.exe split local "Stardew Valley" nr200 "Virtual Display"
```

| Option | |
|---|---|
| `--layout vertical` | Side by side (the default) |
| `--layout horizontal` | One above the other |
| `--gamepads1 <ids>`, `--gamepads2 <ids>` | Each host's gamepads, as IDs separated with `;`. Skips the gamepad chooser. The IDs are in the log (`Split screen gamepad: <name> (<id>)`). |
| `--launch-arg1 <plugin>.<name>=<value>`, `--launch-arg2 ...` | A [launch argument](../README.md#launch-arguments) for one host only, such as each player's own game. Can be given more than once, and overrides a `--launch-arg` of the same name, which goes to both hosts. |
| `--height1 <height>`, `--height2 ...` | A side's stream height, with the width keeping its half's shape. It's scaled to fit its half. Its half's own height otherwise. |
| `--fps1 <fps>`, `--fps2 ...` | As `--fps`, for one host only |
| `--video-codec1 <codec>`, `--video-codec2 ...` | As `--video-codec`, for one host only |
| `--bitrate1 <Kbps>`, `--bitrate2 ...` | As `--bitrate`, for one host only |
| `--audio-device1 <device>`, `--audio-device2 ...` | The [audio device](#audio) a side plays on, by its name in Windows. The default one otherwise. |
| `--audio-output1 <speakers>`, `--audio-output2 ...` | The speakers a side plays on: `all` (the default), `left`, `right`, `front-left`, `front-right`, `center`, `side-left`, `side-right`, `rear-left` or `rear-right` |
| `--local-args <arguments>` | Command line arguments for the game on this PC. Write it with an equals sign if they start with a dash: `--local-args="-windowed"`. `{width}` and `{height}` become the size of its half in pixels. |
| `--local-before <script>`, `--local-after <script>` | PowerShell scripts (`.ps1`) to run [before and after](#scripts-before-and-after-a-game) the game on this PC |
| `--local-before-args <arguments>`, `--local-after-args ...` | Their arguments, written with an equals sign if they start with a dash, like `--local-args` |
| `--restart-steam` | Restarts Steam before the game on this PC (see [Gamepads and the Local Game](#gamepads-and-the-local-game)) |
| `--skip-gamepad-selector` | Starts without the chooser: the gamepads given, or every gamepad on the first host |
| `--display-origin <x>,<y>` | The display to use, by its top left corner (the first display otherwise) |

Every other `stream` option applies to both streams, unless a side has its own as above: `--bitrate`, `--fps`, `--video-codec`, `--video-send-rate`, `--video-fec`, `--stats-overlay`, `--preset` and so on. The resolution and display mode options are ignored, since each side's resolution comes from its half of the display.

For example, two hosts on a 1 Gbps client network:

```
MoonlightStream.exe split nr200 "Virtual Display" ryzen "Virtual Display" --bitrate 200000 --fps-auto --video-send-rate 600 --video-fec 10
```

To start a different game on each host with Sunshine's Playnite plugin:

```
MoonlightStream.exe split nr200 "Virtual Display" ryzen "Virtual Display" --launch-arg1 playnite.game=Tinykin --launch-arg2 playnite.game=Hades
```

## A Game on This PC

One side can play a game installed on this PC while the other streams. Pick **This PC** as that side's host, then a game. The list has:

- The games in your Steam library that are installed.
- The ones that only Playnite has. They start through Playnite.
- Any program you add with **Add a game...**.

**Launch arguments** are command line arguments for the game. The ones set in Steam are used too. `{width}` and `{height}` become the size of the game's half in pixels, for games that take their window's size that way. For example, many Unity games take:

```
-screen-fullscreen 0 -screen-width {width} -screen-height {height}
```

They're filled in when the game starts, so a game started again after the split has moved gets its new size. Launch options set in Steam aren't changed.

The game's window loses its frame and is moved to its half. A few games need help:

- **Full screen:** if the game's picture is cut off or doesn't fill its half, set the game to windowed in its own settings.
- **A window that won't get small enough:** the split moves to give the game the room it needs, up to 70% of the display, and won't go back below that.
- **Run as administrator:** Windows doesn't let Moonlight move the window of a game that runs as administrator.

If the game closes, its half offers **Play again** while the other side streams on. When the split screen ends, the game keeps running, with its window as it was.

### Scripts Before and After a Game

**Script before** and **Script after** each run a PowerShell script (`.ps1`):

- **Before:** the game starts once the script has ended, even if the script failed. A script that never ends keeps the game from starting.
- **After:** runs once the game has closed. If the split screen ends first, it still runs when the game closes later. It also runs if the game didn't start, so it can undo what the first one did.
- **A game that's already running** when the split screen starts gets neither.

Arguments are written as in PowerShell, such as `-Mode Split -Mods 'one','two'`. `{width}` and `{height}` work here too.

Scripts run without a window and can't ask for anything, in PowerShell 7 if it's installed and Windows PowerShell otherwise. What they print is in `GameScript-before.log` and `GameScript-after.log`, in the same folder as Moonlight's logs (`%TEMP%`, or Moonlight's own folder if it's portable).

### Gamepads and the Local Game

A game on this PC would normally see every gamepad that's connected, including the other player's. With [HidHide](https://github.com/nefarius/HidHide/releases) installed, Moonlight hides the other side's gamepads from everything but itself for as long as the game runs, then shows them again. If Moonlight crashes, they come back the next time it starts. Restart the PC after installing HidHide.

- **Steam Input:** a Steam that was already running can still pass the other side's gamepads to games that use Steam Input. **Restart Steam before starting the game** closes Steam once they're hidden and starts it again with the game. It's on by default for games that come with Steam controller layouts. Steam is left alone while it's running another game.
- **Xbox controllers in the stream:** these need Microsoft GameInput while a local game runs. Without it, Windows can hide them from the stream too.
- **A game that stops responding to its gamepad:** many games only read gamepads while they're in front. If the other side has a gamepad too, pressing a button on the game's own gamepad brings the game back to the front. If the stream is played with the keyboard and mouse, click the game instead.

## Choosing Gamepads

Before the streams start, a full-screen chooser shows a card for each connected gamepad. Each player:

1. Pushes their gamepad left or right (up or down for a horizontal split), with the D-pad or the left stick, to move its card to their side. A card in the middle doesn't play.
2. Presses **Start** or **A** to confirm. The card turns green and stays put; **B** takes it back.

Pressing any button lights up that gamepad's card and gives it a short rumble, so each player can tell which card is theirs. Cards keep their row, so they don't move about when another one changes side.

Both sides start together once every connected gamepad has a side and is confirmed. **X** on any gamepad, **Enter** or the green **Start** button above the instructions starts them straight away, for when a connected gamepad isn't playing. **Back** (View / Select), **Esc** or the **Quit** button in the top right corner leaves without streaming.

The chooser remembers each gamepad's side for next time, so they're already where they were when it opens.

[![Gamepad chooser](../screenshots/v1.8.0/split_screen_controllers.webp)](https://raw.githubusercontent.com/MoreOrLessSoftware/moonlight-qt/mlsoft-custom2/screenshots/v1.8.0/split_screen_controllers.webp)

## Layout

Each side is a borderless window over its half of the display, and its stream's resolution is the size of that half, rounded down to a multiple of 8 (any pixels left over are split around it). A 3440x1440 display gives two 1720x1440 streams, and a 1920x1080 display split horizontally gives two 1920x536 streams. The stream isn't scaled, unless a side asks for another height (`--height1`, or Resolution on the setup page). A side at 1080p on a 1720x1440 half streams at 1288x1080, keeping the half's shape, and is scaled up to fit.

The taskbar stays out of the way of both windows, as it does for a full-screen one.

## While Streaming

- **Gamepads:** each stream uses only its own gamepads, and the host sees them as players 1, 2 and so on as usual. A gamepad that connects during the stream goes back to the side it was on before. A new one goes to the side with fewer gamepads.
- **Overlay menu:** each side has its own, opened with its own gamepads' buttons, which can be set for each gamepad on the settings' Input tab. Ctrl+Alt+Shift+O opens the one in the window with the focus.
- **Keyboard and mouse:** these go to the window with the focus. Click a side to move the focus there.
- **Audio:** both sides play, mixed together unless each has its own device or speakers (see [Audio](#audio)). Mute on focus loss is turned off for split screens, since one side never has the focus.
- **Gamepads in the background:** always on for split screens, since only one window can have the focus.

## Audio

Both sides play on the default audio device unless the setup page says otherwise.

- **Audio device:** any output in Windows, such as Bluetooth headphones for one player. Ones that are paired but off are listed too, marked "(not connected)". While the device isn't connected, that side plays on the default one, and it moves back once the device returns.
- **Speakers:** some of that device's speakers, such as the left ones for one side and the right ones for the other. On a surround system, these include the side and rear ones. Unless a side plays on all of them, it gets its whole mix there, left and right together, so nothing is missing.
- **Volume:** in the overlay menu, for that side only. It's kept for each host. Beside a local game, the stream's menu also has **Game Volume**, kept for each game.

Playing a local game on another device or on chosen speakers delays its sound by about 50 ms, since Moonlight has to capture the sound and play it again. The setup page shows a warning when that applies. Changing only its volume doesn't.

## Moving the Split

**Screen Split** in either side's overlay menu gives that side 30%, 40%, 50% (even), 60% or 70% of the display, for a game that needs more room or a menu that doesn't fit. Both windows move straight away. Then:

- The larger side (both sides, back at an even split) disconnects, leaving its game running, and connects again at the resolution of its new size. Its half is black for the few seconds that takes. A Sunshine host with the Virtual Display plugin switches its display to match.
- The smaller side keeps streaming at its resolution and is scaled down to fit, keeping its shape, with black bars above and below.

A local game's window is resized to its new half without restarting.

A side with its own height keeps it when it reconnects, with the width following its new shape, but never goes above its new half's height unless it asked for more than its half at the start. Choosing Even (50%) puts both back at their starting size. The split isn't remembered: every split screen starts even.

## Ending

- **One side:** ending one side's stream from its overlay menu or with its gamepad's shortcut, or the host ending it, leaves the other side running. The ended half shows the host and app with a **Resume** button. **Start** or **A** on that side's gamepads (or Enter, or a click) starts its stream again, with the same gamepads. If the split has moved since, the stream comes back at the resolution of its new size, and a Sunshine host with the Virtual Display plugin switches its display to the closest resolution it has.
- **Both sides:** Ctrl+Alt+Shift+Q or Ctrl+Alt+Shift+W on the keyboard disconnects both, whichever has the focus.
- **Quit and exit:** Ctrl+Alt+Shift+E ends both, quitting the app on both hosts and Moonlight too.
- **A local game** is never closed by any of these. It keeps running.
- When neither side is streaming any more, the split screen ends.

## Network

Both hosts send at the same time, and their bursts add up on the client's link. A host sends each frame's packets as fast as its video send rate allows, which without a client setting is the host's own, such as 2500 Mbps on a 2.5 Gbps host. Two hosts sending like that overflow a 1 Gbps client link even at modest bitrates, and frames are lost.

- **Video send rate:** in a split screen, each side asks for half of the client's video send rate (the setting, or `--video-send-rate`), so both together stay under it. Beside a local game, the one stream gets all of it. Set it below the client's slowest link: 600 Mbps on a 1 Gbps link gives each host 300 Mbps. Without one, each host sends at its own rate.
- **Error correction:** a little FEC (`--video-fec 10`) recovers the odd packet that's still lost.
- **Bitrate:** each side uses the full bitrate setting (or `--bitrate`); it isn't divided between them.

On a 1 Gbps client with two hosts at 200 Mbps and 100 FPS each:

| | Frames lost per side |
|---|---|
| No client send rate, no FEC | about 265 a minute |
| Send rate 800 (400 per host) | 24 a minute |
| Send rate 600 (300 per host) | about 15 a minute |
| Send rate 600, 10% FEC | none |

## Frame Rate

Neither side can use VRR (see Limitations), so a stream at the display's maximum rate drifts against it: a 100 FPS stream on a display that really refreshes at 99.98 Hz can have a frame left over every 10 seconds or so, which the client skips. `--fps-auto` streams at the display's rate and asks each host for exactly that rate, measured from the display's timing (99.9816 Hz on a "100 Hz" 3440x1440 display), allowing for how fast that host's clock runs against the client's. It's measured over each stream of 30 s or more and kept for the host's next one, so the first stream to a host asks for the uncorrected rate. `--fps 99.98` asks for a rate by hand instead. The **Match the display's exact refresh rate** setting (Settings, Video, Advanced Settings) does what `--fps-auto` does for every stream, at the FPS that's set; `--no-fps-auto` turns it off for one.

Only this fork's Sunshine takes the exact rate; others get it in hundredths, if at all. The host has to keep to it as well: its display's refresh rate limits how fast it can capture, and a virtual display set to 99.98 Hz that really refreshes faster still has frames left over now and then.

## Limitations

- **Presentation:** the two windows are composed by the desktop, so neither side can use independent flip, VRR or tearing, as a full-screen stream can. This probably adds about a frame of latency compared with a single full-screen stream. It hasn't been measured.
- **Gamepads:** can't be moved to the other side during the stream.
- **Moving the split:** the side that grows reconnects, which takes a few seconds. A host that can't change its display's resolution comes back at its old size, scaled to fit.
- **Platform:** Windows only.
- **Local game:** one side only. The other has to be a stream.
- **Tested hardware:** Xbox controllers and 8BitDo gamepads in their Xbox mode. Other gamepads should work, but PlayStation and Switch pads haven't been tried with two stream processes.

## How It Works

`MoonlightStream.exe split` is a coordinator. moonlight-common-c streams one session per process, so the coordinator starts a `MoonlightStream.exe stream` process for each host. Each one gets its window's position and size, its side, its gamepads and the coordinator's local socket (`--split-rect`, `--split-side`, `--split-gamepads`, `--split-pipe`, which aren't meant to be used by hand). The coordinator and the streams send each other JSON lines over that socket: the stream's side when it connects, and its gamepads whenever they change.

- **Gamepad IDs:** a gamepad is known by its Windows container ID, which is the same whether SDL or GameInput opens it, and in every process. Xbox controllers are read through GameInput, or through SDL's RawInput driver without it, because XInput only gives a slot number.
- **Gamepads that aren't a stream's:** a stream never opens the other side's gamepads, so setting one up for one side can't disturb the other.
- **Local game:** the coordinator starts the game itself and keeps its window in place. What it changes in HidHide's configuration and the game's volume is noted first, so a later run can undo it after a crash.
- **Ended side:** each side's black window sits just behind its stream's window, so the half shows it rather than the desktop when the stream ends. The resume screen is drawn on it.
- **Logs:** each process writes its own log, and two started in the same second get the process ID in the name. The chooser saves each gamepad's side in the `splitscreen/gamepadsides` setting.
