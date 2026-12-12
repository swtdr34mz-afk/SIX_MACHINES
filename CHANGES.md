# SIX MACHINES – changes

The newest first. To release a new version: raise the number in VERSION and put its notes here under
"## <the new number>". After the merge into main the release is made by itself (auto-release.yml), the
firmware is built into it, and the website and the Discord post follow.

## 0.2.0
<!-- no-announce -->
- MIDI CC for every knob: each page's K1-K4 in the pages' order from CC 20 (SOUND 20-23 ... PERFORM 48-51), 0..127 over the knob's range - the scheme all swtdr34mz FM-1 firmwares share. PROGRAM CHANGE picks the picked machine's preset. (Thanks eighthblackbird for the wish!)

## 0.1.9
<!-- no-announce -->
- More sweetspot and kit names are new (same sounds): ACHT, ACHT CLASSIC, ACHT HAT, ACHT CLAP, NEUN, NEUN CLAP.

## 0.1.9
- Follows an external MIDI clock (a user's wish): send it clock over USB or the TRS jack and it plays along, no setting needed. The header shows the leader's tempo with EXT.
- START plays from step 1, STOP stops, CONTINUE goes on where it stopped (or from the song position the leader sends). PLAY on the FM-1 starts on the leader's next bar.
- Delay, LFOs, retrigs and build-ups run at the leader's tempo; your swing stays. No clock goes out while it follows; half a second without clock and it runs on its own tempo again.

## 0.1.8
<!-- no-announce -->
- Some sweetspot and kit names are new (same sounds): TAKTVOLL, TAKTVOLL DEEP, TAKTVOLL SD, TAKTVOLL TOM, TAKTVOLL HH.
