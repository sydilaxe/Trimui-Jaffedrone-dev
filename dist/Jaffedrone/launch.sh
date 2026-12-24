#!/bin/sh
# Jaffedrone launcher for the TrimUI Brick, Brick Hammer and Brick Pro under MustardOS,
# run through mux_launch.sh.
# The sound is made on cores 2 and 3, the screen and the system keep 0 and 1:
# all four stay online, at full speed, while Jaffedrone plays.
cd "$(dirname "$0")"

CPU=/sys/devices/system/cpu
gov_was=$(cat $CPU/cpu0/cpufreq/scaling_governor 2>/dev/null)
min_was=$(cat $CPU/cpu0/cpufreq/scaling_min_freq 2>/dev/null)
for c in 0 1 2 3; do
    [ -f $CPU/cpu$c/online ] && echo 1 > $CPU/cpu$c/online 2>/dev/null
done
echo performance > $CPU/cpu0/cpufreq/scaling_governor 2>/dev/null

export LD_LIBRARY_PATH="/usr/lib:$LD_LIBRARY_PATH"

# A report of the system, to tune Jaffedrone for it: the firmware, the
# processor, the audio and USB devices and what is running at start, then a
# sample every 10 s while it plays (up to an hour). Written to sysinfo.txt
# by sysinfo.sh (JD_SYSINFO=0 turns it off).
[ "${JD_SYSINFO:-1}" != 0 ] && ./sysinfo.sh start jaffedrone

# Optional settings, before ./jaffedrone (for example JD_BUFFER=256 ./jaffedrone):
#   JD_BUFFER=256      smaller audio buffers: less delay from a press to the sound (512 by default)
#   Audio mode and the newer USB audio driver are on by default (the log: "audio mode:", "driver:", and
#   LATENCY / ISSUE / SUMMARY lines for the latency and any dropouts):
#   JD_TUNE=0          no audio mode (full CPU speed, other interrupts off the audio cores; Wi-Fi stays on for the
#                      Wi-Fi sync: JD_WIFI=0 turns it off too; all put back on exit)
#   JD_DRIVER=builtin  the Brick's own 4.9 USB audio driver, not Linux 5.15's (snd-usb-audio-bk.ko). A run with the
#                      newer one that doesn't end cleanly writes driver-off.txt and turns it off: delete that file
#                      to try it again
#   JD_RATE=44100      a lower sample rate (48000, the default, is what the interfaces and the other apps run at)
#   JD_SPLIT=0         make all the sound on one core, as on the Miyoo
#   JD_AUDIO_PATH=sdl  the old audio path (SDL, through PipeWire) instead of brickio's direct one (no multichannel)
# In audio.txt (written by the audio pop-up, hold MENU; one line per interface, by its USB identity):
#   clock@<vendor:product>=internal|adat   the interface's clock source (the MCHStreamer: its own, or its ADAT
#                      input's); the pop-up's CLOCK row sets it, and shows NOT LOCKED when the source has no signal
# MULTICHANNEL (the pop-up's JAFFEDRONE row, kept in jaffedrone_audio.cfg): 1-2 the mix, 3-7 strings 1-5
#   JD_MIDI_RELAY=0    following a clock, don't pass it on to the other MIDI ports
#   JD_MIDI_PROGRAM=0  ignore MIDI program changes (1-10 load the presets)
#   JD_LINK_AUDIO=0    don't send the sound to the Bricks on the hub (Columbia Street samples it)
#   JD_AUDIO=internal  always the speaker and headphones (default: a USB audio device when one is plugged in)
#   JD_AUDIO=<name>    the output device whose name contains <name> (see the log)
#   JD_MIDI=0          no USB MIDI
#   JD_MIDI_NOTES=CHANNELS   MIDI channels 1-5 play strings 1-5 (default: the selected string)
#   JD_MIDI_CLOCK=0    send no MIDI clock;  JD_MIDI_FOLLOW=0  ignore MIDI clock coming in
#   JD_LINK=0          leave the bottom USB port alone (no clock link from a leading Brick)
#   JD_BEND=7          Brick Pro: the left stick bends up to 7 semitones (2 by default)
#   JD_STICK_REACH=80  Brick Pro: take a stick to reach 80% of the way until it shows it goes further (60)
#   JD_LEDS=0          Brick Pro: leave the lights around the sticks alone
#   JD_LED_BRIGHTNESS=20  Brick Pro: the sticks' lights at 20 of 60 (default: as the system has them,
#                      or 60 when that is 0, as MustardOS leaves them)
#   JD_DIM=10          dim the screen after 10 minutes without a press (5 by default; 0: never). The sound goes
#                      on; the first press brings the screen back and does nothing else
#   JD_ROTATE=180      turn the picture, for a firmware whose screen is turned
#   JD_SCREEN_REBUILD=0  don't make the renderer again after the MustardOS screen wake
#   JD_JOYMAP=A=1,B=0  another firmware's button numbers (also L2, R2, L3, R3)
#   JD_UPDATE=0        don't check GitHub for a new version (an update replaces this file: set it again after)
#   JD_LOG=2           log.txt's performance lines every second (1: every 10 s, the default; 0: off)
# The log, jaffedrone_log.txt, is set from the app: START + SELECT cycles OFF, BASIC and DETAIL;
# DETAIL adds a status line every second and every button press as the controller sends it.
# exit status 75: the app has just updated itself, so start the new version
while :; do
    ./jaffedrone > log.txt 2>&1
    [ $? -eq 75 ] || break
done

./sysinfo.sh stop jaffedrone
[ -n "$gov_was" ] && echo "$gov_was" > $CPU/cpu0/cpufreq/scaling_governor 2>/dev/null
[ -n "$min_was" ] && echo "$min_was" > $CPU/cpu0/cpufreq/scaling_min_freq 2>/dev/null
