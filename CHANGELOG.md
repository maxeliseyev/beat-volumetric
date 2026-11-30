# Changelog

## 0.16.0

- Longer and smoother return after Hold by default, so a tail that is still loud no longer swells back like a second hit about 130 ms after each one. Length now sets Release to half of Hold instead of a fifteenth: 60 ms at the default Length (was 8 ms), 15 ms at the left end (was 2 ms), 150 ms at the right end (was 20 ms). Release curve defaults to Curved, and in Custom timing Release starts at 60 ms. On a 4-minute room recording at Amount 100%, the places where the leveler made the tail rise by 4 dB or more within 10 ms went from 237 to 1; how evenly the hits come out is unchanged.
- Sessions saved in From Length timing now sound different: their Release is longer. Sessions in Custom timing keep their Release and curve.

## 0.15.3

- No more jump in gain when a hit arrives while the previous one is still held. The new hit's gain used to start from unity: if the previous hit was cut by 12 dB, the level jumped back up by 12 dB in one sample, 2 ms before the new hit, which sounded like a flam or a doubled attack. It now moves smoothly from the gain in effect. The longer the Hold (Length to the right), the more often this happened; on a 4-minute room recording it was 46 times with the default Length and 253 times with Length at maximum, now none. Nothing else in the output changes.
- Still to decide: after the Hold the gain returns to unity within the Release (8 ms by default) even when the tail is still loud, which can sound like a second hit about 130 ms after each one. A longer Release (Advanced → Timing → Custom) softens it.

## 0.15.2

- The detector no longer fires again on the tail of a ringing kick or tom. It compared each frame only with the one before, and the tail of a low tone repeats every few frames, so after every refractory interval (100 ms) a repeat looked like a new hit. Those false hits also hid real ones that came soon after: on a 50 Hz kick with a long decay, seven of eight hits were missed and replaced by false ones. Each frequency is now compared with its loudest value over the last 50 ms, and the threshold also follows the average activity, not only the median, which a tail could pull to zero.
- Expect fewer counted hits and no second small gain step after each kick or tom. Quiet hits close to loud ones are still found (a ghost note 24 dB down, 125 ms after a kick; a snare fading to -33 dB).

## 0.15.1

- The scope no longer shows a picture stitched from two moments. The audio thread used to hand frames to the editor through two slots and could overwrite the slot the editor was still copying; frames now go through a triple buffer, so every copy is one whole frame. The sound was never affected.
- After the host prepares or stops the plugin, the scope starts from an empty picture instead of keeping the last one.

## 0.15.0

- Stereo / Mono switch in the header (`channel_mode`). Stereo measures both channels and the scope shows left and right as two lines in IN and in OUT. Mono shows one line per lane and, with a stereo input, listens to the channel chosen next to it: L, R or L+R (`mono_channel`, default L+R, the former Mid). The scope shows that same signal. On a mono track the scope always shows one line. The gain is still one scalar on every channel.
- Peak is now an on/off button under Advanced (`detect_peak`): in Stereo it detects and measures on the louder channel. It is unavailable in Mono.
- `detect_source` (Stereo / Mid / Peak) is retired and not reused. Saved sessions are converted: Mid opens in Mono, Peak opens in Stereo with Peak on. Host automation of the old parameter does not carry over.

## 0.14.0

- The scope draws the gain the plugin applies as an amber envelope over both lanes: unity runs between IN and OUT, lifts rise towards IN, cuts dip towards OUT, on a ±12 dB scale. It lines up with each hit's peak, so you can see how much each hit was moved and for how long. Out Gain is not included; Dry/Wet is.

## 0.13.0

- Detect low cut knob (`detect_low_cut_hz`, Off to 500 Hz, default 20 Hz): a 12 dB/octave Butterworth high-pass on what the detector and the hit level meter hear. The audio is never filtered. Low settings keep a kick's fundamental (about 40-80 Hz) in its level; raise it on a snare or tom track so kick bleed stops triggering and counting.
- The default replaces the former fixed first-order 120 Hz weighting, which hid most of a 50 Hz kick from its level. Expect kicks to read louder than before and Auto to settle on a slightly higher target.
- The editor is 1100 px wide to fit the third main knob.

