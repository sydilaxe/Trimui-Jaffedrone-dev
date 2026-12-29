# Jaffedrone

A five-string drone instrument for the TrimUI Brick, Brick Hammer and Brick Pro running
[MustardOS](https://muos.dev), ported from the Miyoo Mini Plus version. It joins an organic string drone
to an algorithmic progression. You can play it as an instrument, or let it run as a slowly changing drone
for meditation.

**Manual:** [docs/Jaffedrone-Manual.pdf](docs/Jaffedrone-Manual.pdf) shows each command on a drawing of the Brick, with the app's screens (`make manual` rebuilds it). Each [release](../../releases) also has it as a download of its own.

**Latest release:** [v1.6.1](../../releases/tag/v1.6.1) · [all releases](../../releases)

## Install

Jaffedrone is built only for MustardOS. Each release has a package for each device; the Brick Pro's adds
the analog sticks.

| Device | Package |
| --- | --- |
| **Brick**, **Brick Hammer** | `Jaffedrone-mustardos-brick.muxapp` |
| **Brick Pro** | `Jaffedrone-mustardos-brickpro.muxapp` |

Copy the `.muxapp` into the `ARCHIVE` folder at the root of the first SD card, install it
from **Applications → Archive Manager** (it lands in `MUOS/application/Jaffedrone`), then open
**Applications → Jaffedrone**. Press MENU to quit; hold it for the audio settings. By hand instead, unzip the `.muxapp` and copy its `Jaffedrone` folder into
`MUOS/application/`. The app reads MustardOS's own controller, so the buttons are as labelled whatever A/B
layout MustardOS is set to; the log names the controller it found. On the Brick Pro the screen can stay dark
after an app opens under MustardOS (it plays, but nothing shows until the power button sleeps and wakes the
device), so once its window is up Jaffedrone runs `wake_screen.sh`, which does what MustardOS does on
waking: the framebuffer blanked and unblanked, and the saved brightness applied again.
`JD_SCREEN_WAKE=` (empty) in `mux_launch.sh` turns it off. Switching the display off and on can take the
app's picture with it (the start-up screen shows, then black), so once the wake has finished the app makes
its renderer again; it also does when SDL reports the picture lost or drawing fails. `JD_SCREEN_REBUILD=0`
skips the planned rebuild. The log's `screen:` lines follow all of this: the first frame, the wake, the
first page after the start-up screen, window events, rebuilds and any drawing errors.

With a card mounted, `make install SD=/path/to/card` does the same from a build (add `DEVICE=brickpro` for
the Brick Pro).

### Updates

Jaffedrone updates itself, as Columbia Street does. A few seconds after it starts (once Wi-Fi is up) it asks
GitHub for this repo's latest release, and tries again every minute, five times in all, if it can't reach it.
When the release is newer than the app, a prompt covers the page: **A** downloads the release's package for
this device (the Brick's or the Brick Pro's), puts the new files in place and restarts Jaffedrone; **B** (or
MENU) closes it, and it is offered again next time. The sound keeps going under the prompt. Your song
(`jaffedrone.sav`), presets (`*.jds`), Scala tunings (`*.scl`), MIDI map and settings (`*.cfg`) and the logs are never touched; files
that haven't changed aren't written; and every new file is written and checked beside the old one before any
is replaced, so a failed or broken download changes nothing. The log says what was found
(`update: the latest release is v…`). `JD_UPDATE=0` in `launch.sh` turns the check off (an update replaces
`launch.sh`, so set it again after). A copy from before 0.7.0 has no updater: install 0.7.0 or later once by
hand.

### MustardOS's idle

Two minutes without a press, MustardOS dims the screen, drops the processor to its slowest and, with
**Idle Mute** on (its default), mutes the sound; later it can put the device to sleep. A drone is played with
the hands off, so the sound would stop a while after the last press and come back with the next. While
Jaffedrone is open, `mux_launch.sh` asks MustardOS not to: it sets MustardOS's `idle_inhibit` (again every
2 s, as MustardOS's idle watcher clears it when the buttons go quiet) and its `caffeine` flag, and gives both
back when Jaffedrone closes. An empty file named `no_keep_awake` in the app folder leaves MustardOS's idle as
it is. The log notes when MustardOS goes idle anyway, and when the headphone jack goes in or out.

## The strings

Each string is a Karplus-Strong loop with the Jaffe-Smith extensions:

- an allpass for fine tuning;
- a damping filter for brightness;
- a loop gain for decay.

A noise "bow" keeps the string ringing, held in check by the loop's own level. Per string:

- **FOLD:** a wavefolder on the string's output.
- **STIFF:** dispersion, for an inharmonic, bell-like tone.
- **POS:** the pick position.
- **BUZZ:** a jawari-like bridge. A strong note buzzes, and the buzz blooms and fades as the note decays, as
  on a tanpura or sitar.
- **HARM:** a light touch at a node, like a harmonic on a guitar or a flageolet on a violin. Touching at a half,
  a third, a quarter or a fifth of the string brings out the 2nd, 3rd, 4th or 5th harmonic, which blooms out
  of the note with a glassy tone.

Shared by all five strings (SOUND page, bottom rows):

- **COUPLE:** sympathetic resonance. The strings share a bridge, so each one hears the others, and an
  untouched string tuned to a harmonic starts to ring.
- **BODY:** five resonant modes under the strings. Choose a body type:
  - **WOOD:** a wooden box.
  - **GOURD:** a gourd, like a tanpura's.
  - **BRONZE:** rings inharmonically, like a gong.
  - **TUNED:** resonates on the overtones.
  - **METAL, CERAMIC, GLASS:** the wind materials as a body (see BORE below).

  BRONZE, TUNED and METAL follow the root note.
- **BLEND** and **TYPE 2** (R2 + B / X on BLEND) turn the body into another. Each of its resonances slides in pitch
  and in how long it rings, from TYPE (OFF) to TYPE 2 (100), so in between it is a body of neither kind. An LFO with
  **TO** on **BODY** sweeps it, half its DEPTH either way: BLEND 50 and DEPTH 100 go the whole way and back.
- **BORE:** what the wind voices are made of (see Wind).
- **TONE:** the master lowpass.

## Wind

Each voice can be a string or a wind. The **VOICE** row at the top of the SOUND page sets it per column:
STRING, or one of the seven wind voices below. So voice 1 can be a bowed string and voices 2 and 3 a reed and
a bansuri. The rows under each column follow its voice: a wind column shows BREATH, AIR, EMBOUCH and so on,
and its rings show TONGUE and BREATH on the PLAY page. Everything else is shared: the progressions, the
sympathetic strings, the mix and the effects. Changing a voice while it sounds starts it afresh with a short
fade in.

**A** on VOICE opens the voices by kind: **STRING**, **REEDS** (LIP, REED, DOUBLE, FREE), **FLUTES** (FLUTE, RECORDER,
BANSURI), **GONGS** (GONG, BONANG, BOWL, GLASS), **PANS** (HANDPAN, STEELPAN, TONGUE, GENDER), **DRUMS** (DRUM, CYMBAL,
CHORD, ALIEN) and **SUNG** (BASS, TENOR, SOPRANO, CHOIR, THROAT). LEFT / RIGHT pick the kind and UP / DOWN one of its few
voices, plucked as you come to it; L2 plucks it again and L1 / R1 go to another string. **A** keeps them (one step to
undo), **B** puts back what was there. L2 + A mutes the string on this row.

A wind voice is a bore: a waveguide closed by a loss filter, driven at the mouthpiece by an exciter:

| Exciter | Like | How it sounds |
|---|---|---|
| LIP | brass, conch, didgeridoo | the lips buzz near the note and let breath through as they open |
| REED | clarinet | a single vibrating reed on a cylindrical bore: hollow, odd harmonics |
| DOUBLE | oboe, shehnai, duduk | a stiffer double reed on a full bore: reedy, nasal, all harmonics |
| FLUTE | concert flute | an air jet blown across an edge |
| FREE | sheng, harmonium | a free reed sounding at its own pitch into a short pipe |
| RECORDER | recorder | a duct-guided jet: steady and sweet, with a chiff on each attack |
| BANSURI | Indian bamboo flute | a longer, breathier transverse jet |

**BORE** (the shared row) sets what every wind voice is made of: the walls' losses and a little wall
dispersion. The body TYPE has the same materials, for a body that matches.

- **WOOD:** warm and soft.
- **METAL:** bright; as a body, it rings at the root.
- **CERAMIC:** an earthen hollow, like an ocarina.
- **GLASS:** pure and sparkling, with high, long resonances.

A wind voice's controls take their wind meanings:

| Strings | Wind | |
|---|---|---|
| BOW | BREATH | steady blowing pressure (0 = only tongued notes and the hand) |
| DECAY | AIR | breath noise |
| STIFF | EMBOUCH | lip tension, reed opening or jet length: the edge of the tone |
| POS | VIBRATO | breath vibrato, a little different on each voice |
| BUZZ | GROWL | a rasp in the breath |
| HARM | REG | the register: 1st to 5th |

The pluck ring becomes **TONGUE**: each pulse is a tongued note. The tongue stops the air for an instant,
then a quick push of breath comes through with a burst of breath noise; lips buzz harder at the start, a
growl blooms, and the flutes chiff. The note holds for most of a step and falls back. The bow ring
becomes **BREATH**: it swells the blowing. Flutes, recorders and bansuris sound an octave higher than the
strings, as flutes do. Each voice is checked by the test harness: every exciter in every material plays in
tune within a few cents over three octaves. The lip voice listens to itself and lips its pitch onto the note,
as a player does.

## Struck voices

The VOICE row also offers twelve **struck** voices: each a physical model of a vibrating body, its resonant
modes struck by a mallet or bowed. **R2 + B / X** on VOICE jumps between the families (strings, winds,
struck, sung) without opening the list; B / X alone step one at a time.

- **The mallet** is a mass on a spring that meets the surface where it strikes, pushes while compressed and
  leaves on its own: a hard mallet makes a short, bright contact, a soft one a long, dark push, and it can
  bounce back for a second touch. START + L2 drops a hard mallet that bounces, each rebound lower and sooner.
- **The bow** is stick-slip friction at a point: the surface catches on the bow and slips, and the modes it
  meets grow until they sing, as a rubbed singing bowl or a bowed cymbal does.
- **The touch** (L2 + R2, or B in LATCH): a finger damps the fundamental; the next mode rings and the bow
  sings it.

| Voice | | Modes, over the fundamental |
|---|---|---|
| GENDER | gamelan metallophone bars | rectangular-bar modes 1, 2.76, 5.40, 8.93 and the harmonic partials makers shape in (Sethares); paired, beating (ombak) |
| BONANG | gamelan kettle gongs | 1, 1.52, 3.46, 3.92 (as commonly cited); paired |
| GONG | a large gong | low partials, pairs beating near 3 Hz as measured on a Balinese gong ageng |
| BOWL | a singing bowl | 1, 2.9, 5.7, 9.1 (Inácio, Henrique and Antunes), split pairs beating slowly |
| HANDPAN | a handpan note | 1 : 2 : 3, fundamental, octave and compound fifth, as tuned |
| STEELPAN | a steel pan note | 1, 2, 3, 4, 5, brighter |
| TONGUE | a steel tongue drum | a bar clamped at one end: 1, 6.27, 17.5, so nearly pure |
| CYMBAL | a cymbal | a thin plate's dense series, about n^1.5, as measured |
| DRUM | a drum | an ideal membrane: 1, 1.59, 2.14, 2.30, 2.65, 2.92, 3.16, 3.50 |
| GLASS | a glass harmonica, a crystal glass | a thin pure shell, long and made to be rubbed |
| CHORD | no instrument: a metal body tuned to the scale | its modes are the current scale's notes stacked in thirds, so it rings as a chord in tune with the drone |
| ALIEN | no instrument: an impossible metal | modes a golden ratio apart, evenly spaced in pitch yet never harmonic, shimmering slowly |

They are physical models, but not limited to the instruments they start from:

- **RING** runs from a short thud to ten minutes. Above 95 a struck voice becomes a **metal drone** that
  hardly fades (the display reads DRONE at the top), and at long rings the upper modes keep their shimmer
  almost as long as the fundamental.
- **STRETCH** pulls the partials apart, gently at first and far at the top, into clangor no body has.
- FOLD, SPOT, SING and the bow push further still: a bowed ALIEN, a stretched CHORD struck hard, a glass
  bowed on its third mode.
- Each struck body has its **own limiter**: strike after strike on a long ring cannot pile up past a ceiling;
  its peaks are held and its modes ease down together, so the tone stays.

A struck voice's controls: **RING** (how long it rings, in seconds; DRONE at the top), **MALLET** (soft felt to
hard), **STRETCH** (pulls the modes apart: more clangor), **SPOT** (where it is struck and bowed: which modes speak), **SIZZLE** (a rattle
that follows the ring), **SING** (the mode the bow favours) and **BOW** (bow pressure). The pluck ring
strikes and the bow ring bows; LATCH, RELEASE and ATTACK work as for strings.

