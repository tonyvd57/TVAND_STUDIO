#include "CellMerge.h"
#include "ClipLoader.h"
#include "Launch.h"
#include "SliceChain.h"
#include "SongChopper.h"
#include "StemExtractor.h"

namespace merge
{

const juce::Identifier spanId ("tvandSpan");
static const juce::Identifier partsId ("tvandMergedCells");

namespace
{
    /** One of the cells that went into a merged clip. */
    struct Part
    {
        juce::String name;
        double startSeconds = 0.0, endSeconds = 0.0, beats = 0.0;
    };

    using Parts = std::vector<Part>;

    double beatsOf (const Parts& parts)
    {
        double beats = 0.0;

        for (auto& p : parts)
            beats += p.beats;

        return beats;
    }

    int barsOf (const Parts& parts)     { return juce::jmax (1, juce::roundToInt (beatsOf (parts) / 4.0)); }

    /** The part of the recording that the clip plays now. */
    Part getWhole (te::WaveAudioClip& clip)
    {
        const double secondsPerBeat = 60.0 / juce::jmax (1.0, cliploader::getSourceBpm (clip));
        const auto range = clip.getLoopRangeBeats();

        return { clip.getName(), range.getStart().inBeats() * secondsPerBeat,
                 range.getEnd().inBeats() * secondsPerBeat, range.getLength().inBeats() };
    }

    /** The cells in a clip. A clip that was never merged is its own only part. */
    Parts getParts (te::WaveAudioClip& clip)
    {
        Parts parts;
        const auto saved = juce::JSON::parse (clip.state[partsId].toString());

        if (auto list = saved.getArray())
            for (auto& p : *list)
                parts.push_back ({ p["name"].toString(), p["start"], p["end"], p["beats"] });

        if (parts.empty())
            parts.push_back (getWhole (clip));

        return parts;
    }

    juce::String toJson (const Parts& parts)
    {
        juce::Array<juce::var> list;

        for (auto& p : parts)
        {
            auto o = std::make_unique<juce::DynamicObject>();
            o->setProperty ("name", p.name);
            o->setProperty ("start", p.startSeconds);
            o->setProperty ("end", p.endSeconds);
            o->setProperty ("beats", p.beats);
            list.add (juce::var (o.release()));
        }

        return juce::JSON::toString (list, true, 15);
    }

    /** "Song 3" and "Song 5" make "Song 3-5". */
    juce::String nameFor (const Parts& parts)
    {
        const auto first = parts.front().name, last = parts.back().name;
        const auto number = last.fromLastOccurrenceOf (" ", false, false);

        if (parts.size() > 1 && number.isNotEmpty() && number.containsOnly ("0123456789")
            && first.upToLastOccurrenceOf (" ", true, false) == last.upToLastOccurrenceOf (" ", true, false))
            return first + "-" + number;

        return first;
    }

    te::ClipSlot* getSlotAt (te::ClipSlot& slot, int columnsToTheRight)
    {
        if (auto track = dynamic_cast<te::AudioTrack*> (&slot.track))
            return track->getClipSlotList().getClipSlots()[slot.getIndex() + columnsToTheRight];

        return nullptr;
    }

    te::WaveAudioClip* getNeighbour (te::WaveAudioClip& clip)
    {
        auto slot = clip.getClipSlot();
        auto next = slot != nullptr ? getSlotAt (*slot, getSpan (clip)) : nullptr;
        return next != nullptr ? dynamic_cast<te::WaveAudioClip*> (next->getClip()) : nullptr;
    }

    /** Stems belong to one cell, and their files hold only that cell's audio. */
    bool hasStems (te::Clip& clip)      { return ! stems::getStemsOf (clip).empty(); }

    /** Whether b carries on in the recording where a stops. */
    bool followsOn (te::WaveAudioClip& a, te::WaveAudioClip& b)
    {
        return a.getSourceFileReference().getFile() == b.getSourceFileReference().getFile()
            && std::abs (getWhole (a).endSeconds - getWhole (b).startSeconds) < 0.005;
    }

