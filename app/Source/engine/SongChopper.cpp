#include "SongChopper.h"
#include "ClipLoader.h"
#include "SliceChain.h"
#include "ui/Theme.h"

namespace chopper
{

void Plan::useFixedGrid (double bpm, double startSeconds)
{
    beatTimes.clear();
    beatsDetected = false;
    sourceBpm = juce::jmax (1.0, bpm);
    downbeat = 0;
    barShift = 0;
    firstBeat = 0;

    const double step = 60.0 / sourceBpm;

    for (double t = juce::jmax (0.0, startSeconds); t < lengthSeconds; t += step)
        beatTimes.push_back (t);
}

void Plan::useDetectedBeats (const std::vector<double>& beats, double bpm, int newDownbeat)
{
    beatTimes = beats;
    beatsDetected = true;
    sourceBpm = juce::jmax (1.0, bpm);
    downbeat = juce::jlimit (0, beatsPerBar - 1, newDownbeat);
    setBarShift (barShift);
}

void Plan::setBarShift (int beats)
{
    barShift = ((beats % beatsPerBar) + beatsPerBar) % beatsPerBar;
    firstBeat = beatsDetected ? (downbeat + barShift) % beatsPerBar : barShift;
}

double Plan::firstBarSeconds() const
{
    return firstBeat < (int) beatTimes.size() ? beatTimes[(size_t) firstBeat] : 0.0;
}

std::vector<double> Plan::gridBeats() const
{
    auto grid = beatTimes;

    if (grid.empty() || sourceBpm <= 0.0)
        return grid;

    // Carry the grid on past the last detected beat (a fade-out, say) at the overall tempo
    const double step = 60.0 / sourceBpm;

    for (double t = grid.back() + step; t < lengthSeconds - step * 0.5; t += step)
        grid.push_back (t);

    return grid;
}

std::vector<Section> Plan::sections() const
{
    std::vector<Section> out;
    const auto grid = gridBeats();
    const int sliceBeats = barsPerSlice * beatsPerBar;
    const int n = (int) grid.size();

    if (sliceBeats <= 0 || n == 0 || sourceBpm <= 0.0)
        return out;

    for (int i = firstBeat; i < n; i += sliceBeats)
    {
        Section s;
        s.startSeconds = grid[(size_t) i];

        if (i + sliceBeats < n)
        {
            s.endSeconds = grid[(size_t) (i + sliceBeats)];
            s.beats = sliceBeats;
        }
        else
        {
            // The tail: whatever is left, measured at the overall tempo
            s.endSeconds = lengthSeconds;
            s.beats = juce::jmin ((double) sliceBeats, (s.endSeconds - s.startSeconds) * sourceBpm / 60.0);
        }

        if (s.beats >= beatsPerBar * 0.5 && s.endSeconds > s.startSeconds)
            out.push_back (s);
    }

    return out;
}

bool preparePlan (te::Engine& engine, Plan& plan)
{
    const te::AudioFile audioFile (engine, plan.file);
    const auto info = audioFile.getInfo();

    if (! info.wasParsedOk || info.sampleRate <= 0.0 || info.lengthInSamples <= 0)
        return false;

    plan.lengthSeconds = info.getLengthInSeconds();
    return plan.lengthSeconds > 0.0;
}

void ensureTracks (te::Edit& edit, int numTracks)
{
    const int before = te::getAudioTracks (edit).size();

    if (numTracks <= before)
        return;

    edit.ensureNumberOfAudioTracks (numTracks);

    auto tracks = te::getAudioTracks (edit);
    const int numScenes = edit.getSceneList().getScenes().size();

    for (int i = before; i < tracks.size(); ++i)
    {
        tracks[i]->setName ("Track " + juce::String (i + 1));
        tracks[i]->setColour (theme::trackColour (i));
        tracks[i]->getClipSlotList().ensureNumberOfSlots (numScenes);
    }
}

void ensureScenes (te::Edit& edit, int numScenes)
{
    edit.getSceneList().ensureNumberOfScenes (numScenes);

    const int n = edit.getSceneList().getScenes().size();

    for (auto t : te::getAudioTracks (edit))
        t->getClipSlotList().ensureNumberOfSlots (n);
}

te::WaveAudioClip::Ptr insertSection (te::ClipSlot& slot, const Plan& plan, const Section& section, int sliceIndex)
{
    auto& edit = slot.edit;

    if (section.beats <= 0.0 || section.endSeconds <= section.startSeconds)
        return nullptr;

    const auto name = plan.file.getFileNameWithoutExtension() + " " + juce::String (sliceIndex + 1);
    const auto beats = te::BeatDuration::fromBeats (section.beats);

    auto clip = te::insertWaveClip (slot, name, plan.file,
                                    te::createClipPosition (edit.tempoSequence, te::BeatRange { te::BeatPosition(), beats }),
                                    te::DeleteExistingClips::yes);

    if (clip == nullptr)
        return nullptr;

    // The section's own tempo: its beats over its seconds. Stretching from
    // this to the song tempo puts its bar lines exactly on the song's.
    const double bpm = section.bpm();
    const te::AudioFile audioFile (edit.engine, plan.file);

    clip->setUsesProxy (false);
    clip->setTimeStretchMode (te::TimeStretcher::soundtouchBetter);
    clip->getLoopInfo().setBpm (bpm, audioFile.getInfo());
    clip->getLoopInfo().setNumBeats (plan.lengthSeconds * bpm / 60.0);
    clip->setAutoTempo (true);
    clip->setLoopRangeBeats ({ te::BeatPosition::fromBeats (section.startSeconds * bpm / 60.0), beats });

    chain::setPlaysOnce (*clip, false);
    chain::setNext (*clip, {});

    return clip;
}

/** Puts a section of the recording into a cell. The tail of a recording rarely
    ends on a bar line, so it is filled up with silence to a whole bar to stay in
    time with the other cells when it loops. */
static te::WaveAudioClip::Ptr insertWholeBars (te::ClipSlot& slot, const Plan& plan, const Section& section, int sliceIndex)
{
    auto clip = insertSection (slot, plan, section, sliceIndex);

    if (clip != nullptr)
        cliploader::setLoopBars (*clip, juce::jmax (1, (int) std::ceil (section.beats / plan.beatsPerBar - 0.01)));

    return clip;
}

int chopAlongTrack (te::Edit& edit, const Plan& plan, int trackIndex)
{
    const auto sections = plan.sections();
    const int n = (int) sections.size();

    if (n <= 0)
        return 0;

    ensureTracks (edit, trackIndex + 1);
    ensureScenes (edit, n);

    auto track = te::getAudioTracks (edit)[trackIndex];

    if (track == nullptr)
        return 0;

    auto slots = track->getClipSlotList().getClipSlots();
    std::vector<te::WaveAudioClip::Ptr> clips;

    for (int i = 0; i < n && i < slots.size(); ++i)
        clips.push_back (insertWholeBars (*slots[i], plan, sections[(size_t) i], i));

    // Chain them left to right: each plays once, then hands over to the next
    for (int i = 0; i < (int) clips.size(); ++i)
    {
        if (clips[(size_t) i] == nullptr)
            continue;

        chain::setPlaysOnce (*clips[(size_t) i], true);

        if (i + 1 < (int) clips.size() && clips[(size_t) i + 1] != nullptr)
            chain::setNext (*clips[(size_t) i], { trackIndex, i + 1 });
    }

    return (int) std::count_if (clips.begin(), clips.end(), [] (auto& c) { return c != nullptr; });
}

int chopIntoScene (te::Edit& edit, const Plan& plan, int sceneIndex)
{
    const auto sections = plan.sections();
    const int n = (int) sections.size();

    if (n <= 0)
        return 0;

    ensureScenes (edit, sceneIndex + 1);
    ensureTracks (edit, n);

    int filled = 0;
    auto tracks = te::getAudioTracks (edit);

    for (int i = 0; i < n && i < tracks.size(); ++i)
        if (auto slot = tracks[i]->getClipSlotList().getClipSlots()[sceneIndex])
            if (insertWholeBars (*slot, plan, sections[(size_t) i], i) != nullptr)
                ++filled;

    return filled;
}

} // namespace chopper
