#include "StemExtractor.h"
#include "CellMerge.h"
#include "ClipLoader.h"
#include "Launch.h"
#include "SliceChain.h"
#include "SongChopper.h"
#include "ui/Theme.h"

namespace stems
{

// On a stem's track: which track it was split from, and which part it holds
static const juce::Identifier masterTrackId ("tvandStemMaster");
static const juce::Identifier roleId ("tvandStemRole");

// On a stem's clip: the cell it was split from
static const juce::Identifier masterClipId ("tvandStemMasterClip");

// Which engine made it, and whether a later extraction of the same cell replaced it
static const juce::Identifier engineId ("tvandStemEngine");
static const juce::Identifier outdatedId ("tvandStemOutdated");

/** Every part the engines can find, in the order of the rows. */
static const std::pair<const char*, const char*> roleNames[]
{
    { "drums", "Drums" },
    { "bass", "Bass" },
    { "piano", "Piano" },
    { "keys", "Keys" },
    { "ac_guitar", "Acoustic guitar" },
    { "e_guitar", "Electric guitar" },
    { "strings", "Strings" },
    { "wind", "Wind" },
    { "pitched_perc", "Pitched percussion" },
    { "sitar", "Sitar" },
    { "other", nullptr },               // Demucs: everything melodic, named after the guess
    { "vocals", "Vocals" },
    { "sfx", "Sound effects" },
    { "rest", "Other" }                 // DeFormer: what it couldn't place
};

static int orderOfRole (const juce::String& role)
{
    int i = 0;

    for (auto& [id, name] : roleNames)
    {
        if (role == id)
            return i;

        ++i;
    }

    return i;
}

static juce::String nameForRole (const juce::String& role, const juce::String& melodicGuess)
{
    for (auto& [id, name] : roleNames)
        if (role == id && name != nullptr)
            return name;

    return melodicGuess;
}

static te::ClipSlot* getSlot (te::AudioTrack& track, int scene)
{
    return track.getClipSlotList().getClipSlots()[scene];
}

static bool isStemTrackOf (te::AudioTrack& track, te::AudioTrack& master)
{
    return track.state.hasProperty (masterTrackId)
        && te::EditItemID::fromVar (track.state[masterTrackId]) == master.itemID;
}

/** The row for a stem: one that already holds this part of the master's row and
    is free in this column, otherwise a new one below the master's other stems. */
static te::AudioTrack* getTrackForStem (te::AudioTrack& master, const juce::String& role,
                                        const juce::String& name, int scene)
{
    auto& edit = master.edit;
    te::AudioTrack* last = &master;

    for (auto track : te::getAudioTracks (edit))
    {
        if (! isStemTrackOf (*track, master))
            continue;

        if (track->state[roleId].toString() == role)
            if (auto slot = getSlot (*track, scene); slot != nullptr && slot->getClip() == nullptr)
                return track;

        last = track;
    }

    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (master.getParentTrack(), last), nullptr);

    if (track == nullptr)
        return nullptr;

    auto um = &edit.getUndoManager();
    track->setName (name);
    track->setColour (theme::trackColour (te::getAudioTracks (edit).indexOf (track.get())));
    track->state.setProperty (masterTrackId, master.itemID.toVar(), um);
    track->state.setProperty (roleId, role, um);
    track->getClipSlotList().ensureNumberOfSlots (edit.getSceneList().getScenes().size());
    return track.get();
}

/** Marks a clip as a stem and gives it its master's place in a chain. */
static void setUpStemClip (te::WaveAudioClip& clip, te::AudioTrack& track, te::Clip& master, int engine)
{
    auto um = &clip.edit.getUndoManager();
    clip.setName (track.getName() + ": " + master.getName());
    clip.state.setProperty (masterClipId, master.itemID.toVar(), um);
    clip.state.setProperty (engineId, engine, um);

    merge::copySpan (master, clip);

    // A stem of a chained section plays once and hands over along its own row, like its master
    chain::setPlaysOnce (clip, chain::playsOnce (master));

    if (const auto next = chain::getNext (master); next.isValid())
        chain::setNext (clip, { te::getAudioTracks (clip.edit).indexOf (&track), next.scene });
}

/** A silent file as long as the given one, next to it. */
static juce::File getSilenceLike (te::Engine& engine, const juce::File& stem)
{
    const auto file = stem.getSiblingFile ("silence.wav");

    if (file.existsAsFile())
        return file;

    const auto info = te::AudioFile (engine, stem).getInfo();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());

    if (stream == nullptr || info.sampleRate <= 0.0)
        return {};

    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (info.sampleRate)
                                                   .withNumChannels (1).withBitsPerSample (16));
    juce::AudioBuffer<float> silence (1, (int) info.lengthInSamples);
    silence.clear();

    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (silence, 0, silence.getNumSamples()))
        return {};

    return file;
}