## Sung voices

After the struck voices, VOICE has five that **sing**. Each is a model of a voice: the pulses of the vocal folds
through the resonances (formants) of a throat and mouth, so the vowel is a setting you can slide. Nothing is sampled.

| Voice | |
|---|---|
| BASS, TENOR, SOPRANO | one singer, with the formants of that voice and a vibrato that comes in on a held note |
| CHOIR | four singers on the note, each a few cents apart and drifting, with a vibrato of their own |
| THROAT | overtone singing: a tight drone with one of its harmonics whistling above it |

| Strings | Sung | |
|---|---|---|
| BOW | BREATH | how strongly the voice holds its note (0 = only syllables and the hand) |
| DECAY | AIR | breath in the voice, to a whisper |
| BRIGHT | BRIGHT | from a soft voice to a pressed one that carries |
| STIFF | HEAD | the size of the head: up to a giant's, on the same note |
| POS | VOWEL | OO, OH, AH, EH, EE, sliding from one to the next |
| | HARM | (THROAT, in VOWEL's place) the harmonic that whistles, the 4th to the 16th |
| BUZZ | RASP | every second pulse weaker: a growl an octave below, as in Tuvan kargyraa |
| HARM | REG | the register: 1st to 5th |

The pluck ring sings a **syllable**, the lips closed on an M and opening into the vowel; START + L2 rolls an R. The
bow ring holds the note. L2 + R2 (B in LATCH) jumps to the falsetto, an octave up. An LFO with **TO** on **VOWEL**
moves every sung voice's vowel, and VOWEL can be put on a MIDI CC or the Brick Pro's right stick (in THROAT, that
plays the overtones as a melody). A voice on AURA's LISTEN rings with what the others play into its mouth.

## AURA: voices that listen

AURA lets voices hear each other, and some sound only from the others, as if they stood side by side in one room: a gong humming
along with a flute, bowls singing when a reed plays, a string ringing in sympathy. On the MIX page each
voice has an **AURA** setting:

- **SEND**: it plays, and its sound goes into the air (the default).
- **LISTEN**: it is never bowed, blown, struck or plucked (its rhythms, the shoulders and LATCH leave it
  alone); it sounds only from what reaches it.
- **BOTH**: it plays, and hears the others too: their sound moves its string, reed or body while it plays.
- **OFF**: it plays, out of the air.

**AMOUNT**, under AURA at the left of the effects, sets how strongly the listeners respond (OFF to 100).
Each voice stands where its PAN puts it, across a stage of about 3 m: a player's sound reaches a listener
later (343 m/s) and fainter the further apart they are. A listener rings where its own modes meet the
players' notes, so struck bodies with a long RING (bowls, gongs, glass) sing most; a wind makes a faint
listener. BOTH is gentler than LISTEN: with all five voices on it, a drone thickens and its quiet voices come
forward. The sound goes one way through the air, so it never comes back round: a BOTH voice hears the SEND voices and
the BOTH voices before it (by voice number); a LISTEN voice hears all of those and the LISTEN voices before
it. Voice 1 on BOTH therefore hears only voices on SEND. The stage above AMOUNT draws who hears whom.
With every voice on SEND, AURA does nothing. Delay, reverb and binaural come after, on everything.
`tools/proto/air_sweep.c` checks hundreds of random combinations for runaway; `air_requested.c` renders
example ensembles.

## Undertones

SUB (MIX page) gives every voice, string or wind, undertones that ring beneath it. Every n-th cycle of the
voice strikes a resonance n times lower, so the undertone follows the voice's pitch and dynamics.

- **SUB:** how loud. At high settings the undertone is lightly saturated, adding overtones so it is heard
  even on the Brick's small speaker, which plays little below about 200 Hz. Headphones bring out the full
  depth.
- **SUB DIV:** an octave below (OCT), a twelfth below (12TH), two octaves below (2 OCT), or the octave and the
  twelfth together (OCT+12).
- **SUB RES:** how long the undertones ring, from a short thump to a long resonant hum.

## Sympathetic strings

Up to 12 extra strings that are never played. Like a sitar's taraf, they ring only when the main strings
sound their pitches through the bridge, adding a halo around the drone. On the SOUND page:

- **SYMP:** how many (0 turns them off).
- **S TUNE:** how they are tuned. In the two chord modes they retune by themselves at every chord change.
  - **SCALE:** the degrees of the scale, rising.
  - **CHORD:** the notes of the current chord.
  - **CHORD+:** the chord plus the scale tone above each chord note (9ths, 11ths, 13ths).
  - **DRONE:** root and fifth, like a tanpura.
  - **FIFTHS:** a stack of fifths from the root.
- **S OCT:** their octave, from one below the root to two above.
- **S LEVEL** and **S RING:** how loud they are, and how long they ring.

Each tuning repeats within two octaves. A second pass over the same pitches is detuned a few cents, so doubled
strings shimmer against each other.

## Latch: play each string by hand

PLAY MODE (START + A, or on the SONG page) switches between **RINGS**, where the Euclidean rings play the
strings, and **LATCH**, where the rings rest and you play:

- Every string starts silent. On PLAY, pick a string with left and right, then **L2** plucks it or **R2**
  bows it (a wind voice: tongue or blow). Either way it keeps droning, sustained by the bow or breath, with
  no need to hold the button.
- Press **L2 or R2 again** on that string and it lets go, fading over its own **RELEASE**: 0.05 s for a
  clipped stop up to 20 s for a long dying ring. Up and down set the selected string's RELEASE (it is also
  on the MIX page, in place of GATE).
- A pluck starts at once; a bow swells in over the string's **ATTACK** (0.05 to 10 s, 1.8 s at first): **Y /
  X** make the selected string's ATTACK shorter / longer. **A** lets every string go.
- Hold **B**, or **L2 and R2** together (either first), and the selected droning string sounds its next
  harmonic up (a wind voice overblows); let go and it comes back. **START + L2** drops the mallet on it
  instead of plucking. R2 held for a quick sound change (R2 + a d-pad direction, X, Y, A or B) puts the
  string back as it was before R2 was pressed.
- None of this needs the drone started: with it stopped, a plucked or bowed string still drones. Stopping
  the drone (a START tap) lets every latched string go, each fading over its RELEASE (**A** lets all go
  without stopping it). Keys latched from MIDI are the controller's to let go.
- Each column shows a board with a shed-roof top that fills while its string drones and drains as it fades,
  with the word PLUCKED, BOWED or FADING.

LATCH and the RELEASE times are saved with songs and presets.

## Rhythm: two rings per string

