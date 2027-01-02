/*
    Makes cells loop without a click.

    Tracktion Engine plays a loop by jumping from its end back to its start.
    Nothing smooths that jump, and the time-stretcher starts afresh there, so
    the sound breaks off mid-wave: a click. The two classes below fix that.

    cmake/PatchTracktion.cmake includes this file in the engine's
    tracktion_WaveNode.cpp, inside the tracktion::engine namespace and after
    the audio readers it uses.
*/

/** Goes from 0 to 1 with no corners at either end, which would be heard as well. */
inline float seamCurve (float x)
{
    return x * x * (3.0f - 2.0f * x);
}

/** What a file sounds like just past its end.

    The seam below lets a loop ring on past its end for a moment. When the loop
    ends where the file does, there is nothing there, so this carries on with the
    start of the loop. If the loop runs on for longer than the file, it is silence.

    Either way it blends over from the file's last few milliseconds, played
    backwards and upside down, which carries the wave on without a corner.
*/
class PastEndOfFileReader final : public SingleInputAudioReader
{
public:
    PastEndOfFileReader (std::unique_ptr<AudioReader> input, SampleCount fileLength, SampleRange loop)
        : SingleInputAudioReader (std::move (input)),
          loopStart (loop.getStart()),
          ending (choc::buffer::createChannelArrayBuffer (source->getNumChannels(),
                                                          (choc::buffer::FrameCount) (0.005 * source->getSampleRate()),
                                                          [] { return 0.0f; }))
    {
        const auto samples = [this] (double seconds) { return (SampleCount) (seconds * source->getSampleRate()); };

        carriesOnWithStart = loop.getLength() > samples (0.1)
                               && loop.getEnd() > fileLength - samples (0.05)
                               && loop.getEnd() < fileLength + samples (0.01);
        end = carriesOnWithStart ? std::min (fileLength, loop.getEnd()) : fileLength;
    }

    SampleCount getPosition() override          { return position; }
    void setPosition (TimePosition t) override  { setPosition (toSamples (t, getSampleRate())); }

    void setPosition (SampleCount t) override
    {
        position = t;
        source->setPosition (t);
    }

    bool readSamples (choc::buffer::ChannelArrayView<float>& destBuffer) override
    {
        using choc::buffer::FrameCount;
        const auto numFrames = destBuffer.getNumFrames();
        const auto numBefore = (FrameCount) std::clamp (end - position, SampleCount (0), (SampleCount) numFrames);
        bool ok = true;

        if (numBefore > 0)
        {
            auto before = destBuffer.getStart (numBefore);
            ok = source->readSamples (before);
        }

        if (numBefore < numFrames)
        {
            auto past = destBuffer.getFrameRange ({ numBefore, numFrames });
            ok = readPastEnd (past, position + numBefore - end) && ok;
        }

        position += numFrames;
        return ok;
    }

private:
    const SampleCount loopStart;
    SampleCount end = 0, position = 0;
    bool carriesOnWithStart = false, hasEnding = false;
    choc::buffer::ChannelArrayBuffer<float> ending;     ///< The last few milliseconds before the end

    bool readPastEnd (choc::buffer::ChannelArrayView<float>& dest, SampleCount framesPastEnd)
    {
        const auto blendLength = (SampleCount) ending.getNumFrames();
        bool ok = true;

        if (framesPastEnd < blendLength && ! hasEnding && end > blendLength)
        {
            auto view = ending.getView();
            source->setPosition (end - blendLength);
            hasEnding = source->readSamples (view);
        }

        if (carriesOnWithStart)
        {
            source->setPosition (loopStart + framesPastEnd);
            ok = source->readSamples (dest);
        }
        else
        {
            dest.clear();
        }

        if (hasEnding)
        {
            for (choc::buffer::ChannelCount c = 0; c < dest.getNumChannels(); ++c)
            {
                const float last = ending.getSample (c, (choc::buffer::FrameCount) blendLength - 1);

                for (choc::buffer::FrameCount i = 0; i < dest.getNumFrames() && framesPastEnd + i < blendLength - 1; ++i)
                {
                    const auto n = framesPastEnd + (SampleCount) i;
                    const float carriedOn = 2.0f * last - ending.getSample (c, (choc::buffer::FrameCount) (blendLength - 2 - n));
                    const float alpha = seamCurve ((float) (n + 1) / (float) blendLength);
                    auto& sample = dest.getSample (c, i);
                    sample = alpha * sample + (1.0f - alpha) * carriedOn;
                }
            }
        }

        return ok;
    }
};

