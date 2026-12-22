#include "SliceChain.h"

namespace chain
{

static const juce::Identifier playsOnId ("tvandCellsPlayOn");
static const juce::Identifier playsOnceId ("tvandPlaysOnce");
static const juce::Identifier nextTrackId ("tvandNextTrack");
static const juce::Identifier nextTrackItemId ("tvandNextTrackID");
static const juce::Identifier nextSceneId ("tvandNextScene");

void setPlaysOn (te::Edit& edit, bool shouldPlayOn)
{
    if (shouldPlayOn == playsOn (edit))
        return;

    // A playback setting, like the metronome, so not something to undo
    edit.state.setProperty (playsOnId, shouldPlayOn, nullptr);
    edit.markAsChanged();
}

bool playsOn (te::Edit& edit)
{
    return (bool) edit.state.getProperty (playsOnId, false);
}

void setPlaysOnce (te::Clip& clip, bool shouldPlayOnce)
{
    if (shouldPlayOnce)
        clip.state.setProperty (playsOnceId, true, &clip.edit.getUndoManager());
    else
        clip.state.removeProperty (playsOnceId, &clip.edit.getUndoManager());
}

bool playsOnce (te::Clip& clip)
{
    return (bool) clip.state.getProperty (playsOnceId, false);
}

void setNext (te::Clip& clip, Next next)
{
    auto um = &clip.edit.getUndoManager();

    if (next.isValid())
    {
        clip.state.setProperty (nextTrackId, next.track, um);

        // Rows can be added or deleted above it later, so remember which track it is too
        if (auto track = te::getAudioTracks (clip.edit)[next.track])
            clip.state.setProperty (nextTrackItemId, track->itemID.toVar(), um);

        clip.state.setProperty (nextSceneId, next.scene, um);
    }
    else
    {
        clip.state.removeProperty (nextTrackId, um);
        clip.state.removeProperty (nextTrackItemId, um);
        clip.state.removeProperty (nextSceneId, um);
    }
}

Next getNext (te::Clip& clip)
{
    int track = clip.state.getProperty (nextTrackId, -1);

    if (clip.state.hasProperty (nextTrackItemId))
    {
        const auto id = te::EditItemID::fromVar (clip.state[nextTrackItemId]);
        const auto tracks = te::getAudioTracks (clip.edit);
        track = -1;

        for (int i = 0; i < tracks.size(); ++i)
            if (tracks[i]->itemID == id)
                track = i;
    }

    return { track, (int) clip.state.getProperty (nextSceneId, -1) };
}

te::Clip* getNextClip (te::Clip& clip)
{
    const auto next = getNext (clip);

    if (! next.isValid())
        return nullptr;

    auto tracks = te::getAudioTracks (clip.edit);

    if (auto track = tracks[next.track])
        if (auto slot = track->getClipSlotList().getClipSlots()[next.scene])
            return slot->getClip();

    return nullptr;
}

bool isFollowerInScene (te::ClipSlot& slot)
{
    const int sceneIndex = slot.getIndex();
    auto tracks = te::getAudioTracks (slot.edit);
    const int trackIndex = tracks.indexOf (dynamic_cast<te::AudioTrack*> (&slot.track));

    if (trackIndex < 0)
        return false;

    for (auto track : tracks)
        if (auto other = track->getClipSlotList().getClipSlots()[sceneIndex])
            if (auto clip = other->getClip())
            {
                const auto next = getNext (*clip);

                if (next.track == trackIndex && next.scene == sceneIndex && clip != slot.getClip())
                    return true;
            }

    return false;
}

} // namespace chain

//==============================================================================
SliceSequencer::SliceSequencer (te::Edit& e)
    : edit (e)
{
    startTimerHz (30);
}

SliceSequencer::~SliceSequencer() = default;

void SliceSequencer::timerCallback()
{
    checkNow();
}

void SliceSequencer::checkNow()
{
    if (! edit.getTransport().isPlaying() || ! chain::playsOn (edit))
        return;

    constexpr double leadBeats = 1.0;   // queue the hand-over this long before the end

    for (auto track : te::getAudioTracks (edit))
    {
        for (auto slot : track->getClipSlotList().getClipSlots())
        {
            auto clip = slot->getClip();

            if (clip == nullptr || ! chain::playsOnce (*clip))
                continue;

            auto lh = clip->getLaunchHandle();

            if (lh == nullptr || lh->getPlayingStatus() != te::LaunchHandle::PlayState::playing
                || lh->getQueuedStatus() == te::LaunchHandle::QueueState::stopQueued)
                continue;

            const auto played = lh->getPlayedMonotonicRange();

            if (! played)
                continue;

            const double start = played->v.getStart().inBeats();
            const double length = clip->isLooping() ? clip->getLoopRangeBeats().getLength().inBeats()
                                                    : clip->getLengthInBeats().inBeats();

            if (length <= 0.0)
                continue;

            // The cell may have looped a few times before it was told to play on,
            // so it hands over at the end of the pass it is in now
            const double playedBeats = played->v.getLength().inBeats();
            const double passes = std::floor (playedBeats / length) + 1.0;
            const double endBeat = start + passes * length;

            if (playedBeats < passes * length - leadBeats)
                continue;

            auto it = handled.find (clip->itemID);

            if (it != handled.end() && std::abs (it->second - endBeat) < 0.001)
                continue;   // already queued

            handled[clip->itemID] = endBeat;

            const te::MonotonicBeat end { te::BeatPosition::fromBeats (endBeat) };

            if (auto next = chain::getNextClip (*clip))
            {
                // Make room on the next cell's track, then start it at the exact beat we end
                if (auto nextTrack = dynamic_cast<te::AudioTrack*> (next->getTrack()))
                    for (auto s : nextTrack->getClipSlotList().getClipSlots())
                        if (auto other = s->getClip(); other != nullptr && other != next && other != clip)
                            if (auto olh = other->getLaunchHandle())
                                if (olh->getPlayingStatus() == te::LaunchHandle::PlayState::playing)
                                    olh->stop (end);

                if (auto nlh = next->getLaunchHandle())
                    nlh->play (end);
            }

            lh->stop (end);
        }
    }

    // Forget clips that are gone
    for (auto it = handled.begin(); it != handled.end();)
    {
        if (te::findClipForID (edit, it->first) == nullptr)
            it = handled.erase (it);
        else
            ++it;
    }
}
