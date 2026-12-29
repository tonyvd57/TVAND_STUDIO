#include "Launch.h"
#include "CellMerge.h"
#include "SliceChain.h"

namespace launch
{

static te::TimePosition getStartOfBar (te::Edit& edit, te::TimePosition t)
{
    auto& ts = edit.tempoSequence;
    const auto barsBeats = ts.toBarsAndBeats (t);
    return ts.toTime (te::tempo::BarsAndBeats { .bars = barsBeats.bars });
}

static te::BeatDuration getLaunchOffset (const te::LaunchQuantisation& lq, te::BeatPosition pos,
                                         std::optional<te::BeatRange> loopRange)
{
    auto quantised = pos;

    for (;;)
    {
        quantised = lq.getNext (quantised);

        if (quantised >= te::BeatPosition())
            break;

        quantised = quantised + te::BeatDuration::fromBeats (0.001);
    }

    if (! loopRange || quantised < loopRange->getEnd())
        return quantised - pos;

    // Past the end of the transport loop: wrap to the first quantise point of the loop.
    quantised = lq.getNext (loopRange->getStart());

    if (! loopRange->contains (quantised))
        quantised = loopRange->getStart();

    if (loopRange->contains (pos))
        return (loopRange->getEnd() - pos) + (quantised - loopRange->getStart());

    return quantised - pos;
}

te::MonotonicBeat nextLaunchPosition (te::Edit& edit, const te::LaunchQuantisation& lq)
{
    auto epc = edit.getTransport().getCurrentPlaybackContext();

    if (epc == nullptr)
        return {};

    auto syncPoint = epc->getSyncPoint();

    if (! syncPoint)
        return {};

    auto& transport = edit.getTransport();
    const auto loopRange = transport.looping.get()
                               ? std::optional (edit.tempoSequence.toBeats (transport.getLoopRange()))
                               : std::nullopt;

    const auto offset = getLaunchOffset (lq, syncPoint->beat, loopRange);
    return { syncPoint->monotonicBeat.v + offset };
}

const te::LaunchQuantisation& quantisationFor (te::Clip& clip)
{
    if (! clip.usesGlobalLaunchQuatisation())
        if (auto own = clip.getLaunchQuantisation())
            return *own;

    return clip.edit.getLaunchQuantisation();
}

static std::optional<te::MonotonicBeat> stopPositionFor (te::Clip& clip)
{
    if (! clip.edit.getTransport().isPlaying())
        return std::nullopt;

    return nextLaunchPosition (clip.edit, quantisationFor (clip));
}

static void startTransportIfStopped (te::Edit& edit)
{
    auto& transport = edit.getTransport();

    if (transport.isPlaying())
        return;

    transport.setPosition (getStartOfBar (edit, transport.startPosition));

    if (auto epc = transport.getCurrentPlaybackContext())
        epc->blockUntilSyncPointChange();
}

void launchClip (te::Clip& clip)
{
    auto& edit = clip.edit;
    const bool wasStopped = ! edit.getTransport().isPlaying();

    startTransportIfStopped (edit);

    if (auto track = dynamic_cast<te::AudioTrack*> (clip.getTrack()))
        for (auto slot : track->getClipSlotList().getClipSlots())
            if (auto other = slot->getClip(); other != nullptr && other != &clip)
                if (auto lh = other->getLaunchHandle())
                    lh->stop (stopPositionFor (*other));

    if (auto lh = clip.getLaunchHandle())
        lh->play (nextLaunchPosition (edit, quantisationFor (clip)));

    if (wasStopped)
        edit.getTransport().play (false);
}

void launchClipAlone (te::Clip& clip)
{
    for (auto track : te::getAudioTracks (clip.edit))
        if (track != clip.getTrack())
            stopTrack (*track);

    if (auto lh = clip.getLaunchHandle())
        if (! isPlayQueued (*lh) && (! isPlaying (*lh) || isStopQueued (*lh)))
            launchClip (clip);
}

void stopClip (te::Clip& clip)
{
    if (auto lh = clip.getLaunchHandle())
        lh->stop (stopPositionFor (clip));
}

void launchScene (te::Scene& scene)
{
    auto& edit = scene.edit;
    const int sceneIndex = scene.getIndex();
    const bool wasStopped = ! edit.getTransport().isPlaying();

    startTransportIfStopped (edit);
    const bool playsOn = chain::playsOn (edit);

    for (auto track : te::getAudioTracks (edit))
    {
        auto slots = track->getClipSlotList().getClipSlots();
        auto slot = slots[sceneIndex];
        te::Clip* target = slot != nullptr ? merge::getClipCovering (*slot) : nullptr;

        // A cell that a chain hands over to is started by the chain, not here
        const bool follower = playsOn && slot != nullptr && chain::isFollowerInScene (*slot);

        for (int i = 0; i < slots.size(); ++i)
        {
            if (auto other = slots[i]->getClip(); other != nullptr && (other != target || follower))
                if (auto lh = other->getLaunchHandle())
                    lh->stop (stopPositionFor (*other));
        }

        if (target != nullptr && ! follower)
            if (auto lh = target->getLaunchHandle())
                lh->play (nextLaunchPosition (edit, quantisationFor (*target)));
    }

    if (wasStopped)
        edit.getTransport().play (false);
}

void stopTrack (te::AudioTrack& track)
{
    for (auto slot : track.getClipSlotList().getClipSlots())
        if (auto clip = slot->getClip())
            if (auto lh = clip->getLaunchHandle())
                if (isPlaying (*lh) || isPlayQueued (*lh))
                    lh->stop (stopPositionFor (*clip));
}

void stopAllClips (te::Edit& edit)
{
    for (auto track : te::getAudioTracks (edit))
        stopTrack (*track);
}

te::Clip* getActiveClip (te::AudioTrack& track)
{
    for (auto slot : track.getClipSlotList().getClipSlots())
        if (auto clip = slot->getClip())
            if (auto lh = clip->getLaunchHandle())
                if (isPlaying (*lh) || isPlayQueued (*lh))
                    return clip;

    return nullptr;
}

bool isPlaying (te::LaunchHandle& lh)
{
    return lh.getPlayingStatus() == te::LaunchHandle::PlayState::playing;
}

bool isPlayQueued (te::LaunchHandle& lh)
{
    return lh.getQueuedStatus() == te::LaunchHandle::QueueState::playQueued;
}

bool isStopQueued (te::LaunchHandle& lh)
{
    return lh.getQueuedStatus() == te::LaunchHandle::QueueState::stopQueued;
}

std::optional<float> getProgress (te::Clip& clip)
{
    auto lh = clip.getLaunchHandle();

    if (lh == nullptr)
        return std::nullopt;

    auto played = lh->getPlayedRange();

    if (! played)
        return std::nullopt;

    auto handle = clip.isLooping()
                      ? te::LauncherClipPlaybackHandle::forLooping (clip.getLoopRangeBeats(), clip.getOffsetInBeats())
                      : te::LauncherClipPlaybackHandle::forOneShot ({ te::toPosition (clip.getOffsetInBeats()), clip.getLengthInBeats() });

    handle.start (played->getStart());
    return handle.getProgress (played->getEnd());
}

} // namespace launch