Each string has two Euclidean rings (steps, pulses, rotation) that share one step length (RATE), straight,
triplet, dotted or quintuple, as on RadioScan: a note value (1/32, 1/16, 1/8, 1/4, 1/2, 1 bar, 2 bars) in a feel
(straight; triplet 1/32T to 1/2T; dotted 1/16. to 1/2.; quintuple 5/32, 5/16, 5/8). A new step length takes over
on its own next step and the ring goes on from where it was, so a change never jumps mid-pattern. Each string keeps its own time, so five strings play real polyrhythms: eighths against
eighth triplets, sixteenths against quintuple 5/16ths. The default song keeps it gentle: string 1 plucks every half note, string 2 3 in 8
on eighths, string 3 2 in 3 on quarter triplets (three against two, slowly), string 4 only drones and string 5
plucks 2 in 5 on 5/16ths, now and then.

- **The pluck ring** plucks the string on its pulses. The first pulse of each cycle is a little stronger.
- **The bow ring** swells the bow in and out on its pulses, so the string breathes. With the bow ring off, the
  bow plays continuously.

Each ring can be switched on and off and has a **CHANCE**: how often each pulse actually plays. Below 100%
the patterns breathe instead of looping exactly. The bow ring's swells follow its pulses closely (about a
fifth of a step to swell in or out), so a bow rhythm reads as pulses.

Each string has an **ACCENT** (MIX page, 0-100): how hard its pluck ring's hits stand out of the drone. On
each hit the bow lifts for a moment and the hit is louder, pushed out for about 70 ms. At 0 the hits sound
as they always did; songs from before it load with 0.

### Motion (RHYTHM page)

