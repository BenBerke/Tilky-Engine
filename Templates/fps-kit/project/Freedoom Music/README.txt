Freedoom's own music: every song from Freedoom: Phase 1 and Phase 2.

These are kept OUTSIDE the Assets folder on purpose. The editor loads every sound
in Assets into memory when the project opens, and these songs last three and a half
hours, which would take more than 2 GB of memory.

To use a song: copy it into Assets/Music (or any folder under Assets), then pick it
in World Settings > Music, like the kit's own tracks.

Each file is named after the level it plays on in Freedoom:
  Phase 1/E1M1.ogg ... E4M9.ogg, plus Title, Title (Alternate), Intermission, Victory, Ending
  Phase 2/MAP01.ogg ... MAP32.ogg, plus Title, Intermission, Story Text

Licence: Freedoom's music is BSD-3-Clause, the same as the kit's art (see
Assets/Freedoom/COPYING.txt; the composers are listed in Assets/Freedoom/CREDITS.txt).
Keep that licence with your game if you ship any of these.

Freedoom ships these songs as MIDI, which the engine doesn't play, so they were
rendered to .ogg with FluidSynth and the MuseScore General SoundFont (MIT licence,
S. Christian Collins and MuseScore). The tool that made them is
Tools/FpsKit/freedoom_music.py in the engine's source.
