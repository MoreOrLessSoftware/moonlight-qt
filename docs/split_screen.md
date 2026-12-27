# Split-Screen Streaming

Stream from two hosts at once on one display, each in half of the screen, with each player's gamepad going to their own host. Windows only. Start one from Moonlight's split-screen page or from the command line.

## Requirements

- `MoonlightStream.exe` next to `Moonlight.exe`, as in every Windows install. The split screen runs in it, whichever of the two you start it from.
- Two different hosts, both paired with this client. One host can't stream two sessions to the same client, so the same host twice is refused.
- A host that makes its display match the resolution the client asks for, such as a virtual display that follows the client's mode. Each side asks for the size of its half (see [Layout](#layout)), so a host that streams its normal display would be scaled down to fit.

## Starting from Moonlight

The split-screen button in the top bar (beside Settings) opens the setup page. **Split Screen...** in a PC's menu opens it with that PC on the left, and **Split Screen with This Game...** in an app's menu with that PC and app. The page has a column for each side:

- **Host** and **App:** each side's host, from a button for each paired host that's online, and its app. The other side's host can't be picked again. Each host comes up with the app last chosen for it, or otherwise the one running there, which is marked "(running)". If another app is running, starting asks whether to quit it.
- **Resolution:** the stream's height. The width keeps its half's shape. The heights are the ones in the resolution list in the settings (720p, 1080p, 1440p, 4K, each display's own and any custom ones), plus the half's own, marked "(native)". Anything but native is scaled to fit.
- **Frame rate**, **Codec** and **Bitrate:** for that side's stream alone.
- **Match the left side's settings** (the top side's, one above the other), on the second side: it takes the first side's resolution, frame rate, codec and bitrate, and follows any change to them. It's on at first. Untick it to set them separately.
- **Launch arguments:** the host's [launch arguments](../README.md#launch-arguments), as `plugin.name=value` with a space between them, such as `playnite.game=Hades`.

Under the columns, **Layout**, **Send rate**, **Error correction** and **Stats overlay** apply to both sides. Everything else, such as audio, input, and matching the display's exact refresh rate (see [Frame Rate](#frame-rate)), comes from the settings. The page keeps what it last started with, separately from the settings, so it opens with the same split next time.

Above **Start Split Screen**, **Show command line** shows the command line that starts the same split screen (with the hosts by name), with a **Copy** button, for a shortcut or a script. **Start Split Screen** hides Moonlight while the split screen runs, and the gamepad chooser comes up first, as below. Moonlight comes back when both sides have ended, and Ctrl+Alt+Shift+E in either side quits Moonlight too.

## Starting a Split Screen from the Command Line

```
Moonlight.exe split <host1> <app1> <host2> <app2> [options]
```

The first host goes on the left (or the top), the second on the right (or the bottom). Hosts and apps are given as for `stream`: a host's name, UUID or IP address, and an app's name.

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
| `--skip-gamepad-selector` | Starts without the chooser: the gamepads given, or every gamepad on the first host |
| `--display-origin <x>,<y>` | The display to use, by its top left corner (the first display otherwise) |

Every other `stream` option applies to both streams, unless a side has its own as above: `--bitrate`, `--fps`, `--video-codec`, `--video-send-rate`, `--video-fec`, `--stats-overlay`, `--preset` and so on. The resolution and display mode options are ignored, since each side's resolution comes from its half of the display.

For example, two hosts on a 1 Gbps client network:

```
Moonlight.exe split nr200 "Virtual Display" ryzen "Virtual Display" --bitrate 200000 --fps-auto --video-send-rate 600 --video-fec 10
```

To start a different game on each host with Sunshine's Playnite plugin:

```
Moonlight.exe split nr200 "Virtual Display" ryzen "Virtual Display" --launch-arg1 playnite.game=Tinykin --launch-arg2 playnite.game=Hades
```

## Choosing Gamepads

Before the streams start, a full-screen chooser shows a card for each connected gamepad. Each player:

1. Pushes their gamepad left or right (up or down for a horizontal split), with the D-pad or the left stick, to move its card to their host. A card in the middle doesn't play.
2. Presses **Start** or **A** to confirm. The card turns green and stays put; **B** takes it back.

Pressing any button lights up that gamepad's card and gives it a short rumble, so each player can tell which card is theirs. Cards keep their row, so they don't move about when another one changes side.

Both hosts start together once every connected gamepad has a side and is confirmed. **Start** (the green button above the instructions) or **Enter** starts them straight away, whatever the gamepads say. **Back** (View / Select), **Esc** or the **Quit** button in the top right corner leaves without streaming.