## 0.12.0

- Two main knobs: Amount (how far hits move towards the middle, the former Strength; same `strength` ID) and Length (how much of each hit is corrected, from the attack only to the whole hit). Length sets Hold (30-300 ms) and Release (Hold / 15) together; the default gives the previous 120 ms / 8 ms. New parameter ID `length`.
- Target, Level, Hold, Release, Release curve and Detect from move into a collapsible Advanced panel. A new Timing choice (`timing`: From Length / Custom) decides whether Length or the Hold/Release sliders are in effect; touching Length switches back to From Length.
- Sessions saved before 0.12.0 with Hold or Release moved off their defaults open in Custom, so they sound as before.

## 0.11.0

- In Gain and Out Gain knobs (-24 to +24 dB, default 0, double-click for 0). Input gain comes before the leveler, so it changes what the detector, the meters and the Level see; Output gain comes after the leveler and Dry/Wet, to match the result back to the session. Both glide over 20 ms so a moved knob does not click. New parameter IDs `input_gain_db` and `output_gain_db`; older sessions open at 0 dB.
- The centre meter is labelled HIT GAIN to tell it apart from the two knobs.

## 0.10.0

- New editor design: a dark instrument panel with mint for what you set and amber for what the plugin changes. Horizontal sliders show their value as a plain readout to the right of the track (click it to type a value); Target, Mode, Detect from and Release curve are segmented buttons.
- INPUT and OUTPUT peak/RMS meters with held peaks (click to reset) and a GAIN meter centred on unity for the current hit.
- The scope sits in one display panel with IN and OUT lanes. Parameter IDs and state are unchanged.

## 0.9.0

- Detect from: Stereo (default, as before), Mid or Peak. It chooses what hits are detected and measured on. The gain is still one scalar on both channels. New parameter ID `detect_source`.

## 0.8.0

- Mode: Both, Cut loud (only hits above the target are turned down) or Lift quiet (only hits below it are turned up). New parameter ID `mode`.

## 0.7.0

- Window is replaced by Hold (how long a hit keeps its corrected level) and Release (how long the level glides back to unity, 1-200 ms, default 8 ms). Release has a Linear or Curved (raised-cosine knee) shape. The `window_ms` parameter ID is retired, not reused; old sessions fall back to the defaults.
- The scope shows INPUT and OUTPUT as two separate panels. Output is yellow so it reads as the result of the leveling.

## 0.6.0

- The meter is a scroll-locked oscilloscope. The top lane is the input and the bottom lane is the output, shaded across two bars when the host reports tempo.

## 0.5.0

- Strength and Level are vertical faders. In Auto the Level fader shows the followed target and does not move by hand.
- The meter is a held gain-change history. Each bar is one hit and stays until newer hits replace it.

## 0.4.0

- Gain stays on the hit for the application window (default 120 ms), separate from the 30 ms measurement.
- The editor leads with Smoothing. Target level is shown only in Manual, and Window sets how long a hit keeps its coefficient.
- The scope uses a fixed scale and marks each hit's level before and after. A spread readout compares recent hits.

## 0.1.0

- C++20/CMake Debug/Release scaffold with a standalone DSP library and Catch2 tests.
- Deterministic synthetic hits with known onsets and peak levels.
- Offline mono/stereo WAV runner, configurable block pattern and measured CSV report.
- Streaming detector, level meter and base gain scheduler with a fixed 56 ms lookahead.
- Development AU/VST3/Standalone targets with Strength, Auto/Manual Target and Dry/Wet.
- macOS packaging script for Developer ID signing, notarization, stapling and DMG creation.
- The real-recording host matrix, sidechain, bypass/difference and final plugin IDs remain open.