/** Blends the end of a loop into its start.

    When a pass ends, the audio that follows it is read for a few more
    milliseconds and faded out while the next pass fades in.
*/
class LoopSeam
{
public:
    explicit LoopSeam (AudioReader& source)
        : fadeLength ((choc::buffer::FrameCount) (0.008 * source.getSampleRate())),
          fadePosition (fadeLength),
          tail (choc::buffer::createChannelArrayBuffer (source.getNumChannels(), fadeLength, [] { return 0.0f; }))
    {
    }

    /** Reads a block, which may have the end of a pass in it.

        readPart (BeatRange, buffer, proportion of the block) should read a
        part of the block from the loop.
    */
    template <typename ReadPart>
    bool read (AudioReader& source, BeatRange block, BeatRange loop,
               choc::buffer::ChannelArrayView<float>& destBuffer, ReadPart&& readPart)
    {
        using choc::buffer::FrameCount;

        const bool carriesOn = lastEnd && std::abs ((block.getStart() - *lastEnd).inBeats()) < 1.0e-4;
        lastEnd = block.getEnd();

        if (! carriesOn)
            fadePosition = fadeLength;      // It jumped, which the launcher smooths itself

        const auto numFrames = destBuffer.getNumFrames();
        const double length = loop.getLength().inBeats();
        const double start = block.getStart().inBeats(), blockLength = block.getLength().inBeats();

        if (loop.isEmpty() || numFrames == 0 || blockLength <= 0.0 || start < 0.0)
            return readPart (block, destBuffer, 1.0);

        // The end of the pass this block starts in, or of the one before if it starts on it to within a frame
        const double beatsPerFrame = blockLength / numFrames;
        const double passEnd = std::floor ((start + 0.5 * beatsPerFrame) / length) * length;
        const bool startsOnPass = passEnd > 0.0 && std::abs (start - passEnd) <= 0.5 * beatsPerFrame;
        const double seam = startsOnPass ? passEnd : passEnd + length;
        const auto seamFrame = (int64_t) std::llround ((seam - start) / beatsPerFrame);

        if (seamFrame >= (int64_t) numFrames)
        {
            const bool ok = readPart (block, destBuffer, 1.0);
            fadeIn (destBuffer);
            return ok;
        }

        bool ok = true;
        const auto numBefore = (FrameCount) std::max (int64_t (0), seamFrame);
        const auto seamBeat = numBefore > 0 ? BeatPosition::fromBeats (seam) : block.getStart();

        if (numBefore > 0)
        {
            auto before = destBuffer.getStart (numBefore);
            ok = readPart (BeatRange (block.getStart(), seamBeat), before, numBefore / (double) numFrames);
            fadeIn (before);
        }

        if (numBefore > 0 || carriesOn)
            readTail (source);

        auto after = destBuffer.getFrameRange ({ numBefore, numFrames });
        ok = readPart (BeatRange (seamBeat, block.getEnd()), after, 1.0 - numBefore / (double) numFrames) && ok;
        fadeIn (after);
        return ok;
    }

private:
    const choc::buffer::FrameCount fadeLength;
    choc::buffer::FrameCount fadePosition;
    choc::buffer::ChannelArrayBuffer<float> tail;
    std::optional<BeatPosition> lastEnd;

    void readTail (AudioReader& source)
    {
        // The stretcher's buffers are made for reads of about a block
        for (choc::buffer::FrameCount done = 0; done < fadeLength;)
        {
            const auto num = std::min (fadeLength - done, choc::buffer::FrameCount (256));
            auto part = tail.getFrameRange ({ done, done + num });

            if (! source.readSamples (part))
                part.clear();

            done += num;
        }

        fadePosition = 0;
    }

    void fadeIn (choc::buffer::ChannelArrayView<float> dest)
    {
        const auto num = std::min (dest.getNumFrames(), fadeLength - fadePosition);

        for (choc::buffer::ChannelCount c = 0; c < std::min (dest.getNumChannels(), tail.getNumChannels()); ++c)
        {
            for (choc::buffer::FrameCount i = 0; i < num; ++i)
            {
                const float alpha = seamCurve ((float) (fadePosition + i + 1) / (float) (fadeLength + 1));
                auto& sample = dest.getSample (c, i);
                sample = alpha * sample + (1.0f - alpha) * tail.getSample (c, fadePosition + i);
            }
        }

        fadePosition += num;
    }
};