/** In a chain, an instrument that rests for a section still needs a cell there,
    or its row would stop and not come back in later. The sections are split one
    by one, so which instruments there are only turns out along the way: this puts
    silence into every gap that the sections done so far leave in the stem rows. */
static void fillRests (te::AudioTrack& masterTrack)
{
    auto& edit = masterTrack.edit;

    for (auto masterSlot : masterTrack.getClipSlotList().getClipSlots())
    {
        auto master = masterSlot->getClip();

        if (master == nullptr || ! chain::playsOnce (*master))
            continue;

        const auto existing = getStemsOf (*master);
        auto example = existing.empty() ? nullptr : dynamic_cast<te::WaveAudioClip*> (existing.front());

        if (example == nullptr)
            continue;

        for (auto track : te::getAudioTracks (edit))
        {
            auto slot = isStemTrackOf (*track, masterTrack) ? getSlot (*track, masterSlot->getIndex()) : nullptr;

            if (slot == nullptr || slot->getClip() != nullptr)
                continue;

            chopper::Plan plan;
            plan.file = getSilenceLike (edit.engine, example->getSourceFileReference().getFile());

            if (! chopper::preparePlan (edit.engine, plan))
                break;

            const double secondsPerBeat = 60.0 / juce::jmax (1.0, cliploader::getSourceBpm (*example));
            const auto range = example->getLoopRangeBeats();

            if (auto clip = chopper::insertSection (*slot, plan, { range.getStart().inBeats() * secondsPerBeat,
                                                                   range.getEnd().inBeats() * secondsPerBeat,
                                                                   range.getLength().inBeats() }, 0))
                setUpStemClip (*clip, *track, *master, example->state[engineId]);
        }
    }
}

std::vector<te::WaveAudioClip::Ptr> placeStems (te::WaveAudioClip& master, const stemtools::Separation& separation)
{
    std::vector<te::WaveAudioClip::Ptr> placed;
    auto slot = master.getClipSlot();
    auto masterTrack = slot != nullptr ? dynamic_cast<te::AudioTrack*> (&slot->track) : nullptr;

    if (masterTrack == nullptr)
        return placed;

    auto& edit = master.edit;
    const int scene = slot->getIndex();
    const double beats = master.getLoopRangeBeats().getLength().inBeats();
    edit.getUndoManager().beginNewTransaction ("Extract stems");
    const auto earlierStems = getStemsOf (master);

    auto ordered = separation.stems;
    std::stable_sort (ordered.begin(), ordered.end(), [] (auto& a, auto& b)
    {
        return orderOfRole (a.role) < orderOfRole (b.role);
    });

    for (const auto& stem : ordered)
    {
        chopper::Plan plan;
        plan.file = stem.file;

        if (! chopper::preparePlan (edit.engine, plan))
            continue;

        const auto name = nameForRole (stem.role, separation.melodicGuess);
        auto track = getTrackForStem (*masterTrack, stem.role, name, scene);
        auto stemSlot = track != nullptr ? getSlot (*track, scene) : nullptr;

        if (stemSlot == nullptr)
            continue;

        auto clip = chopper::insertSection (*stemSlot, plan, 
                                            { separation.startSeconds, separation.startSeconds + separation.lengthSeconds, beats }, 0);

        if (clip == nullptr)
            continue;

        setUpStemClip (*clip, *track, master, (int) separation.engine);
        placed.push_back (clip);
    }

    if (placed.empty())
        return placed;

    for (auto stem : earlierStems)
        stem->state.setProperty (outdatedId, true, &edit.getUndoManager());

    fillRests (*masterTrack);

    if (masterTrack->getName() == "Track " + juce::String (te::getAudioTracks (edit).indexOf (masterTrack) + 1))
        masterTrack->setName ("Master");

    // If the master is sounding right now, the stems take over from the same point.
    // The engine only keeps them in step when it is also told when to start: now.
    if (auto lh = master.getLaunchHandle(); lh != nullptr && launch::isPlaying (*lh))
        if (auto context = edit.getTransport().getCurrentPlaybackContext())
            if (const auto now = context->getSyncPoint())
                for (auto& clip : placed)
                    if (auto stemHandle = clip->getLaunchHandle())
                        stemHandle->playSynced (*lh, now->monotonicBeat);

    hearMaster (master, false);
    return placed;
}

