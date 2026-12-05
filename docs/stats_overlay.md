# Reading the Stats Overlay

What each line of the performance stats overlay means, based on how the figures are measured. Toggle the overlay with Ctrl+Alt+Shift+S, or choose a layout in the settings or from the overlay menu.

The overlay is refreshed about once a second. Each refresh covers the last two one-second windows, so every figure (apart from the bitrates and network latency) is a rate or an average over roughly the last 2 seconds. The same Detailed figures for the whole session are written to the log when the stream ends.

The host's figures come from the frame headers and timestamps the host sends; in [MoreOrLessSoftware Sunshine](https://github.com/MoreOrLessSoftware/Sunshine) they are set in `src/stream.cpp`. Where a figure needs Sunshine's [clock sync](https://github.com/MoreOrLessSoftware/Sunshine#latency-and-frame-pacing), that is noted; with other hosts it falls back to an estimate.

PyroWave streams are measured the same way, but some figures behave differently. These are noted under each line, and explained in more detail in [PyroWave](#pyrowave) at the end.

## Detailed

**Video stream: 119.98 FPS (3840x2160 HEVC 10-bit HDR)**  
The frame rate the host is sending: frames received plus frames lost on the way (counted from gaps in the frame numbers). Then the resolution and the codec. *HDR* or *SDR* for 10-bit streams follows whether the host's display is in HDR mode. When the game renders fewer frames than the stream's frame rate, Sunshine repeats frames to keep the rate up, and those are counted here too.  
*PyroWave:* the resolution is the one requested for the stream, as there's no FFmpeg decoder to report one.

**Video bitrate: 150 Mbps (network: 165 Mbps)**  
The first figure is the video itself: the size of each reassembled frame, without error correction or packet headers. The second is everything that arrived on the video socket (the video, FEC packets and RTP headers) plus 28 bytes a packet for the IPv4 and UDP headers, so it can be compared with what the OS reports; Ethernet framing adds another 14 bytes a packet on the wire. Both are averaged over the last 2.5 seconds, not the 2-second window the other figures use. The gap between them is mostly the error correction setting.  
*PyroWave:* a partially received frame counts its lost packets in the video bitrate, but not in the network figure. The gap between the two is usually smaller than for the other codecs, because Sunshine only adds error correction to each frame's critical packets.

**FPS incoming / decoded / rendered**  
- *Incoming*: frames that arrived complete.
- *Decoded*: frames the decoder handed over.
- *Rendered*: frames presented to the display.

Incoming below *Video stream* means frames were lost on the network. Rendered below decoded means the client dropped frames to keep up (see *Pacing jitter* below).

*PyroWave:* incoming also counts frames that arrived incomplete and were shown partially decoded. Incoming can be above decoded, when a partial frame had too little data to show or the decoder rejected a frame. For the other codecs the two normally match.

**Host latency min/max/avg: 4.1 / 6.3 / 5.0 ms**  
How long the host took with each frame, from capture to when it was ready to send, as reported by the host in each frame's header (in 0.1 ms units). In Sunshine the capture time on Windows is when the desktop presented the frame (from the capture API's present timestamp), not when Sunshine picked it up, and the end is when the encoded frame's header is written, just before its packets go out, so it covers capture, conversion and encoding. For a frame sent in parts while it encodes (NVENC and AMF), the header goes out with the first part, so Sunshine sends an estimate of when the whole frame will be done. Frames the host repeated have no capture of their own and are left out. Shows dashes when the host doesn't send it.  
*PyroWave:* always exact, because Sunshine doesn't send PyroWave frames in parts. A partial frame whose first packet was lost has no host latency and is left out.

**Network drop: 0.00%**  
Frames lost on the network, as a share of all frames the host sent. These are frames that couldn't be put back together, even with error correction, before moonlight-common-c gave up on them. With H.264, HEVC and AV1, the frames after a lost one refer to it, so moonlight-common-c also throws those away until the host sends a recovery frame (a reference frame invalidation or a key frame), and they count as drops too. One lost packet can show up as several dropped frames.  
*PyroWave:* only frames lost entirely count. A frame missing some packets is usually shown partially decoded instead, and since every frame stands alone, nothing waits for a recovery frame after a loss. Detailed adds those as *partial*, as a share of all frames the host sent: `Network drop: 0.00% (partial: 0.03%)`. See [Partial frames](#partial-frames).

**Pacing jitter: 0.10%**  
Despite the name, this isn't timing jitter. It's the share of decoded frames the client threw away instead of showing: when frames pile up in the pacer's queue (it has fallen behind the host, often because frames arrived in a burst after a network stall), or a frame skipped to clear one held up in the display's queue.  
*PyroWave:* Detailed adds the frames cut short at their deadline, as a share of incoming frames: `Pacing jitter: 0.10% (cut short: 4.10%)`. These are shown with their finest detail missing, which on a still desktop looks like the picture blurring and sharpening. Raising *Network jitter tolerance* moves the deadline later, so fewer are cut, at the cost of a little latency, and the PyroWave *Late frames* setting at Off stops them altogether. See [Partial frames](#partial-frames).

**Network latency: 1 ms (+/- 0 ms)**  
The round-trip time and its variance (in brackets) from ENet, the protocol the control stream runs over. It's ENet's smoothed estimate, at 1 ms resolution, and comes from the control connection rather than the video packets. *N/A* until ENet has an estimate.

**Frame receive time: 0.80 ms (after host)**  
How long it took to get the frame across. With clock sync (*after host*), it runs from when the host finished the frame (its capture plus its host latency, put on this client's clock) to the frame's last packet: the one-way network transit plus the time on the wire after the host finished. When the host sends a frame in parts while it encodes, most of it has already been sent by then, and that sending is counted in the host latency instead. Without clock sync, it runs from the frame's first packet to its last, which leaves out the network transit. *(after host)* is shown when most frames were measured with clock sync.  
*PyroWave:* with frame pacing, a frame still arriving at its deadline is cut short, and its receive time ends at the cut. That caps this figure, so it doesn't show how long the link really took.

**Decoding time: 2.10 ms**  
From the frame's last packet until the decoder had handed it over and, for hardware decoding, the GPU had actually finished decoding it. A hardware decoder hands a frame over as soon as its decode is submitted, so without waiting for the GPU this would understate the decode a lot. It includes any time the frame waited for the decoder thread.  
*PyroWave:* decoded in Vulkan compute. With the D3D11 renderer, this also includes handing the frame from Vulkan to D3D11.

**Frame queue/render: 1.50 / 0.60 ms**  
- *Render*: drawing the frame and the Present() call, plus the GPU finishing the drawing after Present() returned. Drawing started ahead of the decode spends the time before it waiting on the GPU, and that wait is counted in decoding instead.
- *Queue*: the rest: the frame waiting in the pacer's queues for its time to be drawn or presented. With frame pacing this is mostly the wait set by *Network jitter tolerance*; with V-Sync it's mostly the wait for the next V-blank.

Receive, decoding, queue and render are measured over the same frames (those presented, in the order they were presented), so they add up to the frame's time on the client. A frame's time ends when it was both presented and drawn: when Present() returned, or when the GPU finished drawing it, if that was later.

**Capture to present: 12.3 ms**  
The whole trip: from the host capturing the frame to the client presenting it. With clock sync it's measured directly, the host's capture time put on this client's clock, and it equals host latency + receive + decoding + queue + render. The client asks the host for its clock every 50 ms and uses the answer with the shortest round trip of the last ten. Without clock sync, it's host latency plus the time from the frame's first packet to its present, plus half the network round trip as a guess at the one-way transit (which assumes the path is symmetric, at ENet's 1 ms resolution). Either way, it ends at the present and doesn't include the display's own delay to photons. Frames the host repeated are left out.

## Basic

The same lines as Detailed, without *FPS incoming*, *FPS decoded*, *Frame receive time* and *Frame queue/render*, without the network figure in *Video bitrate*, with only the average *Host latency*, and without PyroWave's *partial* and *cut short* figures.

## Minimal and Compact

One line, with short labels:

| Label | Detailed line |
| --- | --- |
| `3840x2160 @ 119.98 FPS` | Resolution and *Video stream* |
| `Render: 119.90 FPS` (Minimal) | *FPS rendered* |
| `In/render: 119.98/119.90 FPS` (Compact) | *FPS incoming* / *FPS rendered* |
| `150 Mbps` | *Video bitrate* (without the network figure) |
| `Drop/jitter: 0.00%/0.10%` (Compact) | *Network drop* / *Pacing jitter* |
| `Cut: 4.1%` (Compact, PyroWave) | *Cut short*, from *Pacing jitter* |
| `Net: 1/0` (Compact) | *Network latency* and its variance, in ms |
| `Host: 5.0` (Compact) | Average *Host latency*, in ms |
| `HEVC: 2.1` (Compact) | The codec and its *Decoding time*, in ms |
| `Capture to present: 12 ms` | *Capture to present*, in the "with total latency" variants |

## PyroWave

[PyroWave](https://github.com/MoreOrLessSoftware/Sunshine#pyrowave) is decoded by the client's own Vulkan compute decoder instead of FFmpeg, and frames that arrive incomplete can still be shown. The notes under each line above summarize what that changes. In more detail:

### Partial frames

For the other codecs, a frame that doesn't arrive complete is never shown. A PyroWave frame can be shown partially decoded instead, in two cases:

- **Lost packets.** Packets error correction couldn't recover are passed to the decoder as gaps of their size, which is why they still count in the video bitrate. PyroWave sends the coarse parts of the image first, so a frame missing its later packets loses fine detail rather than whole areas.
- **Cut short at its deadline** (frame pacing only). The pacer works out when each frame's data must be in for it to be decoded and drawn on time: the frame's smoothed host time, plus the delay set by *Network jitter tolerance*, less how long recent frames took from their last packet to being ready. A frame still arriving then is handed to the decoder as it is, and the rest of it is thrown away as it arrives. A frame with 97% or more of its packets in by then gets up to 0.2 ms longer to finish first: most frames that nearly made it need only their last few packets, and cutting them lost detail without making them any earlier. This is why *Frame receive time* is capped. The deadline is off while the pacer is still learning the host's cadence and when the host's timestamps jump.

The PyroWave *Late frames* setting, beside the video codec in the settings and in the overlay menu, picks how far this goes. Off never cuts a frame short. Balanced, the default, cuts frames with at least half of their packets in. Smoother cuts frames with 30% in, and shows frames that lost packets with half of their blocks rather than nine tenths, so more frames are shown blurred rather than the frame before being held on screen. Both give a nearly complete frame the same extra 0.2 ms before cutting it.

Detailed counts the first kind as *partial* on the *Network drop* line, and the second as *cut short* on the *Pacing jitter* line. A partial frame is only decoded if enough of it arrived. Otherwise it counts as incoming but not decoded. A frame whose first packet was lost is dropped outright and counts as a network drop, because that packet holds the frame's header and it can't be decoded without it. A lossy or saturated link therefore shows up mostly as softer frames, with *Network drop* staying low.

### Error correction

Sunshine spends a PyroWave frame's error correction on its critical packets (the coarse parts of the image, which the rest depends on) rather than on the whole frame. That's why there is less overhead between the video and network bitrates than for the other codecs at the same error correction setting, and why losses in the rest of the frame make partial frames rather than lost ones.

### Decoding time

The decode is timed until the Vulkan decode has finished and the renderer can use the frame. With the D3D11 renderer it's timed on the D3D11 side, once D3D11 has waited for the decode, so it includes the hand-off between the two. On GPUs whose drivers can't share a fence between Vulkan and D3D11 (the log says "synchronizing with D3D11 on the CPU"), the decoder thread waits for each decode itself, which adds a little to decoding time.
