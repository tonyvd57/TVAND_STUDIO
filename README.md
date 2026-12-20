# TVAND Studio

A personal digital audio workstation for Windows that switches between a
**Live** mode (a clip grid, GarageBand Live Loops style) and a traditional
**Multitrack** timeline. The design spec lives in the project's Claude Doc
"DAW design spec".

Built in C++ on [JUCE](https://juce.com) and
[Tracktion Engine](https://github.com/Tracktion/tracktion_engine). A Python
analysis service (beat tracking, chords, audio-to-MIDI) joins in phase 2.

## Status: phase 1

- Live grid: 8 tracks x 8 scenes, click a cell to launch it quantised to the bar,
  click a scene to launch its row.
- Load any WAV/AIFF/FLAC/OGG/MP3 into a cell (click an empty cell, or drag a file
  onto it). The file's tempo comes from its loop metadata, or is guessed from its
  length; right-click the cell to correct the source tempo or the loop length.
  Cells are time-stretched to the song tempo.
- Song strip along the bottom: load a whole recording (or drop one on it), set
  its tempo and a slice length, and chop it at bar lines into the cells of a
  scene (one per track) or down a track (one per scene). Slices point into the
  same file, nothing is copied.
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
  ui/live/SongStrip.*    Bottom strip: load a song, chop it into cells
  engine/SongChopper.*   Slicing a recording into bar-length clips
```

Both views read and write the same `te::Edit`, which is also what the Multitrack
timeline (phase 3) will show.

## Roadmap

1. Engine and Live grid (this phase)
2. Fragment library and search-in-place
3. Multitrack view, performance recording, VST3 instruments
4. Audio-to-MIDI and chord following
5. Multitrack to Live
