# AGENTS.md

Jaffedrone is a five-string drone instrument for the TrimUI Brick, Brick Hammer and Brick Pro running
MustardOS (Allwinner A133P: four Cortex-A53 cores, 1 GB, a 1024x768 screen), ported from the Miyoo Mini
Plus version (sydilaxe/Miyoo-Jaffedrone-dev). `make` cross-compiles two builds with zig (aarch64, glibc
2.28) against the device's SDL2: `build/brick/jaffedrone` and `build/brickpro/jaffedrone` (`-DJD_BRICKPRO`
adds the analog sticks). `make package` zips both as MustardOS application archives, the only packages built
(`Jaffedrone-mustardos-brick.muxapp` and `-brickpro.muxapp`: the app folder in `Jaffedrone/`, plus
`dist/mustardos/`: `mux_launch.sh`, `wake_screen.sh`, run through `JD_SCREEN_WAKE` once the window is up as
the Brick Pro's screen can stay dark on MustardOS, and the list glyph). `make test` renders screenshots and
audio on the host into `build/test`, built with `-funsigned-char` as plain `char` is unsigned on the device: never
keep a negative number in one. Without zig on the path, `pip install ziglang==0.14.1`.

The engine is `src/engine.c` (the voices, rings and effects), `src/engine_params.c` (the scales and the
settings' names, ranges and defaults), `src/engine_harmony.c` (the chords), `src/tuning.c` (the song's own tuning, Scala files), `src/sung.c` (the sung voices) and `src/engine_song.c` (the song file),
sharing `src/engine_int.h`; the UI is `src/ui.c` (buttons, cells, presets), `src/ui_midi.c` (the MIDI page and CC
map) and `src/ui_draw.c` (the pages drawn), sharing `src/ui_int.h`. The platform layer is `src/main_trimui.c` (SDL2: video scaled 1.6x from the 640x480 pages, the buttons of
MustardOS's "muOS-Keys" controller (the Brick's or the Brick Pro's numbering, found at run time as in Columbia Street and HI5), USB
audio, the sticks), `src/power.c` (the screen's dim after `JD_DIM` minutes, the battery's level), `src/ahead.c` (render ahead; on the TrimUI the voices and the
effects on two pinned threads) and `src/midi.c` (the keys, their expression, the CCs and the MIDI page's clock
settings). Audio, MIDI I/O, the clock, the Brick link (a follower's bottom port as a USB gadget, driven by the
leader through usbfs), the audio clock, Wi-Fi sync and the performance log are `lib/brickio`, a copy of
sydilaxe/Brickio-dev's `src/` at the commit in `lib/brickio/BRICKIO_VERSION`: update it with Brickio-dev's
`tools/brickio-sync.sh`, never by editing it here (a change belongs in brickio, where every app gets it, and
where the link's bytes are checked so the apps keep linking to each other). The sound goes through brickio's
`usbaudio` (`bio_process_mc`, every channel: reading the render ahead, or rendering under `bio_mx`, then
`src/route.c` puts the mix and the strings' lanes on the channels from the strings' routing (`uaroute`, set on the ROUTING page: the
main thread publishes it in `route_box`, the audio thread follows it with `uar_follow` and makes the table each
call); the MIX ONLY preset is the old sound exactly); `JD_AUDIO_PATH=sdl` keeps the
old SDL path (`audio_cb`): keep both working. MIDI is brickio's reader and its musical clock wired by `mclockio`
(the MIDI page's IN DIV / OUT DIV and START OUT are `mclock_set_ratio` and `mclock_set_start_out`). The engine is shared with
the Miyoo version; keep `engine_render` and the split `engine_voices` / `engine_effects` the same sound,
sample for sample (the harness checks "render split ... same sound 1"), and the strings' lanes
(`engine_effects_lanes`) never change the mix ("multichannel lanes: the mix the same with them 1"). Nothing in the effects stage may
feed back into the voices. `engine_voices` reads in steps: `voices_setup` (a block), `voices_mod` and `voices_tune` (every
`SUB` samples), `voice_tick` (a sample of one voice; `string_tick` is the string), `voices_finish`. What they share is in
`Voices` and each voice's `VoiceK`. Call `voice_tick` from one place only: from two, it isn't inlined and costs up to 8% more.

A song is saved as JDS2 (`src/engine_song.c`): "JDS2" and chunks (an id, a length, the values); a reader
starts from the defaults, takes what it knows and skips the rest. A new setting goes at the end of its enum
(never between) and needs no new format; if its default would change how an older song sounds, set it from the
count its chunk carries in `from_jds2`. The raw songs before (JDR3 .. JDR20) still load: never drop one.
`GP_MIDI` and `GP_MIDISTART` (the MIDI clock's way and START / STOP in, the MIDI page's CLOCK IN, CLOCK OUT and START IN switches) are the TrimUI's,
as are the triplet, dotted and quintuple ring rates, `SP_ACCENT` and the rings' motion (JDR20). The Miyoo
version has none of them and no JDS2 reader yet, so its loader rejects a song saved here. Like WIFI SYNC and the output, they belong to the Brick: loading a preset keeps them. The sound snapshots (`snap_*` in
`Song`, the JDS2 chunk SNAP, GP_MORPH and GP_FADE) are the song's: MORPH is applied in `ui.c` on the main thread,
only while it moves, as ordinary edits; the engine knows nothing of it. The song's own tuning is `song.own` (GP_SCALE `SCALE_OWN`, the chunks TUNE and TNAM; the TUNING page is
`src/ui_tune.c`): the engine reads the copy `engine_tuning_changed` makes, so call it whenever `song` is written by hand.
The voices by kind (`src/ui_pick.c`, A on VOICE): a new voice goes into its `kinds` table too, five a kind at most (the
harness's "voices" line finds one left out). The same file has the ready-made rhythms (START + Y on RHYTHM, `rhythms`): they set
the rings alone (`its`). The raw JDR20 song is `SongV20`, frozen:
`Song` may grow. The preset chain (`ui.c`, its bars in `chain.cfg` beside the presets) loads the next
preset in the bar's last step from `ui_tick`; `ui_keeps_time()` keeps the main loop ticking every 33 ms while it
(or a crossfade) runs. An input sent to the drone's effects (`engine_input`) feeds the effects stage
only (the sympathetic strings, delay and reverb, never the voices or the dry mix); the audio thread only copies
into its ring, and at gain 0 the sound is the same sample for sample (the harness's "input" line).

Recording (`src/rec.c`, on brickio's `wavrec`): START + R1. The audio callback gives it each block as it goes out, with the
music's place: `ahead_place`, kept for every frame made ahead, less the leveller's look-ahead (`engine_lookahead`), so a take
starts on the bar line to the frame (the harness's "recording" line). `rec_toggle` makes files: never call it under `ui_lock`.

The ROUTING page (`src/ui_route.c`, the app's own, opened from the pop-up's ROUTING row) sets the inputs, the drone's
effect order and OUT (`in_cfg`, `src/inputs.h`, `jaffedrone_inputs.cfg`) and the strings' outputs (`route_r`). The drone's OUT goes
to the audio thread in the strings' routing (`ROUTE_DRONE`, the lane after them), so both change behind one dip. The
inputs' chains (`src/inputs.c`) run in the audio callback after `route.c`, on brickio's core, not in the render ahead:
no locks, allocation or logging there. They share only the song's settings and `src/fx.h`'s DSP with the engine, whose
state they never touch; with every input OFF nothing is added, sample for sample, and brickio opens no input. An effect
is kept in the file by its number (`IF_*`): a new one goes at the end. The drone's order (`engine_set_fx_order`) at its
default is the old sound exactly. All of it is the Brick's, not the song's.

The manual (`docs/Jaffedrone-Manual.pdf`, made by `tools/mkmanual.py` from the test's screenshots, on a
drawn Brick) ships in both packages. When a function, control or screen is added or changed, add or update its
section in `tools/mkmanual.py`, run `make manual` and commit the PDF with the change. CI fails when the
manual is older than its sources (`mkmanual.py --check`).

The app updates itself from this repo's latest GitHub release (brickio's `appupdate` and `https` with Mbed TLS,
`dist/Jaffedrone/cacert.pem`; the same updater in every app): releases must be full releases marked
Latest with a `v<number>...` tag higher than the last, and the package names and the `Jaffedrone/` folder in
them must stay as they are, or installed copies stop finding their updates. An update never writes the
user's files (`*.sav*`, `*.jds`, `*.cfg`, `*.scl`, `rec/`, the logs): keep `mine` in `src/update.c` in step with any new
one. `make update-test` (CI runs it) checks it end to end. `mux_launch.sh` holds MustardOS's idle off while
the app is open (its Idle Mute would stop the sound two minutes after the last press); the block is the
same in Columbia Street, HI5, RadioScan and Conduit: keep the copies the same.

Screens are drawn in software on the main thread's cores (brickio's `gfx.c`), 30 frames a second while anything
moves: keep a frame cheap. `make uibench` (and `build/brick/jd_uibench` on the device) times each page; check it
when a page or a drawing primitive changes, and keep the harness's screenshots the same byte for byte when only
the speed should change. Only the rows that changed are sent to the screen and a picture the same as the last
isn't sent at all, so a page that stands still costs little: don't animate what doesn't need it.

The log (`src/log.c`, `jaffedrone_log.txt`) and `dist/Jaffedrone/sysinfo.sh` (`sysinfo.txt`) are for
troubleshooting and tuning on the Brick and Brick Pro. `sysinfo.sh` is shared with HI5 and RadioScan; keep the
copies the same. The audio thread only fills counters; all writing happens in the main thread.

MIDI's keys land on their own frame: `midi_raw` queues each with its arrival time, and the thread that makes the voices
cuts its piece where the next key is due (`midi_block`, `midi_block_next`), in the request (`render_keys`) or ahead of it
(`ahead_keys`, `ahead_clock`: a frame made ahead stands for its callback's time less what is made ahead). With no sound
being made they play at once. The harness's "midi keys on their frame" line checks all three ways.

Only MustardOS is built for, on the Brick (and Brick Hammer) and the Brick Pro: no TrimUI OS or Knulli packages.
