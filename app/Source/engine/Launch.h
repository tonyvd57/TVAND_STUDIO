#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

/**
    Starting and stopping cells, quantised to the song's launch grid.

    These wrap Tracktion's LaunchHandle so the views only say "launch this
    cell" or "launch this scene" and never deal with beat positions.
*/
namespace launch
{
    /** The next quantised beat (in monotonic beats) at which a launch or stop should happen. */
    te::MonotonicBeat nextLaunchPosition (te::Edit&, const te::LaunchQuantisation&);

    /** The launch quantisation that applies to a clip: its own, or the song's. */
    const te::LaunchQuantisation& quantisationFor (te::Clip&);

    /** Starts the clip at the next quantise point, stops any other clip on its
        track, and starts the transport if it isn't running. */
    void launchClip (te::Clip&);

    /** Starts the clip like launchClip, unless it is playing already, and stops
        the cells on all other tracks, so only this one is heard. */
    void launchClipAlone (te::Clip&);

    /** Stops the clip at the next quantise point. */
    void stopClip (te::Clip&);

    /** Launches every filled cell in the scene (column) and stops tracks whose
        cell is empty. A merged cell belongs to every column it covers. When cells play on rather than loop, the ones that a chain
        in the same scene hands over to are left to the chain. */
    void launchScene (te::Scene&);

    /** Stops whatever is playing or queued on the track. */
    void stopTrack (te::AudioTrack&);

    /** Stops every launched clip in the song. The transport keeps running. */
    void stopAllClips (te::Edit&);

    /** The clip on the track that is playing or queued to play, if any. */
    te::Clip* getActiveClip (te::AudioTrack&);

    bool isPlaying (te::LaunchHandle&);
    bool isPlayQueued (te::LaunchHandle&);
    bool isStopQueued (te::LaunchHandle&);

    /** Progress through the clip's loop, 0..1, when it is playing. */
    std::optional<float> getProgress (te::Clip&);
}