std::vector<te::Clip*> getStemsOf (te::Clip& master)
{
    std::vector<te::Clip*> found;

    for (auto track : te::getAudioTracks (master.edit))
        for (auto slot : track->getClipSlotList().getClipSlots())
            if (auto clip = slot->getClip())
                if (isStem (*clip) && te::EditItemID::fromVar (clip->state[masterClipId]) == master.itemID)
                    found.push_back (clip);

    return found;
}

bool isStem (te::Clip& clip)
{
    return clip.state.hasProperty (masterClipId);
}

te::Clip* getMasterOf (te::Clip& stem)
{
    return isStem (stem) ? te::findClipForID (stem.edit, te::EditItemID::fromVar (stem.state[masterClipId])) : nullptr;
}

juce::String getInstrumentOf (te::Clip& stem)
{
    auto track = stem.getTrack();

    if (! isStem (stem) || track == nullptr)
        return {};

    const auto role = track->state[roleId].toString();
    return role == "rest" ? juce::String() : nameForRole (role, {});
}

bool hasStemsFrom (te::Clip& master, stemtools::Engine engine)
{
    // Stems from before there was a choice don't say, and came from Demucs
    const auto found = getStemsOf (master);
    return std::any_of (found.begin(), found.end(), [engine] (auto stem)
    {
        return (int) stem->state.getProperty (engineId, (int) stemtools::Engine::demucs) == (int) engine;
    });
}

void hearMaster (te::Clip& master, bool shouldHearMaster)
{
    master.setMuted (! shouldHearMaster);

    for (auto stem : getStemsOf (master))
        stem->setMuted (shouldHearMaster || (bool) stem->state[outdatedId]);
}

} // namespace stems

//==============================================================================
StemExtractor::StemExtractor (te::Edit& e, const juce::File& folder)
    : juce::Thread ("Stem extraction"), edit (e), stemsFolder (folder)
{
    weakThis = this;
}

StemExtractor::~StemExtractor()
{
    stopThread (15000);
}

void StemExtractor::extract (te::WaveAudioClip& clip, stemtools::Engine engine)
{
    if (isWaitingOrRunning (clip.itemID))
        return;

    // The part of the source file that the cell loops
    const double secondsPerBeat = 60.0 / juce::jmax (1.0, cliploader::getSourceBpm (clip));
    const auto range = clip.getLoopRangeBeats();

    Job job;
    job.clipID = clip.itemID;
    job.engine = engine;
    job.name = clip.getName();
    job.source = clip.getSourceFileReference().getFile();
    job.startSeconds = range.getStart().inBeats() * secondsPerBeat;
    job.lengthSeconds = range.getLength().inBeats() * secondsPerBeat;

    // Demucs has a fixed set of rows, so in a chain it can fill them all at once.
    // For DeFormer that would be 12 rows; fillRests adds what is needed instead.
    job.keepSilent = chain::playsOnce (clip);

    queue.push_back (job);

    if (queue.size() == 1)
        startNext();

    sendChangeMessage();
}

void StemExtractor::cancel()
{
    queue.clear();
    signalThreadShouldExit();
    ++generation;
    sendChangeMessage();
}

bool StemExtractor::isWaitingOrRunning (te::EditItemID id) const
{
    return std::any_of (queue.begin(), queue.end(), [id] (auto& job) { return job.clipID == id; });
}

bool StemExtractor::isUsing (stemtools::Engine engine) const
{
    return std::any_of (queue.begin(), queue.end(), [engine] (auto& job) { return job.engine == engine; });
}

juce::String StemExtractor::getStatusText() const
{
    if (queue.empty())
        return {};

    auto text = step + ": " + queue.front().name;

    if (queue.size() > 1)
        text << "  (" << (int) queue.size() - 1 << " more waiting)";

    return text;
}

void StemExtractor::startNext()
{
    if (queue.empty())
        return;

    // After a cancel the thread may need a moment to end
    stopThread (15000);
    ++generation;
    current = queue.front();
    step = "Starting";
    progress = 0.0;
    startThread (juce::Thread::Priority::low);
}

void StemExtractor::run()
{
    const int startedAs = generation;
    const auto result = doJob();

    if (threadShouldExit())
    {
        if (current.folder != juce::File())
            current.folder.deleteRecursively();

        return;
    }

    juce::MessageManager::callAsync ([weak = weakThis, result, startedAs, job = current]
    {
        if (weak != nullptr && weak->generation == startedAs)
            weak->jobFinished (job, result);
        else if (job.folder != juce::File())
            job.folder.deleteRecursively();     // cancelled while this message was on its way
    });
}

/** How much of the audio around a cell stays in its stem files. */
static constexpr double edgeSeconds = 0.25;