    /** True if the slots that the clip's cells came from are free to take them back. */
    bool canSplit (te::WaveAudioClip& clip, const Parts& parts)
    {
        return parts.size() > 1 && getSpan (clip) == (int) parts.size() && ! hasStems (clip);
    }

    /** Makes the clip play exactly these parts. */
    void setParts (te::WaveAudioClip& clip, const Parts& parts)
    {
        auto um = &clip.edit.getUndoManager();
        const double start = parts.front().startSeconds, end = parts.back().endSeconds;
        const double beats = beatsOf (parts);
        const double bpm = beats * 60.0 / (end - start);
        const te::AudioFile audioFile (clip.edit.engine, clip.getSourceFileReference().getFile());
        const auto info = audioFile.getInfo();

        clip.setName (nameFor (parts));
        clip.getLoopInfo().setBpm (bpm, info);
        clip.getLoopInfo().setNumBeats (info.getLengthInSeconds() * bpm / 60.0);

        const auto length = te::BeatDuration::fromBeats (beats);
        clip.setPosition (te::createClipPosition (clip.edit.tempoSequence, te::BeatRange { te::BeatPosition(), length }));
        clip.setLoopRangeBeats ({ te::BeatPosition::fromBeats (start * bpm / 60.0), length });

        if (parts.size() > 1)
        {
            clip.state.setProperty (partsId, toJson (parts), um);
            clip.state.setProperty (spanId, (int) parts.size(), um);
        }
        else
        {
            clip.state.removeProperty (partsId, um);
            clip.state.removeProperty (spanId, um);
        }
    }

    void grow (te::WaveAudioClip& clip, int span)
    {
        bool takeOver = false;

        while (getSpan (clip) < span)
        {
            te::WaveAudioClip::Ptr next = getNeighbour (clip);

            if (next == nullptr)
                break;

            if (auto lh = next->getLaunchHandle())
                takeOver = takeOver || launch::isPlaying (*lh) || launch::isPlayQueued (*lh);

            auto parts = getParts (clip);

            for (auto& p : getParts (*next))
                parts.push_back (p);

            chain::setNext (clip, chain::getNext (*next));
            next->removeFromParent();
            setParts (clip, parts);
        }

        if (takeOver)
            launch::launchClip (clip);
    }

