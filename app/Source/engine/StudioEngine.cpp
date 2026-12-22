#include "StudioEngine.h"
#include "ui/Theme.h"

StudioEngine::StudioEngine()
{
    newSong();
}

StudioEngine::~StudioEngine()
{
    if (edit != nullptr)
        edit->getTransport().stop (false, false);

    stemExtractor = nullptr;
    edit = nullptr;
}

juce::File StudioEngine::getSongsFolder() const
{
    auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                      .getChildFile ("TVAND Studio");
    folder.createDirectory();
    return folder;
}

juce::File StudioEngine::getSongFile() const
{
    if (edit == nullptr)
        return {};

    return te::EditFileOperations (*edit).getEditFile();
}

void StudioEngine::newSong()
{
    auto file = getSongsFolder().getNonexistentChildFile ("Untitled", songExtension);
    installEdit (te::createEmptyEdit (engine, file));
    setUpDefaultSong();
}

bool StudioEngine::loadSong (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    auto loaded = te::loadEditFromFile (engine, file);

    if (loaded == nullptr)
        return false;

    installEdit (std::move (loaded));
    return true;
}

bool StudioEngine::saveSong()
{
    if (edit == nullptr)
        return false;

    te::EditFileOperations (*edit).save (true, true, false);
    return true;
}

bool StudioEngine::saveSongAs (const juce::File& file)
{
    if (edit == nullptr)
        return false;

    return te::EditFileOperations (*edit).writeToFile (file, false);
}

void StudioEngine::installEdit (std::unique_ptr<te::Edit> newEdit)
{
    if (edit != nullptr)
        edit->getTransport().stop (false, false);

    // Views must be rebuilt before the old Edit goes away, so tell them with
    // the new one already in place.
    sequencer.reset();
    auto oldStems = std::move (stemExtractor);
    auto old = std::move (edit);
    edit = std::move (newEdit);
    sequencer = std::make_unique<SliceSequencer> (*edit);
    stemExtractor = std::make_unique<StemExtractor> (*edit, getSongsFolder().getChildFile ("Stems"));

    edit->ensureNumberOfAudioTracks (1);
    edit->getTransport().ensureContextAllocated();

    if (onSongChanged)
        onSongChanged();

    oldStems = nullptr;
    old = nullptr;
}

void StudioEngine::setUpDefaultSong()
{
    auto& e = *edit;

    e.ensureNumberOfAudioTracks (defaultNumTracks);
    e.getSceneList().ensureNumberOfScenes (defaultNumScenes);

    int index = 0;

    for (auto track : te::getAudioTracks (e))
    {
        track->getClipSlotList().ensureNumberOfSlots (defaultNumScenes);
        track->setName ("Track " + juce::String (index + 1));
        track->setColour (theme::trackColour (index));
        ++index;
    }

    // Columns are shown by number until they are renamed

    if (auto tempo = e.tempoSequence.getTempo (0))
        tempo->setBpm (120.0);

    e.getLaunchQuantisation().type = te::LaunchQType::bar;
    e.clickTrackEnabled = false;

    // A fresh song has nothing worth undoing yet.
    e.getUndoManager().clearUndoHistory();
    e.markAsChanged();
}
