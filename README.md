# TVAND Studio

A personal digital audio workstation for Windows that switches between a
**Live** mode (a clip grid, GarageBand Live Loops style) and a traditional
**Multitrack** timeline. The design spec lives in the project's Claude Doc
"DAW design spec".

Built in C++ on [JUCE](https://juce.com) and
[Tracktion Engine](https://github.com/Tracktion/tracktion_engine). A Python
analysis service (beat tracking, chords, audio-to-MIDI) joins in phase 2.

## Status: phase 1

- Live grid laid out like GarageBand's Live Loops: every row is a track, every
  column is a scene (a section of the song). Click a cell to launch it
  quantised to the bar; the play button above a column starts every cell in
  that column together. Cells along a row belong to one track, so only one of
  them plays at a time. Every cell loops until you click it again. Shift+click
  a cell to stop the other rows and hear it by itself.
- Load any WAV/AIFF/FLAC/OGG/MP3 into a cell (click an empty cell, or drag a file
  onto it). The file's tempo comes from its loop metadata, or is guessed from its
  length; right-click the cell to correct the source tempo or the loop length.
  Cells are time-stretched to the song tempo.
- Song strip along the bottom: load a whole recording (or drop one on it). The
  app finds its beats and bar lines (a built-in onset/tempo tracker; tempo
  drift is followed), draws them on the waveform, and lets you move the bar
  start or set a fixed tempo instead. Pick a section length and chop the song
  at its bar lines along a row (sections in order) or into a column (sections stacked,
  playing together). Sections point into the same file, nothing is copied.
- "Loop cells" in the top bar is on by default. Turn it off and the sections of a
  row play once and hand over to the next on the beat, so the song plays through.
  It can be switched while playing.
- Tracks view of the same song: one lane per track with the playing cell, its
  progress and a level meter. `Tab` switches views, `Space` starts and stops.
- Songs save as `.tvand` files under `Documents\TVAND Studio`.

## Building on Windows

Requirements:

- Visual Studio 2022 or newer with the "Desktop development with C++" workload
  (this brings CMake and Ninja). For Visual Studio 2026 use the generator name
  `"Visual Studio 18 2026"` below.
- Git for Windows (<https://git-scm.com/download/win>), installed with its
  defaults so that `git` is on the PATH. GitHub Desktop alone isn't enough.

```bat
git clone https://github.com/tonyvd57/tvand_studio.git
cd tvand_studio
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The first configure downloads Tracktion Engine and JUCE (a few hundred MB) into
`build\_deps`. The first build takes a while because it compiles the whole engine;
later builds are incremental.

The app ends up at `build\app\TVANDStudio_artefacts\Release\TVAND Studio.exe`.
To work in Visual Studio open `build\TVAND_STUDIO.sln` and set `TVANDStudio` as
the startup project.

### ASIO

For the lowest latency with an audio interface, JUCE needs Steinberg's ASIO SDK,
which can't be redistributed. Download it from
<https://www.steinberg.net/developers/>, unzip it so that
`app\asio_sdk\common\iasiodrv.h` exists, and re-run the configure step. The build
detects the folder and enables ASIO. Without it the app uses WASAPI and
DirectSound, which are fine for composing.

### Building from local JUCE and Tracktion checkouts

To avoid the download, point CMake at existing checkouts:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 ^
  -DFETCHCONTENT_SOURCE_DIR_JUCE=C:\src\JUCE ^
  -DFETCHCONTENT_SOURCE_DIR_TRACKTION_ENGINE=C:\src\tracktion_engine
```

### Building inside Visual Studio instead of the command line

Visual Studio can open the folder directly (**File > Open > Folder**), which uses
its built-in CMake and Ninja with the presets in `CMakePresets.json` (pick
"x64 Release" in the toolbar). The first configure downloads the engine; then
**Build > Build All** and run `TVAND Studio.exe` from the startup-item dropdown.
Git for Windows must be installed and on the PATH for the download to work.

The presets build two files at a time (`"jobs": 2`), because the engine's
source files are large and the MSVC compiler runs out of heap space when one is
compiled per core on a PC with little RAM. With 32 GB or more, raise `jobs`.

## Layout

```
app/Source/
  Main.cpp               JUCE application and main window
  MainComponent.*        Transport bar + the current view, Tab/Space keys
  engine/StudioEngine.*  Owns the Tracktion engine and the open song (te::Edit)
  engine/Launch.*        Quantised launching and stopping of cells and scenes
  engine/ClipLoader.*    Loading audio files into cells; tempo guess, loop length
  ui/TransportBar.*      Play/stop, position, tempo, quantisation, view switch
  ui/live/GridView.*     The Live grid (scene buttons, track headers, cells)
  ui/live/CellComponent.* One cell: launch/stop, load file, context menu
  ui/live/TracksView.*   The Live tracks view (lanes with meters)
  ui/live/SongStrip.*    Bottom strip: load a song, see its beats, chop it into cells
  engine/SongChopper.*   Cutting a recording at its bar lines into section clips
  engine/BeatDetector.*  Beat, tempo and bar-line detection
  engine/SliceChain.*    Chained sections: play once, hand over to the next cell
app/Tests/               Console checks for the beat detector and the hand-over
```

To build the checks, configure with `-DTVAND_BUILD_TESTS=ON` and run
`TVANDBeatTest` (generated drum patterns) and `TVANDChainTest <song.wav>`
(plays a chopped song through the engine offline).

Both views read and write the same `te::Edit`, which is also what the Multitrack
timeline (phase 3) will show.

## Roadmap

1. Engine and Live grid (this phase)
2. Fragment library and search-in-place
3. Multitrack view, performance recording, VST3 instruments
4. Audio-to-MIDI and chord following
5. Multitrack to Live