    void shrink (te::WaveAudioClip& clip, int span)
    {
        auto parts = getParts (clip);
        auto slot = clip.getClipSlot();
        const auto chainedTo = chain::getNext (clip);
        const bool isChained = chain::playsOnce (clip);
        auto track = dynamic_cast<te::AudioTrack*> (&slot->track);
        const int trackIndex = te::getAudioTracks (clip.edit).indexOf (track);
        const int numParts = (int) parts.size();

        chopper::Plan plan;
        plan.file = clip.getSourceFileReference().getFile();

        if (! chopper::preparePlan (clip.edit.engine, plan))
            return;

        const Parts kept (parts.begin(), parts.begin() + span);
        setParts (clip, kept);

        if (isChained)
            chain::setNext (clip, { trackIndex, slot->getIndex() + span });

        for (int i = span; i < numParts; ++i)
        {
            auto& p = parts[(size_t) i];
            auto target = getSlotAt (*slot, i);

            if (auto c = chopper::insertSection (*target, plan, { p.startSeconds, p.endSeconds, p.beats }, i))
            {
                c->setName (p.name);
                c->setMuted (clip.isMuted());
                chain::setPlaysOnce (*c, isChained);

                if (i + 1 < numParts)
                {
                    if (isChained)
                        chain::setNext (*c, { trackIndex, target->getIndex() + 1 });
                }
                else
                {
                    chain::setNext (*c, chainedTo);
                }
            }
        }
    }
}

int getSpan (te::Clip& clip)
{
    const int wanted = clip.state.getProperty (spanId, 1);
    auto slot = clip.getClipSlot();
    int span = 1;

    while (slot != nullptr && span < wanted)
    {
        auto covered = getSlotAt (*slot, span);

        if (covered == nullptr || covered->getClip() != nullptr)
            break;

        ++span;
    }

    return span;
}

te::Clip* getClipCovering (te::ClipSlot& slot)
{
    // The nearest clip at or to the left of the slot is the only one that can reach it
    for (int distance = 0; distance <= slot.getIndex(); ++distance)
        if (auto other = getSlotAt (slot, -distance))
            if (auto clip = other->getClip())
                return getSpan (*clip) > distance ? clip : nullptr;

    return nullptr;
}

std::vector<Size> getPossibleSizes (te::WaveAudioClip& clip)
{
    std::vector<Size> sizes;
    const auto parts = getParts (clip);
    const int span = getSpan (clip);

    if (canSplit (clip, parts))
        for (int i = 1; i < span; ++i)
            sizes.push_back ({ i, barsOf ({ parts.begin(), parts.begin() + i }) });

    int bars = cliploader::getLoopBars (clip), reach = span;
    sizes.push_back ({ span, bars });

    if (auto slot = clip.getClipSlot(); slot != nullptr && ! hasStems (clip))
    {
        for (auto last = &clip;;)
        {
            auto next = getNeighbour (*last);

            if (next == nullptr || hasStems (*next) || ! followsOn (*last, *next)
                || bars + cliploader::getLoopBars (*next) > maxBars)
                break;

            bars += cliploader::getLoopBars (*next);
            reach += getSpan (*next);
            sizes.push_back ({ reach, bars });
            last = next;
        }
    }

    return sizes;
}

bool setSpan (te::WaveAudioClip& clip, int span)
{
    const int current = getSpan (clip);
    const auto sizes = getPossibleSizes (clip);

    if (span == current || std::none_of (sizes.begin(), sizes.end(), [span] (auto& s) { return s.span == span; }))
        return false;

    clip.edit.getUndoManager().beginNewTransaction (span > current ? "Merge cells" : "Split cell");

    if (span > current)
        grow (clip, span);
    else
        shrink (clip, span);

    return getSpan (clip) == span;
}

te::WaveAudioClip* getMergeablePrevious (te::WaveAudioClip& clip)
{
    auto slot = clip.getClipSlot();
    auto before = slot != nullptr && slot->getIndex() > 0 ? getSlotAt (*slot, -1) : nullptr;
    auto previous = before != nullptr ? dynamic_cast<te::WaveAudioClip*> (getClipCovering (*before)) : nullptr;

    if (previous == nullptr)
        return nullptr;

    const int span = getSpan (*previous) + getSpan (clip);

    for (auto& size : getPossibleSizes (*previous))
        if (size.span == span)
            return previous;

    return nullptr;
}

juce::String getReasonNotToGrow (te::WaveAudioClip& clip)
{
    auto next = getNeighbour (clip);

    if (next == nullptr)
        return "no cell next to it";

    if (cliploader::getLoopBars (clip) + cliploader::getLoopBars (*next) > maxBars)
        return "longer than " + juce::String (maxBars) + " bars";

    if (hasStems (clip) || hasStems (*next))
        return "merge before extracting stems";

    if (! followsOn (clip, *next))
        return "the next cell isn't the next part of the song";

    return {};
}

void copySpan (te::Clip& from, te::Clip& to)
{
    if (const int span = getSpan (from); span > 1)
        to.state.setProperty (spanId, span, &to.edit.getUndoManager());
}

std::vector<double> getPartEnds (te::WaveAudioClip& clip)
{
    const auto parts = getParts (clip);
    const double total = beatsOf (parts);
    std::vector<double> ends;
    double beats = 0.0;

    // The loop length may have been changed by hand since
    if (std::abs (total - clip.getLoopRangeBeats().getLength().inBeats()) > 0.01)
        return ends;

    for (auto& p : parts)
        ends.push_back ((beats += p.beats) / total);

    return ends;
}

} // namespace merge
