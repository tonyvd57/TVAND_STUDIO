#include "ClipLoader.h"

namespace cliploader
{

bool isAudioFile (const juce::File& f)
{
    return f.hasFileExtension (te::soundFileExtensions);
}

double guessBpmFromLength (double lengthInSeconds, double songBpm)
{
    if (lengthInSeconds <= 0.0 || songBpm <= 0.0)
        return songBpm;

    // First try: the file is a loop of 1, 2, 4, 8 or 16 bars whose tempo is
    // close to the song's. Accept the best fit only if it is within 25% of the
    // song tempo, because a bigger stretch than that is almost always wrong.
    double best = songBpm;
    double bestDistance = std::numeric_limits<double>::max();

    for (int bars : { 1, 2, 4, 8, 16 })
    {
        const double bpm = bars * 4.0 * 60.0 / lengthInSeconds;

        // Compare on a log scale so 60 vs 120 is as far as 120 vs 240.
        const double distance = std::abs (std::log2 (bpm / songBpm));

        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = bpm;
        }
    }

    if (bestDistance <= std::log2 (1.25))
        return best;

    // Otherwise it is a recording of any length, not a loop: assume it was
    // played at the song tempo and only nudge it so it spans a whole number of
    // bars. For a long recording that is a change of well under 1%.
    const double wholeBars = std::max (1.0, std::round (lengthInSeconds * songBpm / 240.0));
    return wholeBars * 240.0 / lengthInSeconds;
}

static double getSongBpm (te::Edit& edit)
{
    if (auto tempo = edit.tempoSequence.getTempo (0))
        return tempo->getBpm();

    return 120.0;
}

static te::AudioFileInfo getInfo (te::WaveAudioClip& clip)
{
    return te::AudioFile (clip.edit.engine, clip.getSourceFileReference().getFile()).getInfo();
}

static void fitClipToSong (te::WaveAudioClip& clip, double sourceBpm, double numBeats)
{
    auto& ts = clip.edit.tempoSequence;

    clip.setUsesProxy (false);
    clip.setTimeStretchMode (te::TimeStretcher::soundtouchBetter);
    clip.getLoopInfo().setBpm (sourceBpm, getInfo (clip));
    clip.getLoopInfo().setNumBeats (numBeats);
    clip.setAutoTempo (true);

    const te::BeatRange range { te::BeatPosition(), te::BeatDuration::fromBeats (numBeats) };
    clip.setPosition (te::createClipPosition (ts, range));
    clip.setLoopRangeBeats (range);
}

te::WaveAudioClip::Ptr loadFileIntoSlot (te::ClipSlot& slot, const juce::File& file)
{
    if (! isAudioFile (file))
        return nullptr;

    auto& edit = slot.edit;
    const te::AudioFile audioFile (edit.engine, file);
    const auto info = audioFile.getInfo();

    if (! info.wasParsedOk || info.sampleRate <= 0.0 || info.lengthInSamples <= 0)
        return nullptr;

    const double seconds = info.getLengthInSeconds();
    const double songBpm = getSongBpm (edit);

    double sourceBpm = info.loopInfo.getBpm (info);

    // Metadata that would mean more than a 2x stretch is more likely wrong
    // than right (a 10-minute file tagged "4 bars", say); fall back to the guess.
    if (sourceBpm <= 0.0 || sourceBpm > songBpm * 2.0 || sourceBpm < songBpm * 0.5)
        sourceBpm = guessBpmFromLength (seconds, songBpm);

    const double numBeats = std::max (1.0, std::round (seconds * sourceBpm / 60.0));

    auto clip = te::insertWaveClip (slot, file.getFileNameWithoutExtension(), file,
                                    te::createClipPosition (edit.tempoSequence,
                                                            te::BeatRange { te::BeatPosition(), te::BeatDuration::fromBeats (numBeats) }),
                                    te::DeleteExistingClips::yes);

    if (clip == nullptr)
        return nullptr;

    fitClipToSong (*clip, sourceBpm, numBeats);
    return clip;
}

void setSourceBpm (te::WaveAudioClip& clip, double bpm)
{
    if (bpm <= 0.0)
        return;

    const double seconds = getInfo (clip).getLengthInSeconds();
    const double numBeats = std::max (1.0, std::round (seconds * bpm / 60.0));
    fitClipToSong (clip, bpm, numBeats);
}

double getSourceBpm (te::WaveAudioClip& clip)
{
    return clip.getLoopInfo().getBpm (getInfo (clip));
}

void setLoopBars (te::WaveAudioClip& clip, int bars)
{
    if (bars <= 0)
        return;

    // Keep the loop's start (a slice of a longer recording starts mid-file).
    const te::BeatRange range { clip.getLoopRangeBeats().getStart(), te::BeatDuration::fromBeats (bars * 4.0) };
    clip.setPosition (te::createClipPosition (clip.edit.tempoSequence, te::BeatRange { te::BeatPosition(), range.getLength() }));
    clip.setLoopRangeBeats (range);
}

int getLoopBars (te::WaveAudioClip& clip)
{
    return juce::jmax (1, juce::roundToInt (clip.getLoopRangeBeats().getLength().inBeats() / 4.0));
}

} // namespace cliploader
