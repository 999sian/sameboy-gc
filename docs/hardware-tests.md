# Sound tests on a real GameCube

The sound output was rewritten for the DSP library libansnd, and has only run in
Dolphin. This plan covers SameBoy GC with ROMs. For Game Boy Player mode, use
[Open GameBoy Player's plan](../third_party/open-gameboy-player/docs/hardware-tests.md)
first (tests A1 to A9), then S8 here.

Set **On-screen display** to **Messages + fps**. The line under it reads, for
example, `Gaps 0 50ms DSP3%`: times playback ran out of sound, sound waiting to
be played, and how busy the sound processor is.

| # | Test | How | Pass |
|---|---|---|---|
| S1 | **Sound at all** | Start any game | Music straight away; no hang at start |
| S2 | **60 Hz** | Refresh rate at 60 Hz, 10 minutes | Gaps 0; buffer near 50 ms; DSP about 3% |
| S3 | **Other rates** | Refresh rate at the Game Boy's rate, then 50 Hz if the display takes it | Gaps 0; right pitch; at 50 Hz the game and its music run slower |
| S4 | **Low buffer** | Sound buffer = Low, 10 minutes | Gaps 0; buffer near 42 ms |
| S5 | **Heavy game** | A Game Boy Color game that dips below full speed | Gaps only rise while the frame rate is low, and sound recovers by itself |
| S6 | **Rewind** | Rewind on (uses ARAM). Play 2 minutes, rewind, repeat 5 times | No noise bursts; the rewound picture is intact |
| S7 | **Interruptions** | Menu open and closed 10 times; load a state; fast-forward with sound; change game | Sound returns each time with no loud pop |
| S8 | **Game Boy Player mode** | Enter it, play 5 minutes, leave, start a ROM | Sound in both; no gaps climbing |
| S9 | **Exit** | Exit to Swiss, then start a commercial game | The game's own sound works |

Some games add a gap by themselves at a scene change: Tobu Tobu Girl does so at
the same frame with the old sound output too. One or two in ten minutes that you
can't hear are fine; a steady climb is not.

S1, S2, S6 and S8 matter most: they cover what Dolphin can't vouch for.

## Report

```
Console / region:            Loader:
Video cable or adapter:      Sound path (TV, HDMI adapter, amplifier):
Commit:                      Game:

S1 pass/fail:
S2 pass/fail:   Gaps __  buffer __ ms  DSP __%
S3 pass/fail:   rates tried:            Gaps __
S4 pass/fail:   Gaps __  buffer __ ms
S5 pass/fail:   lowest frame rate __    Gaps __
S6 pass/fail:
S7 pass/fail:   which step:
S8 pass/fail:   Gaps __
S9 pass/fail:
What it sounded like, and when it happened:
```