The chooser remembers each gamepad's side for next time, so they're already where they were when it opens.

## Layout

Each side is a borderless window over its half of the display, and its stream's resolution is the size of that half, rounded down to a multiple of 8 (any pixels left over are split around it). A 3440x1440 display gives two 1720x1440 streams, and a 1920x1080 display split horizontally gives two 1920x536 streams. The stream isn't scaled, unless a side asks for another height (`--height1`, or Resolution on the setup page). A side at 1080p on a 1720x1440 half streams at 1288x1080, keeping the half's shape, and is scaled up to fit.

The taskbar stays out of the way of both windows, as it does for a full-screen one.

## While Streaming

- **Gamepads:** each stream uses only its own gamepads, and the host sees them as players 1, 2 and so on as usual. A gamepad that connects during the stream goes back to the side it was on before. A new one goes to the side with fewer gamepads.
- **Overlay menu:** each side has its own, opened with its own gamepads' trigger. Ctrl+Alt+Shift+O opens the one in the window with the focus.
- **Keyboard and mouse:** these go to the window with the focus. Click a side to move the focus there.
- **Audio:** both hosts play, mixed together. Mute on focus loss is turned off for split screens, since one side never has the focus.
- **Gamepads in the background:** always on for split screens, since only one window can have the focus.

## Moving the Split

**Screen Split** in either side's overlay menu gives that side 30%, 40%, 50% (even), 60% or 70% of the display, for a game that needs more room or a menu that doesn't fit. Both windows move straight away. Then:

- The larger side (both sides, back at an even split) disconnects, leaving its game running, and connects again at the resolution of its new size. Its half is black for the few seconds that takes. A Sunshine host with the Virtual Display plugin switches its display to match.
- The smaller side keeps streaming at its resolution and is scaled down to fit, keeping its shape, with black bars above and below.

A side with its own height keeps it when it reconnects, with the width following its new shape, but never goes above its new half's height unless it asked for more than its half at the start. Choosing Even (50%) puts both back at their starting size. The split isn't remembered: every split screen starts even.

## Ending

- Ending one side's stream (disconnecting from the overlay menu, Ctrl+Alt+Shift+Q, or the host ending it) leaves the other side streaming. The ended half shows the host and app with a **Resume** button. **Start** or **A** on that side's gamepads (or Enter, or a click) starts its stream again, with the same gamepads. If the split has moved since, the stream comes back at the resolution of its new size, and a Sunshine host with the Virtual Display plugin switches its display to the closest resolution it has.
- **Quit and exit** (Ctrl+Alt+Shift+E) on either side ends both, quitting the app on both hosts.
- When neither side is streaming any more, the split screen ends.

## Network

Both hosts send at the same time, and their bursts add up on the client's link. A host sends each frame's packets as fast as its video send rate allows, which without a client setting is the host's own, such as 2500 Mbps on a 2.5 Gbps host. Two hosts sending like that overflow a 1 Gbps client link even at modest bitrates, and frames are lost.

- **Video send rate:** in a split screen, each side asks for half of the client's video send rate (the setting, or `--video-send-rate`), so both together stay under it. Set it below the client's slowest link: 600 Mbps on a 1 Gbps link gives each host 300 Mbps. Without one, each host sends at its own rate.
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
- **Tested hardware:** Xbox controllers only, through GameInput and SDL. Other gamepads should work, but PlayStation and Switch pads haven't been tried with two stream processes.

## How It Works

`MoonlightStream.exe split` is a coordinator. moonlight-common-c streams one session per process, so the coordinator starts a `MoonlightStream.exe stream` process for each host. Each one gets its window's position and size, its side, its gamepads and the coordinator's local socket (`--split-rect`, `--split-side`, `--split-gamepads`, `--split-pipe`, which aren't meant to be used by hand). The coordinator and the streams send each other JSON lines over that socket: the stream's side when it connects, and its gamepads whenever they change.

- **Gamepad IDs:** a gamepad is known by its Windows container ID, which is the same whether SDL or GameInput opens it, and in every process. SDL is switched to its RawInput driver for split screens, because XInput only gives a slot number.
- **Gamepads that aren't a stream's:** a stream never opens the other side's gamepads, so setting one up for one side can't disturb the other.
- **Ended side:** each side's black window sits just behind its stream's window, so the half shows it rather than the desktop when the stream ends. The resume screen is drawn on it.
- **Logs:** each process writes its own log, and two started in the same second get the process ID in the name. The chooser saves each gamepad's side in the `splitscreen/gamepadsides` setting.
