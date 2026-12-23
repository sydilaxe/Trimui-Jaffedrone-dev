# Jaffedrone (TrimUI): enhancements and improvements

A review of the code at `ac107b1` (v0.9.1, brickio `0878bf3`). Each item gives where it lives, why it
matters and a rough size (S: an evening, M: a few days, L: a week or more). The ★ items are the ones I'd do
first.

## Done since (on `claude/vibrant-turing-toj01q`)

- The tagged song format (JDS2, `src/engine_song.c`), saved with `fsync`; the raw JDR3 .. JDR20 still load.
- `engine.c` and `ui.c` split (`engine_params.c`, `engine_harmony.c`, `engine_song.c`; `ui_midi.c`, `ui_draw.c`,
  `ui_help.c`), AGENTS.md brought up to date.
- Screens drawn for less (text, fills and shapes about half the work; only the changed rows sent; a still
  screen paced down), the screen's dim after `JD_DIM` minutes, the battery in the header; `make uibench`.
- Undo / redo (START + LEFT / RIGHT), copy / paste a string (START + UP / DOWN), help (START + X).
- Ring hits as MIDI notes (NOTE OUT, OUT 1-5 on the MIDI page, off at first).
- Sound snapshots A / B with MORPH and a crossfade over FADE (MIX; START + L2 / R2 store).
- The preset chain (SONG: L2 + X / Y a preset's bars, L2 + A starts it), on the bar line.
- Audio input through the effects (INPUT in the audio pop-up).
- Paired cells: RHYTHM's 16 rows down to 9 and SOUND's 9 voice rows to 6, settings that belong together in
  one cell that shows one at a time (B / X the first; R2 held shows the second, + B / X / Y moves it); START+X:HELP on every page's footer.

## 1. Code

### Robustness and data safety

- ★ **A save that survives a power cut** (S). `song_save` (`src/engine.c:4355`) writes `.tmp` and renames,
  but never `fflush` + `fsync`s the file or its folder. On a FAT/exFAT SD card, a battery that dies (or a
  hard power-off) soon after the 15-second autosave can leave a zero-length `jaffedrone.sav` or preset. Add
  `fsync(fileno(f))` before `fclose` and an `fsync` of the directory after `rename`. Same for `midi.cfg`,
  `jaffedrone_audio.cfg` and the stick config.
- ★ **Keep the last good save** (S). Before replacing `jaffedrone.sav`, rename the old one to
  `jaffedrone.sav.bak`; when the load fails, try the `.bak` and say so on screen. `keep_users` in
  `update.c` already covers `*.sav*`.
- **A tagged song format** (M/L). The song is the raw `Song` struct (`fwrite(&song, sizeof song ...)`), so
  every new parameter means a new magic, a frozen `SongVnn` copy and a `from_vnn` converter: there are 16
  of them now (`engine.c:53-69`, `4216-4340`), and the file is tied to the compiler's struct layout. A
  small chunked format (`JDR2` header, then `{id, count, int32[]}` chunks for `on`, `sp`, `gp`, `lfo`, `fx`,
  `prog`) with "missing = default, unknown = skip" would end the converters, let an older build open a
  newer song (ignoring what it doesn't know), and let the Miyoo build share songs again. Keep reading the
  old magics forever; write only the new format.
- **Miyoo / TrimUI song compatibility** (M, follows from the above). AGENTS.md notes the Miyoo loader
  rejects any song saved here. With a tagged format the Miyoo version could load TrimUI songs, dropping
  `GP_MIDI`, `SP_ACCENT`, the ring motion, etc.
- **Presets don't keep the room by index arithmetic** (S). `preset_load` (`ui.c:365`) saves seven
  `gp` values and restores `GP_OUTPUT + k` for k = 0..5, which silently depends on `GP_OUTPUT .. GP_MIDISTART`
  being contiguous in the enum. A `static const int room_params[] = {GP_SYNC, GP_OUTPUT, ...}` table used
  for both the save and the restore (and by the tests) would survive the next enum change.
- **Check the preset slot path length** (S). `preset_dir[400]`, paths built into `char p[512]`; fine today,
  but `snprintf` truncation is silent. Return an error (and a toast) if it truncates.

### Structure

- **Split `engine.c`** (M). 4,365 lines holding the strings, winds, struck models, rings, progression,
  scales, effects, song I/O and the old formats. Suggested split, with no change to the sound (the harness's
  "render split ... same sound" and lane checks guard it): `voice_string.c`, `voice_wind.c`,
  `voice_perc.c`, `rings.c` (Euclid, PHASE, SWING, COMP), `harmony.c` (scales, chords, progression),
  `fx.c`, `song_io.c` (+ `song_legacy.c` for the frozen formats). Shared with the Miyoo port, so do it once
  in both or keep the split as a mechanical move that a sync script can repeat.
- **Split `ui.c`** (M). 2,708 lines: input, the seven pages' layouts and drawing, presets, the MIDI map,
  the update prompt. One file per page (`ui_play.c`, `ui_rhythm.c`, ...) plus `ui_core.c` (cells, nav,
  adjust, toasts) would make page work much less risky.
- **Table-driven button bindings** (M). `action()` / `play_action()` are long nested `switch`es with
  `held[...]` checks; the combinations (START + A/B/Y/L2/R2/SELECT, L2 + ..., R2 + ...) are hard to see in one
  place and easy to collide. A `{page, modifier, button, handler, "label"}` table would also generate the
  on-screen hints and the manual's control tables, so the three can't drift.
- **`main_test.c` (3,948 lines) as several suites** (S/M). Split by area (engine, rings, ui, midi, route,
  song I/O) with a tiny runner, and let `make test` take a filter (`make test T=rings`) for faster loops.
- **Doc drift in AGENTS.md** (S). It still says JDR19 is the current song; the code is at JDR20 (the rings'
  motion). Worth a line, since it's the file agents read first.

### Performance and battery

- ★ **Draw only when something changed** (M). The main loop redraws the full 640x480 page and scales it every
  33 ms whatever happens (`main_trimui.c:1492-1525`). Most pages are still most of the time; the meters and
  ring flashes are the only animation. Track a dirty flag (input, toast, meters moved more than a pixel,
  beat), drop to ~10 fps on the still pages, and keep 30 fps on PLAY. Less CPU on the cores shared with
  nothing else is less heat and more battery on a long drone.
- **Screen dim / off while droning** (S). A drone is often left playing for an hour. After N minutes
  without a press, dim the backlight (and stop drawing); any button wakes it without acting. Keep it
  separate from MustardOS's idle, which `mux_launch.sh` holds off.
- **Show the battery** (S). A small level in the header (`/sys/class/power_supply/*/capacity`, already read
  by `sysinfo.sh`-style code) so a long session doesn't end by surprise; a toast at 15% and 5%.

### Testing and CI

- **Golden-audio regression** (M). The harness renders audio into `build/test`; store short hashes (or a
  coarse spectrum) of a few reference renders per voice type and fail CI on an unexplained change. Today the
  "same sound" checks compare the split paths with each other, not with yesterday's sound.
- **Fuzz `song_read`** (S). `song_read` already clamps every value to its `ParamDef` range after loading;
  feed truncated and random files of each legacy size through `song_peek` in the harness (or libFuzzer on
  the host) to keep it that way as formats are added.
- **Upload the harness's screenshots from CI** (S). CI runs `jd_test` and greps its results; uploading
  `build/test` as an artifact would make UI changes reviewable from the PR without building locally.

## 2. Ergonomics

- ★ **Undo** (M). There is none: a mis-press of Y on PLAY (a new random ring), R2 + Y on a preset slot
  (clears it) or an X on a slot (overwrites a preset) is gone for good. Keep a small ring of song snapshots
  (the `Song` struct is a few KB) taken before each discrete edit, and bind START + L1 / START + R1 (or
  SELECT + Y) to undo / redo, with a toast naming what came back.
- ★ **Confirm the destructive preset actions** (S). X overwrites a used slot and R2 + Y clears it on one
  press. Ask for the same press again within 2 s ("PRESS X AGAIN TO OVERWRITE 3"), as Columbia Street-style
  confirmations do; an empty slot saves at once.
- **Preset names and a bank beyond ten** (M). Tiles show scale, BPM and voice counts only. Let a preset
  carry a short name (picked from a word list, or a 12-character on-screen keyboard) and add pages of ten
  (`preset_11..`), with L1/R1 on the SONG page's slot row switching banks.
- **Copy / paste a string** (S). Copy all of string N's sound (or its rings) and paste onto another: START
  + X copies the selected string, START + Y pastes (on SOUND and RHYTHM). Building five related voices is
  currently five times the editing.
- **Fine / coarse adjust** (S). X/Y move a cell by one step with repeat acceleration; holding L2 (outside
  PLAY) could make steps ×10, and on BPM a step of 0.1 (see "Fractional BPM" below).
- **Reset a cell to its default** (S). START + X on a cell, or a double tap of A, puts the parameter back to
  `song_default()`'s value.
- **Context help** (M). The hint line at the bottom is one fixed string per page (`ui.c:1757`). Show the
  selected control's own line (what it does, its range, the buttons that act on it), and a full-screen
  button map on SELECT held for a second. Generated from the same table as the bindings (above).
- **A "panic" that also stops the rings** (S). CC 120/123 and LATCH's A let notes go; a single combination
  (e.g. START + SELECT held 1 s) that fades everything out, keys and rings, is handy on stage.
- **Remember the page and the selected string** (S). Reopen the app where it was left (page, cursor,
  string, PLAY's view) — small, but it saves a dozen presses each launch.
- **Readability at arm's length** (S/M). The Brick's 1024x768 screen shows the 640x480 page at 1.6x; a
  high-contrast theme and a larger font for the PLAY page's values would help on a dark stage.

## 3. New features

### Performance

- ★ **MIDI program change loads a preset** (S). Program change is "Recognized: no" in `docs/MIDI.md`. PC
  0-9 (on a chosen channel) → preset 1-10, loaded on the next bar so a sequencer or foot controller can
  change scenes in time. Also bank select for preset banks, once they exist.
- ★ **Ring hits as MIDI notes out** (M). The Euclidean rings are a good generative sequencer, but nothing
  goes out but clock. Send each string's pluck (and optionally bow) hits as notes on its own channel, at the
  string's current pitch, velocity from ACCENT/LOOSE, so the Brick can drive external synths and drum
  machines. A switch per string on the MIDI page (OUT CH).
- **Tap tempo** (S). BPM is set by X/Y between 40 and 200. A tap (e.g. START + SELECT tapped, or a mapped
  CC) averaging the last four taps; followers over Wi-Fi sync and the Brick link would get it for free.
- **Fractional BPM** (S/M). `GP_BPM` is an integer; the engine already runs a float tempo (`bpm_f`). One
  decimal (stored as tenths in a new param) for matching recordings and other gear.
- **Scenes / morph** (L). Two snapshots A and B of the sound (not the room), and a crossfade between them on
  a stick, a CC or an LFO — slow morphing is native to drones. Interpolate the continuous params, switch the
  discrete ones at the midpoint.
- **Preset change on the bar, with a crossfade** (M). Loading a preset now swaps the song at once; queue it
  to the next bar (or N bars) and crossfade the drone's level over the change.
- **Song arrangement / chain** (M). A list of presets with lengths in bars, played in order (and looped): a
  set list for a performance, without touching the device.

### Sound

- **Record to WAV** (M). Write the mix (and optionally the five lanes) to the SD card in the main thread
  from a ring buffer the audio path fills — the same "audio thread only fills, main thread writes" pattern
  as the log. A drone session is worth keeping, and it's the easiest way to share one.
- **Audio input through the effects** (M/L). brickio is full duplex (`bio_process_mc` gets `in`); feed an
  external line in (or a USB interface's inputs) into the sympathetic strings, body and reverb, so a voice or
  guitar can excite the drone. Keep it out of the voices (nothing may feed back into them).
- **More modulation** (M). Two LFOs with one target each. A third LFO, more than one target per LFO (with
  a depth each), and slow random walks ("drift" per parameter) suit hour-long drones.
- **Microtonal / Scala import** (M). Scales are built in (equal, just, raga, gamelan). Read `.scl` files
  from the app folder into a user scale slot (`engine_scale_cents` already carries cents).
- **Per-string octave and a quick transpose** (S). Transpose the whole song by a semitone or octave from
  PLAY (e.g. R2 + L1/R1) without touching each NOTE.

### Connectivity and sharing

- **Share presets over Wi-Fi sync** (M). Wi-Fi sync already links Bricks; let a leader send its current song
  to followers (or one preset), so a group can start from the same sound.
- **Import / export a song as text** (S, easier with the tagged format). A readable `.jdt` (key = value) for
  sharing on forums and diffing, alongside the binary `.jds`.
- **Ableton Link** (L). Wi-Fi sync is HI5-compatible; Link would join phones and laptops on the same Wi-Fi.
  Big, but the most-requested sync for this kind of instrument.

### Visuals

- **A full-screen visualizer for PLAY** (M). The quiet view shows strings and rings; a "stage" view (large
  vibrating strings, ring flashes, chord name) for when the Brick is on a stand facing an audience or
  plugged into HDMI.
- **The chord history on PLAY** (S). `engine_chord_history` exists; showing the last few chords in the
  quiet view helps when playing along.

## Suggested order

1. Data safety: `fsync` + `.bak` save, preset confirmations.
2. Undo, copy/paste a string, reset to default.
3. MIDI program change → presets; tap tempo.
4. Dirty-flag drawing, screen dim, battery level.
5. Tagged song format (then Miyoo compatibility, text export, preset sharing).
6. Ring hits as MIDI notes; record to WAV.
7. The bigger ones: scenes/morph, arrangement, audio input, Link; and the `engine.c` / `ui.c` splits whenever
   a large feature would otherwise make them bigger.
