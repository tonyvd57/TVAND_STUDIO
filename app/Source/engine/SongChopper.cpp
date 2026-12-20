#include "SongChopper.h"
#include "ui/Theme.h"

namespace chopper
{

int Plan::numSlices() const
{
    const double sliceBeats = barsPerSlice * beatsPerBar;

    if (sliceBeats <= 0.0 || totalBeats <= 0.0)
        return 0;

    return (int) std::ceil (totalBeats / sliceBeats - 0.01);   // ignore a sliver at the end
}

te::BeatRange Plan::sliceRange (int index) const
{
    const double sliceBeats = barsPerSlice * beatsPerBar;
    const double start = index * sliceBeats;
    const double length = std::min (sliceBeats, totalBeats - start);

    return { te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (std::max (0.0, length)) };
}

bool preparePlan (te::Engine& engine, Plan& plan)
{
    const te::AudioFile audioFile (engine, plan.file);
    const auto info = audioFile.getInfo();

    if (! info.wasParsedOk || info.sampleRate <= 0.0 || info.lengthInSamples <= 0 || plan.sourceBpm <= 0.0)
        return false;

    plan.totalBeats = info.getLengthInSeconds() * plan.sourceBpm / 60.0;
    return plan.totalBeats > 0.0;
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

te::WaveAudioClip::Ptr insertSlice (te::ClipSlot& slot, const Plan& plan, int sliceIndex)
{
    auto& edit = slot.edit;
    const auto range = plan.sliceRange (sliceIndex);

    if (range.getLength() <= te::BeatDuration())
        return nullptr;

    const auto name = plan.file.getFileNameWithoutExtension() + " " + juce::String (sliceIndex + 1);

    auto clip = te::insertWaveClip (slot, name, plan.file,
                                    te::createClipPosition (edit.tempoSequence,
                                                            te::BeatRange { te::BeatPosition(), range.getLength() }),
                                    te::DeleteExistingClips::yes);

    if (clip == nullptr)
        return nullptr;

    const te::AudioFile audioFile (edit.engine, plan.file);

    clip->setUsesProxy (false);
    clip->setTimeStretchMode (te::TimeStretcher::soundtouchBetter);
    clip->getLoopInfo().setBpm (plan.sourceBpm, audioFile.getInfo());
    clip->getLoopInfo().setNumBeats (plan.totalBeats);
    clip->setAutoTempo (true);
    clip->setLoopRangeBeats (range);

    return clip;
}

int chopIntoScene (te::Edit& edit, const Plan& plan, int sceneIndex)
{
    const int n = plan.numSlices();

    if (n <= 0)
        return 0;

    ensureScenes (edit, sceneIndex + 1);
    ensureTracks (edit, n);

    int filled = 0;
    auto tracks = te::getAudioTracks (edit);

    for (int i = 0; i < n && i < tracks.size(); ++i)
    {
        auto slots = tracks[i]->getClipSlotList().getClipSlots();

        if (auto slot = slots[sceneIndex])
            if (insertSlice (*slot, plan, i) != nullptr)
                ++filled;
    }

    return filled;
}

int chopDownTrack (te::Edit& edit, const Plan& plan, int trackIndex)
{
    const int n = plan.numSlices();

    if (n <= 0)
        return 0;

    ensureTracks (edit, trackIndex + 1);
    ensureScenes (edit, n);

    auto tracks = te::getAudioTracks (edit);
    auto track = tracks[trackIndex];

    if (track == nullptr)
        return 0;

    int filled = 0;
    auto slots = track->getClipSlotList().getClipSlots();

    for (int i = 0; i < n && i < slots.size(); ++i)
        if (insertSlice (*slots[i], plan, i) != nullptr)
            ++filled;

    return filled;
}

} // namespace chopper