The rings can move on their own, as AmbleLite's percussion lanes do, so a pattern breathes and drifts instead
of looping exactly. All four are 0 in a song saved before this version, which plays as it did; the default song
moves a little (string 2's pluck ring turns every 8 bars, string 5 lilts loosely).

- **P PHASE / B PHASE:** the ring turns on one step every 16, 8, 4, 2 or 1 bars, so strings drift against each
  other and come back in line, as in Reich's phasing. START brings every ring back to where it was. On PLAY the
  pattern visibly swings round as it turns.
- **SWING** with a **FEEL:** each hit held back by up to half a step, in a shape over four steps: SWING (the
  2nd and 4th late), LILT (0, 1/2, 1/4, 3/4 of the way), DRAG (later and later) or LIMP (only the 3rd).
- **LOOSE:** the hits a little late at random (up to about 15 ms) and their strength more varied.
- **COMP** (interlock, like a gamelan's paired parts): the pluck ring listens to the previous string's pluck
  ring (string 1 listens to string 5). **AVOID** leaves out each hit that lands with one of that ring's, so
  the two weave instead of doubling. **FILL** plays each of its own steps on which that ring is silent,
  whatever its own pulses. It hears that ring as set (its pulses, if it's on and not muted), not its own COMP
  or CHANCE.
- **B RATE:** the bow ring's own step length. SAME follows RATE, as before. On PLAY, L2 + left / right and
  L2 + B with the bow ring selected set it; back on the pluck's rate it is SAME again.
- **B LEN:** how long each bow pulse holds the bow open. STEP is as before (until the next step); 1/4, 1/2 or
  3/4 of a step gives short swells; 2, 3, 4 or 8 steps hold it through the rests that follow.

The LFOs (COMPOSE page) can move the rings too: with **TO** on **SWING**, **LOOSE** (up or down by up to
half the depth), **PULSES** or **ROTATE** (each ring up to half its steps either way, every string alike, the
song's values in the middle). The rings take the change on their next steps.

The RHYTHM page also has every ring setting of every string to the number (RATE, steps, pulses, rotation,
phase, COMP, B RATE and B LEN); B / X lower or raise a row, Y rolls the dice on it and A on a ring's rows switches that ring.
Its blocks are headed PLUCK, BOW and GROOVE, so the rows there are named without the P or B. Under PLUCK and BOW each
string's pattern is drawn as it plays: a block for a pulse, a line for a rest, the step playing lit, grey for a ring that is off.

**Ready-made rhythms** (START + Y on RHYTHM): rings for all five strings at once, to start from. UP / DOWN go through
them, each heard at once if the drone plays (START plays it) and drawn under the list, two bars a string:

| Rhythm | |
|---|---|
| HELD | no plucks: every bow holds |
| TIDE | the bows swell one after another |
| ROUND | plucked in turn, as a tanpura is |
| FALLING | five notes run down, then a rest |
| INTERLOCK | two strings play in each other's gaps, over slower ones |
| CROSSED | 2, 3, 4, 5 and 7 against each other |
| DRIFT | one pattern, slowly pulled apart |
| HEARTBEAT | the low bows pulse and a high note answers |

They set each string's RATE, its two rings, their PHASE, COMP and B RATE; its note, voice, chances and groove stay.
**A** keeps the rhythm (one step to undo), **B** puts yours back.

**The lanes** (START + Y on PLAY, again for the rings): every string's two rings as lines of hits in time,
half a bar behind and a bar and a half ahead of the playhead, so the rhythms can be read against each other.
Pluck pulses are diamonds (a hit COMP leaves out is a small ring), bow pulses are bars as long as they hold,
and a bow ring that's off is a steady line. Every PLAY control still works there.

Each string also has a **GATE** (MIX page): how far its sound follows its own bow ring. At 0 the bow ring
only shapes the bowing; at 100 it gates the string's level as well. This replaces the old master gate.
You can always pluck or bow a string by hand on top of the rings, and mute any string from the PLAY page.

## Tunings and progressions

`SCALE` (DRONE page, or R2 + left/right on PLAY) sets the tuning. Each string's `NOTE` counts degrees of the
scale above the root.

| Scale | Tuning | What SELECT and CHANGES do |
|---|---|---|
| EQUAL | 12-tone equal temperament | chords from the Dorian mode |
| JUST MAJOR, JUST MINOR | 5-limit just intonation | chords stacked from the scale |
| HARMONICS | the 8th to 15th overtones | the same; sevenths are pure 4:5:6:7 |
| PENTA JUST, SEPTIMAL | just pentatonics (5-limit, and 7-limit with 7/6 and 7/4) | the same |
| YAMAN, BHAIRAV, KAFI, BHUPALI, MALKAUNS | ragas in just (shruti) ratios | a tanpura below (Sa and Pa, or Ma for Malkauns); the upper strings wander a step or two at a time |
| SLENDRO, PELOG, SELISIR | Javanese and Balinese gamelan tunings | a gong tone, a kempyung pair and a beating unison pair (ombak) move in parallel |
| BEGBEG, SEDANG, TIRUS | Balinese gong kebyar (see below) | the same as the gamelan tunings |

**Balinese tunings.** No two Balinese gamelan are tuned alike, but gong kebyar tunings fall along a range
that Andrew Toth described from measuring every key of 49 gamelan across Bali. Three profiles mark it, in cents
above ding (as reproduced by Vitale and Sethares,
[Balinese Gamelan Tuning: The Toth Archives](https://iftawm.org/journal/oldsite/articles/2021b/Vitale_Sethares_AAWM_Vol_9_2.pdf)):

| | ding | dong | deng | dung | dang |
|---|---|---|---|---|---|
| BEGBEG | 0 | 120 | 234 | 666 | 747 |
| SEDANG | 0 | 136 | 291 | 670 | 804 |
| TIRUS | 0 | 197 | 377 | 724 | 828 |

BEGBEG has the closest small steps and the widest gaps; over the 20th century many gamelan were retuned
toward it. TIRUS is the older, more even shape, and SEDANG lies between. Balinese instruments are also
played in pairs tuned a few hertz apart (pengumbang and pengisep), whose beating, *ombak*, gives the
shimmer: Toth's gamelan beat at about 6 to 10 Hz. Binaural MODE OMBAK plays that beat for both ears.

### Your own tuning

**A on SCALE** (COMPOSE or SONG) opens the TUNING page: the scale playing, a note a row, in cents above the root,
with the scale drawn beside it and how far the note is from the nearest pure interval.

- **B / X** move a note a cent (**L2 + B / X** a tenth). **Y** makes it the nearest pure interval (9/8, 5/4, 7/4 ...).
- **A** plays the note on a string; **L1 / R1** choose which.
- **R2 + A** adds a note above the one selected, **R2 + Y** takes it away: 2 to 12 notes.
- **OCTAVE** is where the tuning repeats: 1200 cents, or stretched, as gamelan are, or not an octave at all (600 to 3600).
- **MOVES AS** is what SELECT and CHANGES do in it: CHORDS, RAGA or GAMELAN, as in the table above. With 12 notes and
  CHORDS, MODE chooses the chords as in EQUAL.
- **FILE** steps through your Scala files, playing each as you come to it. Put `.scl` files in the `scales` folder in
  Jaffedrone's own (`MUOS/application/Jaffedrone/scales`, made when the page is first opened). Files with
  more than 12 notes can't be played.

The built in scales never change: the first change makes a tuning of the song's own (a `*` after its name), which is
saved in the song and its presets and comes last on SCALE. START + LEFT / RIGHT undo and redo here too, and KEY LOCK
holds it.

How the chord progressions move, and the COMPOSE controls that shape them:

- **Root motion** is mostly by fourths and fifths. **MOTION** sets the rest: low favours thirds, which keep two
  notes in common, so changes are calm; high favours steps and distant moves. For ragas it sets how far a
  voice may wander; for gamelan, how far the block moves.
- **Chord types:** triads, sevenths and suspensions. **COLOR** sets how often sevenths and suspensions
  appear; for gamelan, how widely the beating pair is tuned apart.
- **Going home:** the further the progression wanders, the likelier it returns to the tonic. **HOME** sets
  how strong that pull is; for ragas it draws voices back to Sa and Pa.
- **Voice leading:** each string moves to the nearest chord tone in its own register. Common tones stay, and
  the bass sometimes holds as a pedal.
- **EVOLVE:** the chance that a chord change also nudges one string's rhythm: a ring rotates, gains or loses
  a pulse or a step, or a bow ring starts or stops breathing.
- **CHANCE:** the chance that a scheduled change (CHANGES) actually happens, so the harmony sometimes stays
  longer.
- **RELATE:** how many of the notes now sounding the next chord must keep: FREE, 1 TONE or 2 TONES. With 1
  or 2, every change grows out of the one before. For ragas, RELATE holds that many upper voices still; for
  gamelan, the block moves by kempyung so one tone stays.

Note names are shown in each scale's own language:

- Western scales: note names with the cents offset from equal temperament, for example `C#3-14`.
- Ragas: sargam (`Sa Re Ga MA Pa`). Lowercase is komal, `MA` is tivra, `'` is the octave above and `,` the
  octave below.
- Gamelan: `ji ro lu`… for Javanese and `ding dong deng dung dang` for Balinese.

Changing the scale moves each string to its nearest degree in the new tuning.

- **SELECT:** the next chord.
- **CHANGES:** chords move on their own every 1 to 16 bars (8 by default).

The strings are not re-plucked on a change. They keep ringing and slide to the new notes over the GLIDE time.

## Pages

- **PLAY:** the five strings, each with its pluck ring and bow ring drawn as polygons. The steps are the
  corners, and the pulses are joined into an inner shape that lights on each pluck and fills as the bow swells.
  The band at the top shows the scale, the current chord and the bars until the next change.
- **The quiet view** (START + R2 on PLAY): only the five strings and their rings, for meditation.
- **The lanes** (START + Y on PLAY): every ring as a line of hits in time (see [Motion](#motion-rhythm-page)).
- **RHYTHM:** every ring setting of every string to the number, and their motion: PHASE, COMP, B RATE,
  B LEN, SWING, FEEL and LOOSE (see [Motion](#motion-rhythm-page)). Each ring also shows its step length under it on PLAY, and a dot
  sweeps round it from the step sounding to the next.
- **SOUND:** tone and sound shaping. The engine, exciter and material at the top, then each string's note,
  harmonic touch, bow, decay, brightness, fold,
  stiffness, pick position and buzz, then coupling, body, its BLEND, the winds' bore, the sympathetic strings and tone.
- **COMPOSE:** the algorithmic side. On the left, the scale is drawn as a polygon, each degree at its true
  angle in the octave. The current chord is a shape inside it, the sympathetic strings are dots outside, and
  below are the chord, the chords before it and the bars until the next change. On the right: scale, root,
  voicing, changes, CHANCE, glide, tempo, MOTION, HOME, COLOR, EVOLVE, RELATE, drift, Wi-Fi sync and the
  three LFOs: each has a RATE, a SHAPE, what it moves (TO) and a DEPTH.
- **SONG:** ten presets, the chord memory, key lock and mode, and the drone's attack and release.
- **MIX:** each string's level, pan, gate, accent and AURA with a meter, master, the sympathetic strings' level, the
  undertones (SUB, SUB DIV, SUB RES), then delay,
  reverb and binaural.
- **MIDI:** which channel each voice listens on, how the keys play (their channel, velocity, what
  aftertouch and the mod wheel move, the bend range, pluck or bow, hold or latch, shift, snap to the scale,
  how many at once), the MIDI clock (CLOCK IN, CLOCK OUT, START IN, START OUT, IN DIV, OUT DIV) and the CC map,
  with MIDI learn (see
  [USB: MIDI and audio](#usb-midi-and-audio)).

## Song: presets, chord memory, key

The SONG page holds:

- **Ten presets.** Each keeps everything: the sound, the rings, the tuning and the progression memory. Choose a
  tile: **A** loads it, **X** saves the current song to it (over a used one: X twice), **Y** names it (A on NAME
  opens the keyboard, START is done, START again saves), and **R2 + Y**, twice, clears it (once more on the empty
  tile brings it back). Each tile shows its name (its scale until it has one), engine and tempo, and a mark if it
  holds a progression. Loading a preset keeps the Wi-Fi sync and output settings.
- **Chord memory.** Set **PROG** to RECORD and each chord change is kept, starting from the chord sounding now,
  up to 16. Set it to PLAY and SELECT or CHANGES steps through the kept chords in order, round and round.
  FREE goes back to the algorithm. R2 + Y on PROG clears the memory. The kept chords are shown as tiles, with
  the one playing highlighted.
- **KEY LOCK and MODE,** for playing with others in a fixed key. MODE chooses the mode the chords are drawn
  from in EQUAL: Ionian, Dorian, Phrygian, Lydian, Mixolydian, Aeolian or Locrian. AUTO is Dorian, as before.
  KEY LOCK keeps the root, scale and mode from changing, even from shortcuts, and tunes every chord exactly
  (no random fine detune, no gamelan beating).
- **ATTACK and RELEASE:** how the drone fades in and out when START starts or stops it, from 0.02 to 10 seconds.
- **OUTPUT: stereo, or mono + clock** for syncing other gear, as on HI5. **MONO+CLK** puts the sound in mono
  on one side of the headphone jack and clock pulses on the other; split it with a stereo-to-two-mono cable.
  **CLOCK ON** picks the side (RIGHT by default), **PPQN** the pulses per quarter note (1, 2, 4, 8, 16, 24 or
  32: 2 for Pocket Operators and Volcas, 24 for DIN sync) and **PULSE** the width (1 to 20 ms, 5 by
  default). The pulses run only while the drone plays, fall on the beat (they leave with the sound, after the
  leveller's few milliseconds of look-ahead) and follow tap tempo and Wi-Fi sync. In mono + clock every
  string's PAN, the sympathetic strings' spread and AURA's seating play from the centre; the settings are kept
  and come back with STEREO. Binaural summed to mono is OMBAK. Presets keep the output settings you have.

## Recording

**START + R1**, on any page, records what you hear; START + R1 again ends it.

- The files are `rec/JAFFEDRONE_001.wav` and on, in Jaffedrone's folder: 16-bit stereo. None is ever written over, and an
  update keeps them.
- With the drone running it begins on the next bar line, to the frame, so a take ended by ear is easy to loop. Until then
  the light in the header blinks; then it is red, with the time beside it. With the drone stopped (strings played by hand,
  LATCH, MIDI) it begins at once, and starting the drone later is part of the take.
- The inputs you play through the app (ROUTING) are in it too, whichever outputs they go to.
- **RECORD** on the audio pop-up (hold MENU) set to MIX + EACH STRING adds a mono file for each string, dry, as its own output on
  ROUTING would have it (`JAFFEDRONE_001_STRING1.wav` ...). They are as long as the mix and line up with it in a DAW.
- In mono + clock the recording has the sound on both sides, without the clock.
- A take cut short by the battery still plays, up to its last few seconds. A minute of the mix is about 11 MB; each string adds half that.

## Tap tempo

**START + L1**, on any page: hold START and tap L1 on the beat. The last six taps count, and a pause of two seconds starts
afresh. BPM is whole numbers, 40 to 200. The taps in a row are one step to undo (START + ◀). While a MIDI clock or Wi-Fi
sync sets the tempo, it isn't tapped.

## Binaural

Binaural is built into the voices, not added as a separate tone. Their sound below about 1 kHz is shifted
down in the left ear and up in the right by half the beat each, so every low partial of every voice, and
the sympathetic strings, beats between the ears at the same rate. Beats are heard best on carriers of a few
hundred hertz and not at all above about 1 kHz, so the highs are left as they are. Listen on headphones.

- **BEAT:** 0.1 to 40 Hz, in fine steps through the slow bands. The display names the band and the common
  uses: DELTA below 4 Hz (about 3 Hz for deep sleep), THETA 4 to 8 Hz (6 Hz is the most used for
  meditation), 7.83 Hz (the Schumann resonance), ALPHA 8 to 12 Hz (relaxed), BETA and 40 Hz GAMMA. OFF by
  default.
- **DEPTH:** how much of the shifted sound is used.
- **MODE:**
  - **FREE:** the beat as set.
  - **TEMPO:** the beat moves to the nearest power-of-two multiple of the tempo, so it pulses with the
    rhythm.
  - **A>T 10M:** a journey from alpha (10 Hz) down to theta (6 Hz) over ten minutes.
  - **T>D 15M:** from theta (6 Hz) down to delta (2.5 Hz) over fifteen minutes.
  - **OMBAK:** both ears hear the same beat, as a Balinese gamelan's paired instruments beat in the air:
    the low end swells and fades at the BEAT rate, and it works on the speaker without headphones. 6 to
    10 Hz is the gamelan's range.

  Journeys count only while the drone plays.

The research on binaural beats is limited and mixed. These settings are the ones most often used and
studied, not a promise of an effect: 6 Hz theta for meditation (Lavallee et al. 2011), about 3 Hz delta in
sleep (Jirakittayakorn and Wongsawat 2018), and carriers of about 250–400 Hz (see
[a review](https://pmc.ncbi.nlm.nih.gov/articles/PMC6165862/) and
[the sleep study](https://www.frontiersin.org/journals/human-neuroscience/articles/10.3389/fnhum.2018.00387/full)).

## Sound quality

- Each string reads its delay line with four-point Hermite interpolation. Strings keep their brightness on
  every pass instead of being dulled by linear interpolation, and decay evenly across the range.
- The wavefolder is anti-aliased: it averages the fold over each sample from its antiderivative.
- The reverb is an eight-line feedback delay network with damping in every line and slow modulation, for a
  dense tail that doesn't ring. TIME runs from 0.5 to 10 seconds.
- Loudness stays even across settings. A slow leveller keeps the average level steady: it lifts quiet sounds
  (up to 30x) over a few seconds, turns loud ones down faster, and never lifts silence. Then a 6 ms
  look-ahead limiter turns peaks down without thumps. So MASTER is a volume control, not a way to make up
  for a quiet patch. The output is rounded to 16 bits with triangular dither, so quiet tails fade smoothly.
- The reverb and delay hear the sound after TONE, so a dark tone has dark echoes, and four allpasses diffuse
  attacks into a bloom instead of distinct echoes.
- Every delay position is kept within its buffer: a float can't count samples past 2^24 (5.8 minutes) to the
  sample, and that once made the delay click in long sessions.
- Denormal numbers are flushed to zero in the audio thread, so long tails stay cheap on the ARM chip.
- The inner loops avoid library calls: `fmaxf` and `fminf` (calls on the Cortex-A7) are plain compares, the
  wind voices' vibrato, free reed and breath curve use fast polynomial sine and exponential, and the reverb's
  unmodulated lines read at whole samples. About 15% less work than v0.6 on the host.

## Controls

**PLAY**

The rings use the same buttons as HI5's pattern cells and RadioScan's rhythms. The strings are played by hand
on the shoulder buttons.

| Button | Action |
|---|---|
| Left / right | choose a string |
| Up / down | choose the pluck ring / the bow ring |
| A | switch the ring on / off |
| B / X | fewer / more pulses |
| Y | a new simple pattern |
| L2 | pluck the selected string by hand, the moment it is pressed (WIND: tongue a note). Held, L2 still shapes the ring |
| START + L2 | drop a dulcimer mallet on it: a bright hit, then rebounds, each lower and sooner, until it rests (WIND: a flutter tongue; STRUCK: a hard mallet, bouncing) |
| R2 (hold) | bow the selected string by hand: the bow is drawn slowly, swelling over about two seconds and brightening as it bites, then sings steadily while R2 is held (WIND: blow). Held, R2 still makes the quick sound changes, bowing as it does |
| L2 + R2, either first | bow with a harmonic touch: the next harmonic up sings (WIND: overblow, an octave up, a twelfth for REED); bowing with R2, add L2 for overblows as you bow |
| L2 + up / down | more / fewer steps |
| L2 + left / right | the selected ring's note value, 1/32 to 2 bars (right = shorter), keeping its feel where it has one; on the bow ring this is its own rate (B RATE) |
| L2 + B | the selected ring's feel: straight, triplet, dotted, quintuple (those the value has) |
| L2 + X / Y | rotate the pattern on / back |
| L2 + A | mute / unmute the string (it fades out and in; a red bar marks it) |
| START + R2 | the quiet view |
| START + Y | the lanes / the rings (on RHYTHM: ready-made rhythms) |
| START + right stick left / right (Brick Pro) | turn the selected ring back / on, up to half its steps, springing back when let go |
| R2 + left / right | previous / next scale |
| R2 + up / down | tone (cutoff) |
| R2 + X / Y | the selected ring's chance more / less (10% steps) |
| R2 + A / B | body more / less |

**Everywhere**

| Button | Action |
|---|---|
| SELECT | next chord |
| START (tap) | start / stop the drone (its rings, chord changes and clock): the only way it starts, besides a MIDI or Wi-Fi sync START. Playing by hand or from MIDI sounds with the drone stopped, and never starts it |
| L1 / R1 | previous / next page |
| START + B | MIDI learn: on RHYTHM, SOUND, COMPOSE, MIX or SONG, the selected control; then move a knob or slider. Again: cancel |
| START + A | PLAY MODE: RINGS or LATCH (see Latch) |
| START + L1 | tap the tempo (see Tap tempo) |
| START + R1 | record what you hear, and end it (see Recording) |
| MENU | exit (when it's let go) |
| hold MENU | the audio pop-up, over any page (see below) |

**The audio pop-up (hold MENU):** the sound settings, the same in every TrimUI app on brickio, over the page;
the drone plays on and START still starts and stops it. Up / down choose a row, left / right (or Y / X) change
it, A runs it, B or MENU closes it. OUTPUT (AUTO, a USB interface first, or one by name), OUT CH (the pair of a
multichannel interface), BUFFER (AUTO or 32-2048 frames; A keeps the buffer running now, AUTO's after it grew,
as that interface's own), CLOCK when it applies (see below), and one line that says how it runs (OK or CHECK, the delay,
the rate, the dropouts). Its **MORE** row (A opens it, B goes back) has what is set once: AUDIO MODE (full speed,
interrupts off the audio cores: OFF at once, ON from the next start), DRIVER (brickio's newer USB audio driver or the
kernel's own, from the next start), Wi-Fi, USB MIDI and IPAD USB when they apply, and the status in full. Every choice is kept in `audio.txt` for the next time; `JD_TUNE`,
`JD_DRIVER` and `JD_BUFFER` in `launch.sh` still win. Under JAFFEDRONE, Jaffedrone's own row:
**ROUTING** (left / right step its presets, A opens the ROUTING page: the inputs, their effects, and where
everything goes); see *Routing* below. **RECORD** chooses what START + R1 keeps: MIX, or MIX + EACH STRING.

<!-- brickio popup-rows: this text is brickio's (docs/popup-rows.md), the same in every app; change it there -->
**OUTPUT 2 to 4, INPUT 2 to 4, CLOCK, USB MIDI, IPAD USB and BRICK AUDIO** are rows of the audio pop-up that show only when
they apply, all but CLOCK on the page its **MORE** row opens (A; B goes back):

- **OUTPUT 2**, **OUTPUT 3** and **OUTPUT 4**, in the apps with a ROUTING page: up to three more USB interfaces joined to
  the first as one device, like an aggregate device on a Mac. Put them all on a powered USB hub in the top port and
  choose the second here; the row for the next one then shows. The first is outputs 1-2 (or as many as it has), and each
  of the others the ones after: its row says which, such as **OUT 3-4**. Four stereo ones are outputs 1 to 8. ROUTING
  then sends each part to any of them.
  - They are kept in time with each other, which makes the sound a little later (LATENCY on the same page counts it).
  - With one unplugged its parts go into the main mix until it's plugged in again. The others keep their outputs.
  - Several of the same interface work. If two or more are pulled out and put back they may change places: choose them
    again.
  - If the hub has no room for them all, the last ones play in 16 bits, and one that still doesn't fit says **not
    playing**.
  - Not yet tried on a Brick.

- **INPUT 2**, **INPUT 3** and **INPUT 4**, in the apps with a ROUTING page that take an input: the same for inputs. The
  first interface is inputs 1-2 (or as many as it has), and each of the others the ones after, such as **IN 3-4**.
  IN CH and the app's own input settings then have them all.
  - Set the interfaces to the same sample rate. One that can't run at the app's is converted.
  - One unplugged is silent until it's plugged in again. The others keep their inputs.
  - Inputs and outputs are chosen apart, so one interface can be both. Both ways on several at once may be more than one
    hub can carry.
  - Not yet tried on a Brick.

- **CLOCK**, for an interface with more than one clock source, such as the MCHStreamer: INTERNAL (its own) or ADAT
  (the clock on its ADAT input). **CLOCK ... NOT LOCKED** comes up when the chosen one has no signal: with ADAT, the
  device at the other end of the optical cable must be on and sending.
- **USB MIDI**, when the output is an interface with MIDI of its own: OFF leaves that interface's MIDI alone, notes and
  clock both ways. It is for one whose MIDI makes the sound stall, such as the bluebox. Other MIDI devices keep working.
- **IPAD USB** joins an iPad to the Brick's **bottom** USB-C port, with nothing to install on the iPad:
  - **RECORD**: the iPad records the app. Choose the Brick as the input in AUM, GarageBand or another audio app. The
    app plays on through its own output too.
  - **RECORD 4 CH** and **RECORD 8 CH**, in the apps with a ROUTING page: the iPad records outputs 1-4 or 1-8, each on
    its own, as ROUTING sends them, even with a stereo interface. That one plays outputs 1-2 only: a part sent to 3-4
    is heard there only if ROUTING keeps it in the mix.
  - **SAMPLE**: what the iPad plays is the app's input, in place of the interface's. Choose the Brick as the iPad's
    output.
  - **SAMPLE 4 CH** and **SAMPLE 8 CH**, in the apps with a ROUTING page: the iPad's channels are inputs 1-4 or 1-8,
    each one for ROUTING to pick, in place of the interface's inputs of those numbers. In AUM, send tracks to the
    Brick's outputs 1-2, 3-4 and so on.
  - MIDI goes both ways in either. Sound goes one way at a time, which is the port's limit.
  - The row says **plug in the iPad** until the iPad is there, then **iPad connected**. It is OFF each time the app
    starts. The clock link between Bricks uses the same port, so an app that has one stops following over it until
    this is OFF again.
  - Tried on a Brick Pro; not yet on a Brick or Brick Hammer.
- **BRICK AUDIO** plays one Brick into another, over the cable of the clock link: a powered USB hub in the **top** port
  of the Brick that sends, and the **bottom** port of the Brick that listens in that hub.
  - **SEND**: the app's output goes to every Brick listening. The app plays on through its own output too.
  - **LISTEN**: the other Brick's sound is the app's input, in place of the interface's.
  - The row says **link a Brick** until the other one is there, then the name of its app. Both need the same sample
    rate; the row says so when they differ, and nothing is played until they agree.
  - It is OFF each time the app starts. LISTEN and IPAD USB use the same port: turning one on turns the other off.
  - Not yet tried on two Bricks.

OUTPUT 2 to 4 and INPUT 2 to 4 are kept in `audio.txt` (`out2=<vendor:product>`, `in2=` and so on), and CLOCK and USB MIDI there for each interface:
`clock@<vendor:product>=internal` or `=adat`, and `midi@<vendor:product>=off`.
<!-- end brickio popup-rows -->

Jaffedrone has no BRICK AUDIO row: it always sends its sound to the Bricks listening on the hub in its top port. On the
other Brick, choose LISTEN, or Columbia Street's or RadioScan's link source.

In Jaffedrone, SAMPLE needs an input in use on the ROUTING page when the app starts: turn one on, then start it again.

**Combos:** holding R2 (or L2) and pressing another button is an edit, as listed above. On PLAY, R2 held alone
bows; once R2 is used for an edit the bow lifts (in LATCH, the string goes back as it was).

**On SOUND, COMPOSE and MIX:** the d-pad moves to the nearest control in that direction, and B / X lowers or
raises it (held, they speed up; hold L2 for one step at a time). Y rolls the dice: a random value for the
control. On a string's control, A mutes or unmutes that string (on VOICE, L2 + A: A opens the voices by kind) and a tap of L2 plucks it. Elsewhere, L2 plucks
the string selected on PLAY. These are the controls the sydilaxe TrimUI apps share (brickio's `padnav`). Hand playing only ever plays the selected string; the others keep to their rings.

Songs from earlier versions load as they sounded:

- the scale is set to EQUAL;
- each old PLUCK setting becomes a one-pulse pluck ring with the same timing;
- COUPLE, BODY, CHANGES, EVOLVE, RELATE, binaural and the sympathetic strings are off, and every pulse plays.
- The old master gate is gone, so songs that used it play ungated.

## USB: MIDI and audio

The Brick's USB-C port takes class-compliant MIDI and audio devices, through an OTG adapter or a hub. They
are found as they are plugged in, and a message names each one.

**MIDI in** (any channel; `src/midi.h` has the details):

- **Notes:** a key plays the voice its channel plays, at the key's own pitch.
  - **Which voice:** on the MIDI page each voice can have a channel of its own (VOICE 1-5: OFF or 1-16).
    A key on any other channel (or on KEYS's channel, when set) plays the voice selected on PLAY. Each
    key sounds that voice (its instrument and its SOUND settings, level and pan) on one of eight key voices
    of their own beside the five strings, so the drone and the song are never changed, and a muted string
    still plays from the keys. A voice plays up to four keys at once; a fifth takes the place of its key
    held longest.
  - **How it plays:** the key plucks as hard as it is struck and bows while held (a wind voice is tongued
    and blown). **VEL** sets how much velocity matters (100 as struck, 0 every key alike). In LATCH a key
    drones (a soft key swells in with the bow, a firm one plucks) until it is let go, then fades over the
    voice's RELEASE.
  - **How the keys play** (the MIDI page's third row): **PLAY** BOTH (pluck and bow, as above), PLUCK
    (a pluck that rings on), BOW (a bow only, swelling in) or STRIKE (the mallet); **HOLD** SONG (as PLAY
    MODE), GATE (always while held) or LATCH (a key starts its note droning, the same key again lets it
    go); **SHIFT** moves every key -24 to +24 semitones; **SNAP** SCALE moves each key to the nearest note
    of the song's scale and root; **POLY** is how many keys a voice plays at once (1-4; at 1 each key
    takes the last one's place). Together with the voices' channels, Jaffedrone becomes a sound engine for
    an outside controller or sequencer.
  - Keys sound with the drone stopped and never start it.
  - `JD_MIDI_NOTES=CHANNELS` in launch.sh gives voices 1-5 channels 1-5, until the MIDI page sets them.
- **Aftertouch** (of a key, or of the channel) and the **mod wheel** (CC1): each moves what the MIDI page's
  **TOUCH** and **MOD** pick: BOW (harder), TONE (brighter), SWELL (level, from 35% up), VIBRATO, PITCH (up
  to two semitones), HARM (the next harmonic past halfway), FOLD, BUZZ, or OFF. A key's own aftertouch
  moves only its note. Both start on BOW.
- **Pitch bend:** **BEND** semitones (1-24, 2 at first). **CC64:** sustain. **CC74:** TONE. **CC91:**
  reverb. **CC120 / CC123:** everything let go.
- **Settings by CC:** the important voice, engine and play settings each have a CC (the defaults: CC 2
  chooses the string, 14-29 its voice, 85-90 the engine, 102-112 the string's rings, 113-119 the play).
  A voice's setting moves the voice of the channel the CC comes on (the selected one on other channels).
  [docs/MIDI.md](docs/MIDI.md) is the full MIDI implementation chart.
- **Program change:** 1-10 load the presets 1-10, on any channel, so a sequencer or a foot controller can switch them.
  (Some gear counts programs from 0: its 0 is 1 here.) `JD_MIDI_PROGRAM=0` in launch.sh ignores them.
- **MIDI learn:** on RHYTHM, SOUND, COMPOSE, MIX or SONG, select a control, press **START + B** and move a knob:
  that CC now sets it (a CC sets one thing; one already mapped leaves its old setting). On the MIDI page the
  map lists every CC: **A** learns an entry's CC again, **B / X** change it by hand, **R2 + Y** forgets it.
  CCs 1, 64, 74, 91, 120 and 123 are fixed. The MIDI page's settings and map belong to the Brick, not the
  song: they are kept in `midi.cfg` in the app folder.
- **Clock** (CLOCK IN on): the tempo follows it (a straight line through the last four beats
  of ticks, so USB's jitter averages out), and its phase is held on the sound as it is heard by trimming the
  playback speed, as Wi-Fi sync does. START, CONTINUE, STOP and song position start, stop and place the
  drone, unless START IN is off.

**MIDI out:** while the drone plays and no clock is coming in (CLOCK IN on), or always (CLOCK IN off),
Jaffedrone sends clock (24 a quarter note), START and STOP to every port (with CLOCK OUT on; START OUT off
sends the clock alone). The clock is timed to the sound as it is heard
(the audio clock, through whichever output plays it), so a drum machine lands on the drone's beat.
Following a clock with CLOCK IN and CLOCK OUT both on, Jaffedrone passes it on to its other ports and to
the Bricks following it, timed to its own sound as heard and never back to the port it comes from, so a
chain of gear lines up with what each one plays (`JD_MIDI_RELAY=0` doesn't). The clock, in and out and over
the link, is [brickio](https://github.com/sydilaxe/Brickio-dev)'s, shared with the other apps: CONTINUE and
song position land on the tick, a tick lost on the way is counted, and a new tempo is taken in a beat.

**MIDI CLOCK on the MIDI page:** two rows, in over out: four switches, each ON (the default) or OFF,
and two divisions. **CLOCK IN** follows a
clock that comes in (with CLOCK OUT on too, it sends its own until one comes in); off, an incoming clock is
ignored. **CLOCK OUT** sends clock; off, none goes out. **START IN** starts, stops and places the drone
with the clock's START, STOP, CONTINUE and song position; off, it keeps the clock's tempo only, so you start
and stop the drone yourself. **START OUT** sends START and STOP with the clock; off, the clock goes out
alone, for gear you start by hand. **IN DIV** runs the drone at a ratio of the clock that comes in (1/4,
1/3, 1/2, 2/3, x1, 3/2, x2, x3, x4: at 1/2 a drum machine at 120 drives the drone at 60, half time) and
**OUT DIV** sends a clock at a ratio of the drone's tempo (x2: gear runs double time); x1 is the tempo
itself. The Brick link keeps the leader's own tempo whatever IN DIV says. Notes and CCs come in whatever
these are set to. They belong to the Brick, like WIFI SYNC: loading a preset keeps them. `JD_MIDI_CLOCK=0` / `JD_MIDI_FOLLOW=0` in
`launch.sh` never send / follow clock, whatever the switches say.

**Its sound to another Brick:** leading Bricks on its hub, Jaffedrone also sends them its sound over the
same cable (brickio's link data channel), with the music's position of every block: Columbia Street's
sampler records it (its SAMPLE source LINK), starting on the bar. Nothing to set up; `JD_LINK_AUDIO=0`
doesn't send it.

**Linking Bricks:** several Bricks play in time with one by cable, with no MIDI interface between them: the
**leader** has a powered USB hub in its **top** port, and each **follower** plugs its **bottom** (charging)
port into the hub with a data cable. The wiring decides who leads, and any number can follow (up to eight
MIDI devices and Bricks on the leader together). Nothing to set up: Jaffedrone offers its bottom port as a
"TrimUI clock link" (TrimUI's kernel has no USB MIDI gadget), and a leader finds the Bricks on its hub within
a second and sends them its clock with START and STOP, plus where its sound is about 50 times a second.
Each follower moves its own sound onto that, measured by its audio clock, so they sound together within a
tenth of a millisecond, at any tempo up to 250 BPM. A follower plugged in mid-song comes in at the leader's
place; one with START IN off keeps the leader's tempo and bar but is started and stopped by hand.
Columbia Street, HI5 and RadioScan link the same way, so a Brick running any of them can lead. The leader
can use USB audio and MIDI gear on the same hub, and one that follows a drum machine's clock passes it on.
`JD_LINK=0` in `launch.sh` leaves the bottom port alone.

**Audio:** a USB sound card or DAC takes the output while it is plugged in, and the speaker and headphones
take it back when it is unplugged. `JD_AUDIO=internal` keeps the speaker; `JD_AUDIO=<name>` picks a device
by name (the log lists what was opened).

**Routing:** what comes in, through which effects, and where it all goes, on a page of its own: hold MENU for the
audio pop-up, choose **ROUTING** and press A (left / right on the row step the presets without opening it). It
belongs to the Brick, not to the song, and is kept in `jaffedrone_routing.cfg` and `jaffedrone_inputs.cfg`.

L1 / R1 (or left / right) choose the source: the **DRONE**, the **INPUTS**, the **STRINGS**. Up / down choose a
row, B / X change it (hold L2 for one step at a time), R2 + B / X change an effect's amount, START + X is the
help, MENU goes back. START still starts and stops the drone. Beside the list: every source, its effects and its
output at once, how loud each input comes in, and the inputs' load.

| Preset | |
|---|---|
| **MIX ONLY** | the drone alone, the mix on OUT CH's pair (1-2 at first): the default, exactly as before |
| **STEMS** | the same, and strings 1-5 on outputs 3-7, each mono |
| **TWO OUTS** | for two stereo interfaces: the mix on OUT CH, strings 1-5 together on 3-4 |
| **FOUR OUTS** | for four: the mix on OUT CH, strings 1 and 2 on 3-4, 3 and 4 on 5-6, 5 on 7-8 |
| **THROUGH** | the interface's input in plain stereo, with the drone |
| **SEND FX** | the input through BODY, SYMP, AURA GONG and BINAURAL, WET ONLY: for a mixer's send and return |
| **RESONATOR** | the same effects with the input itself heard too |

**Up to four interfaces at once**, for a player, an effect or a mixer channel on each: put them all on a powered USB hub in
the top port and choose the second on the pop-up (hold MENU, **MORE**, **OUTPUT 2**), then the third and fourth on the
rows that show below it. The first is outputs 1-2, the second 3-4, the third 5-6 and the fourth 7-8; then step ROUTING to
TWO OUTS or FOUR OUTS, or send each string where you want it. The strings go out dry, each on both sides of its pair, and stay
in the mix too: the whole drone with its effects is on the first interface (put the DRONE's OUT to OFF to hear the strings
alone). Not yet tried on a Brick.

**An input:** IN (MAIN is the pop-up's IN CH pair, or a pair of its own), LEVEL (80 is as it comes), its effects in
order, DRY SOUND (ON, or WET ONLY) and OUT (the main mix, a pair or channel of its own, or the drone's own
effects). With no effect it is plain stereo. **STANDARD** is one stereo input with up to five effects; **MULTI** up
to five inputs, each a pair or one channel, with up to three effects each, for an interface with many inputs (8 at
most; the page offers the ones it has).

| Effect | what it does | from the song |
|---|---|---|
| BODY | the wood of an instrument's body | its TYPE |
| SYMP | sympathetic strings, tuned to the drone's notes | their RING |
| AURA BOWL, GONG, GLASS | singing bowls, gongs or glass on the drone's five notes, set ringing by the sound | the notes |
| BINAURAL | the two ears a beat apart (headphones) | BEAT (5 Hz while it is OFF) and MODE |
| DELAY | echoes from side to side | TIME and FEEDBK |
| REVERB | the room | TIME and TONE |

- An input's effects are its own: they sound with the drone stopped, and never reach the drone. Each hears all that
  comes before it, so the order matters. SYMP and AURA follow the chords.
- On a mixer's send (a Bluebox, say): its send into the interface, the interface's output back into a stereo channel,
  SEND FX. The drone is in what comes back too, while it plays: leave it stopped, or put the DRONE's OUT on another pair
  or OFF. Keep that return channel's own send down, or it feeds back.
- An input comes back after the interface's own latency, without the drone's render ahead. OUT to the drone's effects
  (its sympathetic strings, delay and reverb, mono, never heard dry) is about 11 ms later. That is what the pop-up's old
  INPUT row was: a level set there is input 1 with this OUT.
- The interface's inputs are opened at the start, and only if one is in use: the first one turned on comes in at the
  next start (the page says INPUTS OPEN AT NEXT START). With none, the sound is exactly as without this page.
- With OUTPUT on MONO+CLK, an input on the main mix goes to the drone's side, in mono: the clock's side is left alone.
- The inputs are made on the audio thread's core. LOAD on the page (and in the log) says how much of its time they
  take; in red, past 60%, use fewer effects.

**The drone:** the order of its own effects (SYMP, BODY, BINAURAL, DELAY, REVERB at first; how much of each is on
SOUND and MIX) and its OUT: the main mix, a pair of its own, or OFF.

**The strings:** each string's OUT on its own: MAIN MIX (the mix only), one channel (1-8), or a pair (the string,
mono, on both sides).

- Each string's output is the string alone, dry: its sound as it goes into the mix (pan in the middle), without
  the sympathetic strings, body, delay and reverb, which stay in the mix. It goes through the same loudness,
  leveller and MASTER as the mix and lines up with it sample for sample, so the outputs sum and record
  together cleanly. The MIDI keys' voices stay in the mix only.
- The strings stay in the mix too: OUT CH sounds the same with any routing. But where a string's own output is
  on the mix's pair, it takes it over and the mix isn't sent.
- On an interface with fewer outputs, a string or an input whose channel it hasn't is in the main mix. Swapping
  interfaces while it plays is followed at once; a change of routing dips the sound for 10 ms instead of clicking.
- Only on brickio's path (not `JD_AUDIO_PATH=sdl`).

## Brick Pro: the sticks

The Brick Pro build (`Jaffedrone-mustardos-brickpro.muxapp`) adds the two analog sticks. They play the string selected on
PLAY and spring back when let go; nothing they do is saved.

| Stick | Does |
|---|---|
| left, up | bow the string by hand, from a light touch to the engine's hardest, half again as hard as R2 (a wind voice: blow) |
| left, left / right | bend the string, two semitones either way (`JD_BEND=7` for seven) |
| right, up / down | HARM: up touches higher harmonics, to the 5th; down, lower, to none (a wind or sung voice: its register; struck: the mode the bow sings) |
| right, left / right | the SOUND control mapped to the stick (BRIGHT at first): right up to its most, left down to its least |
| L3 / R3 (click) | pluck the string / the next chord; on SOUND, R3 maps the row under the cursor to the right stick |
| START held, right, left / right | on PLAY, scrub the selected ring: it turns back or on, up to half its steps, and springs back when the stick (or START) is let go. The drone doesn't start or stop when START is let go |

**Full range.** Each stick reaches its controls' whole range, straight or on a diagonal. A stick seldom
reaches the end of its axis, so each direction learns how far it really goes (it is first taken to go 60% of
the way, `JD_STICK_REACH=80` for 80%), and the round gate is stretched to a square, so a diagonal reaches both
ends. HARM steps hold until the stick is most of the way to the next one, so a trembling hand doesn't flicker
between two harmonics.

**Mapping the right stick.** On SOUND, move to a row (NOTE, BOW, DECAY, BRIGHT, FOLD, STIFF, POS or BUZZ, in their
wind and struck meanings too) and click the right stick: its left / right now plays that control. The choice
is kept in `jaffedrone_stick.cfg`. The rows the stick plays are marked on the selected string's column and
light while it moves them; the row shows the value playing.

**The lights.** Each stick has its own ring of four LEDs, and the corners toward where the stick points light
up, brighter the further it goes: the left ring glows amber as it bows and rose as it bends, the right green for
the harmonics and gold for its SOUND control, both dark at rest. They are driven through TrimUI's `led_anim`
lights (`/sys/class/led_anim`), LED by LED through its `frame_hex` (the driver's named stick lights reach only
the left ring on the Brick Pro; `JD_LED_FRAME=0` uses them instead), and on leaving the lights show what they
showed before. The **top bar** is a stereo level meter of what Jaffedrone plays: from the centre out, the left
channel to the left and the right to the right, green rising to amber and red near full scale (`JD_LED_BAR=0`
leaves it dark). MustardOS turns the lights' brightness
to 0 when it starts, so while Jaffedrone runs a brightness of 0 is turned up to the most (60), and put back on
leaving; `JD_LED_BRIGHTNESS=20` plays them dimmer (1 .. 60). `JD_LEDS=0` leaves them alone; `JD_LED_EFFECT` sets
the effect number used for a steady colour (4).

MIDI's pressure, bend, CC74 and CC91 still play the bow, bend, TONE and reverb.

## Audio and the four cores

The A133P has four Cortex-A53 cores and 1 GB of memory. Jaffedrone uses them this way:

- **The voices** (everything tied together sample by sample: strings, winds, struck bodies, the bridge
  between them, AURA, undertones) are made on core 2.
- **The effects** that only hear the voices (sympathetic strings, body, binaural, TONE, delay, reverb,
  leveller, master) are made on core 3, one block behind. The busiest core does about 40% less than one
  core making everything, and the sound is the same, sample for sample (the harness checks it).
- **The inputs' effects** (ROUTING) are made on the audio thread itself, after the drone, so an input isn't held up.
- **The screen, the system and MIDI** share cores 0 and 1, below the sound.
- **Memory** is locked, so the sound never waits for a page to be read back in.

The sound goes through [brickio](https://github.com/sydilaxe/Brickio-dev) (`lib/brickio`), the sydilaxe
TrimUI apps' shared USB audio, MIDI and clock: a USB interface is played straight through ALSA, not
MustardOS's PipeWire, from one real-time thread on a core of its own (PLAYBACK in the log); the speaker
and headphones through SDL. Its buffer starts small and grows a step if the interface keeps running dry,
kept for each interface in `audio.txt`. `JD_AUDIO_PATH=sdl` keeps the old path (SDL, through PipeWire).
Everything that keeps time (the MIDI clock out, the link, Wi-Fi sync) is timed to the sound as heard through
the interface open, by brickio's figure for it, so Bricks on different interfaces meet at their outputs.

The sound is made a buffer ahead; the audio device only copies it out. The buttons are read every few
milliseconds, apart from drawing the screen, so a press reaches the sound at once. Settings in `launch.sh`,
before `./jaffedrone`:

- `JD_BUFFER=256`: the interface's buffer (brickio: AUTO), and the render ahead's (512 by default, about
  11 ms): less delay from a press to the sound.
- `JD_SPLIT=0`: make all the sound on one core, as on the Miyoo; `JD_PIN=0`: let the system place the
  threads.
- `JD_AHEAD=0`: make the sound in the driver's request (to compare).
- `JD_RATE=44100`: a lower sample rate, about 8% less work (48000, the default, is what every interface and
  the other apps run at).
- `JD_SYNC_LATENCY=512`: the frames the sound driver holds before they're heard (brickio's figure for the
  interface by default; the buffer size on the SDL path).
  Wi-Fi sync lines units up by what is heard, to within a millisecond or so; change this only if this unit
  sounds early or late against another app's.

## Log

Jaffedrone keeps a log for tuning the engine, following how it is played, and spotting audio problems:
`jaffedrone_log.txt` in the app folder (it rotates to `jaffedrone_log.txt.1` past 2 MB). **START +
SELECT** cycles it OFF, BASIC and DETAIL; LOG shows in the header while it runs, and the choice is kept in
`jaffedrone.cfg`. It starts at BASIC.

- **At start:** a SYS line with the board MustardOS names, this build
  (brick or brickpro), the cores, the processor's governor and clock range; a HINT if the Brick build runs on
  a Brick Pro or the other way round; the screen, the controllers found (with the numbering used:
  MustardOS's for the Brick or the Brick Pro; any other controller is not read), the sound device, and how long start-up took.
- **Events:** every message shown, parameter changes (repeats while a button is held are merged into one
  line), page changes, chord changes with their scale, and the audio setup at start. DETAIL adds every press
  (with L2/R2 held) and hand playing: plucks, tongued notes, bowing or blowing, with how long; every button,
  hat and trigger as the controller sends it and as Jaffedrone reads it (the way to check a firmware's
  button numbering); and on the Brick Pro the left stick taking up and letting go of a string (with how far
  the stick has shown it goes). At start, on the Brick Pro, whether the sticks' lights were found.
- **Status:** every 10 s (every second in DETAIL), for example:
  `STAT load avg 4% peak 9% late 0 gap max 22 ms calls 46.9/s of 46.9 | peak 0.71 rms 0.18 clips 0 | leveller avg 3.1 min 1.9 | screen avg 12 ms max 20 ms | audio realtime | cpu 1200 MHz 52 C cores 0-1 | sync lead`

  - **load:** how much of each audio buffer's time rendering took.
  - **late:** audio dropouts: times the sound card ran out of sound. These are crackles.
  - **gap max** and **calls:** the longest wait between two audio callbacks, and how many came each second
    against how many there should be. Fewer calls than wanted, or long gaps at a modest load, mean
    something outside Jaffedrone held the audio up.
  - **peak**, **rms** and **clips:** the output level, and samples near full scale.
  - **leveller:** how much the leveller lifts the sound.
  - **screen:** how long each frame of the screen takes to draw (about 33 ms is one frame at 30 a second).
  - **audio:** `realtime` when the sound's threads run ahead of everything else, as they should.
  - **cpu:** the processor's clock, its temperature and the cores running. A clock or core count that
    drops mid-session (heat, power saving) explains crackles that the load alone does not.
- **Voices** (DETAIL): each voice's wanted and measured pitch in hertz and cents, its meter, its breath or
  bow, and the lip voice's tuning correction. The pitch is measured from the voice's own sound by the same
  method the test harness uses.
- **Hints:** plain suggestions when something looks wrong: a high load or late callbacks (raise `JD_BUFFER`,
  or use fewer sympathetic strings), clipping (lower MASTER), a leveller lifting at full (raise LEVEL or
  BREATH), or a voice off its note (try another REG, BREATH or EMBOUCH).
- **System report:** the launcher also writes `sysinfo.txt` beside the log (`sysinfo.sh`, shared with HI5,
  RadioScan and Columbia Street): the firmware and board, the processor, memory, display, the sound path
  (SDL's libraries, PipeWire's devices, rate and quantum, the mixer), USB and input devices and what is
  running at start, then a sample every 10 s while Jaffedrone plays (up to an hour): load, clock, governor,
  temperature, the busiest processes, and PipeWire's nodes with their **ERR** (xrun) counts, the times the
  sound server itself ran short. `JD_SYSINFO=0` in `launch.sh` turns it off.
- **Performance lines in `log.txt`**, as in the other TrimUI apps (`JD_LOG=0` off, `2` every second): a
  **STAT** line every 10 s (audio load, dropouts, late calls, clicks, the screen, the processor), a **PROC**
  line (the processor's time by thread with the audio thread marked, memory and its peak, page faults, free
  memory, how often the audio thread was preempted), and a **JUMP** line for each click Jaffedrone's own
  output made, with its time. A click heard with no JUMP and no dropout comes from the sound server.
- **Summary** at exit: the session's dropouts, its worst audio load, longest gap and the processor's clock
  range and hottest temperature; presses per button, time on each page, the five most adjusted parameters,
  and how much was played by hand.

The audio thread only fills counters; all writing happens in the main thread.

## Build

- `make` cross-compiles both builds with zig (aarch64, glibc 2.28): `build/brick/jaffedrone` for the Brick and
  Brick Hammer, and `build/brickpro/jaffedrone` for the Brick Pro (`-DJD_BRICKPRO`: the sticks). They link
  against a stand-in `libSDL2-2.0.so.0` made by `lib/brickio/tools/mksdlstub.py`; the device's own SDL2 is used at run
  time. Without zig on the path, `pip install ziglang==0.14.1` and the Makefile uses `python3 -m ziglang`.
- The wordmark is drawn from outlines made by `tools/mklogo.py` (`src/logo_data.h`). The start-up screen's
  picture, the Jaffe house's roofline, is made from `art/roofline.jpg` by `tools/mksplash.py`
  (`dist/Jaffedrone/splash.jdi`, a 640x480 picture with 256 colours).
- `make test` renders a WAV and screenshots into `build/test` on the host, and checks:
  - tuning, including just intervals;
  - glide;
  - loading old saves;
  - each tone shaper;
  - coupling and the bodies;
  - the rings;
  - each scale's progression;
  - binaural beats, harmonic touch, chance, RELATE and the string gates;
  - Wi-Fi sync;
  - the two-core render (the same sound as one core), USB MIDI (a key's pitch, clock in and out, the MIDI modes, clock at 250 BPM,
    clock only) and the Brick link (holding a leader within a tenth of a millisecond, its USB descriptors), the
    sticks' bowing and bend, their reach (a short stick, a diagonal), the right stick's HARM steps and mapped
    control, and the lights;
  - DSP load, including the worst cases (every effect up) and that resting silent struck modes changes
    nothing that can be heard.
- `make bench` ranks 32 voice mixtures (each voice five times over, and mixtures such as two cymbals, two
  flutes and a free reed) at their worst, heaviest first, relative to the default drone.
- `make install SD=/path/to/card [DEVICE=brickpro]` copies the app into `MUOS/application/Jaffedrone`.
- `make package` writes `build/Jaffedrone-mustardos-brick.muxapp` and `-brickpro.muxapp` for MustardOS: the
  app folder in `Jaffedrone/`, plus `dist/mustardos/` (`mux_launch.sh`, `wake_screen.sh`, the list glyph).
  At run time the app reads MustardOS's "muOS-Keys" controller (numbered as in MustardOS's
  `device/tui-brick*` controller maps).
- `make update-test` installs a fake v9.9.9 over a test app folder, the way the app updates itself.
  `build/jd_update APP_DIR [--force]` (from `src/main_update.c`) checks for a newer release and installs it
  into `APP_DIR`, as the app does on **A**; point `JD_UPDATE_API` at `lib/brickio/tools/fake_github.py`
  (`http://127.0.0.1:8766/latest.json`) to try an update without the internet.
- The updater (brickio's `appupdate` and `https`; `src/update.c` says which release and which files are yours) reaches GitHub over HTTPS
  with [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 3.6.7, which `make` downloads (pinned by its SHA-256)
  into `third_party/mbedtls/` (not committed), builds with `lib/brickio/tools/mbedtls.mk` and links in statically. Mbed
  TLS is under Apache-2.0 (or GPL-2.0-or-later); the app folder carries its licence as
  `LICENSE-mbedtls.txt`. `dist/Jaffedrone/cacert.pem` is curl's extract of Mozilla's CA certificates
  (MPL-2.0), which the updater checks GitHub's certificate against.

### GitHub builds and releases

Every push runs the **build** workflow:

- It builds the MustardOS `.muxapp`s with zig. They are kept, with the manual, as the run's `Jaffedrone-mustardos` artifact.
- It runs `make update-test`: the self-update end to end against `lib/brickio/tools/fake_github.py`, a local stand-in
  for GitHub (a damaged download must change nothing; the song, presets and MIDI map must stay).
- It runs the test harness, checking that there is no clipping, every wind exciter is in tune, the chord
  memory, key lock and presets work, and Wi-Fi sync locks. The output and screenshots are kept as
  `test-output`.

To publish a release with the two packages and the manual (`Jaffedrone-Manual.pdf`) attached, set the new version in `JD_VERSION` (`src/engine.h`) and in
the **Latest release** line at the top, run `make manual`, and merge that. Then go to **Actions → build → Run workflow** and fill in a tag such as
`v0.11.0`. Pushing a `v*` tag, or creating a release on the website, does the same. The release text comes from
`.github/release-notes.md`. Releases are full releases marked Latest, not pre-releases: the app updates
from GitHub's latest release, which leaves pre-releases out. Tag them `v<number>.<number>...`, higher each
time. CI builds the app and the manual with it
(`make package JD_VERSION=0.11.0`, `make manual JD_VERSION=0.11.0`), so the info screen, the log and the
manual in the packages show the tag's version. A local build without `JD_VERSION` shows the one in
`src/engine.h`. CI fails when the tag isn't that version, when the **Latest release** line differs from it, or when it is
behind the newest tag.

## License

MIT. See [LICENSE](LICENSE). The SDL2 headers in `third_party/` are under the zlib licence; see
`third_party/SDL2-2.30.9-headers/LICENSE.txt`. The font is Noto Sans Mono (SIL OFL 1.1). Mbed TLS and
`cacert.pem`: see [Build](#build).

**The app you download is under the GPL.** Jaffedrone's own code is MIT, but the program is built with
[brickio](https://github.com/sydilaxe/Brickio-dev) (`lib/brickio/`), which is under the GNU General Public License,
version 3 or later, so the built program as a whole is under
[that licence](dist/Jaffedrone/LICENSE-GPL-3.0.txt). The USB drivers beside it (`.ko`) are Linux kernel modules, under
[GPL version 2](dist/Jaffedrone/LICENSE-GPL-2.0.txt); their source is in brickio's `kmod/`. The app folder carries the
licences, and `LICENSES.txt` says what each one covers.