/** Writes a cell's part of the source, plus some audio around it, to a WAV file.
    Where the source has no audio, before its start or past its end, it is silent.
    startInDest and length tell which part of the file the stems should cover:
    the cell and its edges. The rest is there to help the separation. */
static juce::Result writeSection (const juce::File& source, double startSeconds, double lengthSeconds,
                                  const juce::File& dest, juce::int64& startInDest, juce::int64& length)
{
    constexpr double contextSeconds = 4.0;

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));

    if (reader == nullptr || reader->sampleRate <= 0.0)
        return juce::Result::fail ("Couldn't read " + source.getFullPathName());

    const double rate = reader->sampleRate;
    const auto first = (juce::int64) std::llround ((startSeconds - edgeSeconds) * rate);
    length = (juce::int64) std::llround ((lengthSeconds + 2.0 * edgeSeconds) * rate);
    const auto context = (juce::int64) (contextSeconds * rate);
    const auto from = juce::jmin (first, juce::jmax ((juce::int64) 0, first - context));
    const auto to = juce::jmax (first + length, juce::jmin (reader->lengthInSamples, first + length + context));
    startInDest = first - from;

    dest.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream());

    if (stream == nullptr)
        return juce::Result::fail ("Couldn't write " + dest.getFullPathName());

    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                   .withSampleRate (rate)
                                                   .withNumChannels ((int) juce::jmin (2u, reader->numChannels))
                                                   .withBitsPerSample (32)
                                                   .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));

    if (writer == nullptr || ! writer->writeFromAudioReader (*reader, from, to - from))
        return juce::Result::fail ("Couldn't write " + dest.getFullPathName());

    return juce::Result::ok();
}

juce::Result StemExtractor::doJob()
{
    const auto shouldStop = [this] { return threadShouldExit(); };

    // The helpers report often, so the window is only told about visible changes
    const stemtools::OnProgress onProgress = [this, lastText = juce::String(), lastPercent = -1] (const juce::String& what, double fraction) mutable
    {
        const int percent = juce::roundToInt (fraction * 100.0);

        if (what == lastText && percent == lastPercent)
            return;

        lastText = what;
        lastPercent = percent;

        juce::MessageManager::callAsync ([weak = weakThis, startedAs = generation, what, fraction]
        {
            if (weak != nullptr && weak->generation == startedAs)
            {
                weak->step = what;
                weak->progress = fraction;
                weak->sendChangeMessage();
            }
        });
    };

    if (! stemtools::isReady (current.engine))
        if (auto r = stemtools::setUp (current.engine, onProgress, shouldStop); r.failed())
            return juce::Result::fail ("Setting up the stem extraction didn't work.\n\n" + r.getErrorMessage());

    onProgress ("Extracting stems", 0.0);

    const auto folderName = juce::File::createLegalFileName (current.name).trim();
    current.folder = stemsFolder.getNonexistentChildFile (folderName.isEmpty() ? "Cell" : folderName, {}, true);

    if (! current.folder.createDirectory())
        return juce::Result::fail ("Couldn't create " + current.folder.getFullPathName());

    const auto section = current.folder.getChildFile ("section.wav");
    juce::int64 start = 0, length = 0;
    auto result = writeSection (current.source, current.startSeconds, current.lengthSeconds, section, start, length);

    current.separation.startSeconds = edgeSeconds;
    current.separation.lengthSeconds = current.lengthSeconds;

    if (result.wasOk())
        result = stemtools::separate (current.engine, section, start, length, current.keepSilent, current.folder,
                                      current.separation, onProgress, shouldStop);

    section.deleteFile();

    if (result.failed())
        current.folder.deleteRecursively();

    return result;
}

void StemExtractor::jobFinished (const Job& done, const juce::Result& result)
{
    queue.pop_front();
    juce::String error;

    if (result.failed())
    {
        error = result.getErrorMessage();

        // Whatever stopped the set-up would most likely stop it for the rest too
        if (! stemtools::isReady (done.engine))
            queue.erase (std::remove_if (queue.begin(), queue.end(), [&done] (auto& job) { return job.engine == done.engine; }),
                         queue.end());
    }
    else if (auto master = dynamic_cast<te::WaveAudioClip*> (te::findClipForID (edit, done.clipID)))
    {
        if (stems::placeStems (*master, done.separation).empty())
            error = "The stems couldn't be added to the grid. The files are in " + done.folder.getFullPathName();
    }
    else
    {
        // The cell was cleared or replaced meanwhile, so nobody is waiting for its stems
        done.folder.deleteRecursively();
    }

    startNext();
    sendChangeMessage();

    if (error.isNotEmpty() && onError)
        onError ("\"" + done.name + "\"\n\n" + error);
}
