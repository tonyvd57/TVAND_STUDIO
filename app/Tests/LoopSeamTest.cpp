/*
    Plays loops through the engine and listens to the moment they start again.

    A click is a jump in the sound: a burst of high frequencies that isn't in
    the music. Steady notes that don't fit a whole number of waves in the loop
    are the worst case, because the end and the start of the loop never match
    by themselves, and any click stands out against them.

    Run with TVANDChainTest --seams [recording.wav ...]. Recordings are chopped
    and measured too, but only reported, since music has sharp sounds of its own.
*/

#include <JuceHeader.h>
#include "engine/BeatDetector.h"
#include "engine/ClipLoader.h"
#include "engine/Launch.h"
#include "engine/SongChopper.h"
#include <algorithm>
#include <cstdio>

namespace te = tracktion;

namespace
{
    constexpr double sampleRate = 44100.0;
    constexpr int blockSize = 441;
    int failures = 0;

    void check (const juce::String& what, bool ok)
    {
        std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
        std::fflush (stdout);
        failures += ok ? 0 : 1;
    }

    juce::File writeNotes (const juce::File& file, double seconds, std::initializer_list<double> frequencies)
    {
        juce::AudioBuffer<float> audio (1, (int) (seconds * sampleRate));
        audio.clear();

        for (double f : frequencies)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.addSample (0, i, (float) (0.6 / (double) frequencies.size() * std::sin (0.7 * f + i * f * juce::MathConstants<double>::twoPi / sampleRate)));

        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                                          .withNumChannels (1).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        return file;
    }

    struct Take
    {
        std::vector<float> audio;
        std::vector<size_t> seams;      ///< Where the loop started again
        size_t start = 0, pass = 0;     ///< Where the first pass started, and how long one is
    };

    Take playLoop (te::Edit& edit, te::HostedAudioDeviceInterface& audio, te::WaveAudioClip& clip, int passes)
    {
        const double framesPerBeat = sampleRate * 60.0 / edit.tempoSequence.getTempo (0)->getBpm();
        Take take;
        take.pass = (size_t) std::llround (clip.getLoopRangeBeats().getLength().inBeats() * framesPerBeat);

        std::atomic<bool> running { true }, done { false };
        auto handle = clip.getLaunchHandle();

        std::thread pump ([&]
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            juce::MidiBuffer midi;

            while (running)
            {
                buffer.clear();
                audio.processBlock (buffer, midi);
                take.audio.insert (take.audio.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);

                if (take.start == 0)
                {
                    if (auto played = handle->getPlayedMonotonicRange())
                        take.start = take.audio.size() - (size_t) std::llround (played->v.getLength().inBeats() * framesPerBeat);
                }
                else if (take.audio.size() > take.start + take.pass * (size_t) passes + (size_t) sampleRate / 10)
                {
                    done = true;
                }

                std::this_thread::sleep_for (std::chrono::microseconds (900));  // about ten times real time
            }
        });

        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        launch::launchClip (clip);

        while (! done)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);

        running = false;
        pump.join();
        edit.getTransport().stop (false, false);

        for (int i = 1; i <= passes; ++i)
            take.seams.push_back (take.start + (size_t) i * take.pass);

        return take;
    }

    constexpr int window = (int) (0.03 * sampleRate);

    /** How sharp the sharpest edge is around a moment: the notes themselves all but vanish. */
    float sharpness (const std::vector<float>& v, size_t centre)
    {
        float peak = 0.0f;

        for (size_t i = centre - window / 2; i < centre + window / 2; ++i)
            peak = juce::jmax (peak, std::abs (v[i] - 3.0f * v[i - 1] + 3.0f * v[i - 2] - v[i - 3]));

        return peak;
    }

    struct Seam
    {
        float worst = 0.0f;         ///< Sharpest edge where the loop starts again...
        float typical = 0.0f;       ///< ...and in the middle of the loop: the median
        float sharpest = 0.0f;      ///< ...and the maximum
        double dip = 0.0;           ///< Quietest 10 ms around a seam compared with the whole loop
    };

    Seam measure (const Take& take)
    {
        Seam seam;
        std::vector<float> inside;

        for (size_t i = take.start + (size_t) window * 3; i + (size_t) window * 3 < take.start + take.pass; i += (size_t) window)
            inside.push_back (sharpness (take.audio, i));

        std::sort (inside.begin(), inside.end());
        seam.typical = inside[inside.size() / 2];
        seam.sharpest = inside.back();

        auto rms = [&] (size_t from, size_t to)
        {
            double sum = 0.0;

            for (size_t i = from; i < to; ++i)
                sum += (double) take.audio[i] * take.audio[i];

            return std::sqrt (sum / (double) (to - from));
        };

        const double whole = rms (take.start + (size_t) window, take.start + take.pass);
        const size_t ten = (size_t) (0.01 * sampleRate);
        seam.dip = 10.0;

        for (auto at : take.seams)
        {
            seam.worst = juce::jmax (seam.worst, sharpness (take.audio, at));

            for (size_t from = at - 2 * ten; from <= at + 2 * ten; from += ten / 4)
                seam.dip = juce::jmin (seam.dip, rms (from, from + ten) / whole);
        }

        return seam;
    }
}

int checkLoopSeams (te::Engine& engine, te::HostedAudioDeviceInterface& audio, const juce::StringArray& recordings)
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("seamtest", {});
    folder.createDirectory();

    auto newSong = [&] (double bpm)
    {
        auto edit = te::createEmptyEdit (engine, folder.getChildFile ("seams.tvand"));
        edit->ensureNumberOfAudioTracks (1);
        edit->getSceneList().ensureNumberOfScenes (4);
        edit->tempoSequence.getTempo (0)->setBpm (bpm);
        edit->getLaunchQuantisation().type = te::LaunchQType::bar;
        edit->getTransport().ensureContextAllocated();
        return edit;
    };

    auto slotsOf = [] (te::Edit& edit) { return te::getAudioTracks (edit)[0]->getClipSlotList().getClipSlots(); };

    auto expectClean = [&] (const juce::String& what, const Take& take)
    {
        const auto seam = measure (take);
        std::printf ("  %s: edge at the seam %.5f, inside the loop %.5f; quietest moment %.2f\n",
                     what.toRawUTF8(), seam.worst, seam.sharpest, seam.dip);
        // 50 dB below the notes, which peak at 0.6. A click comes out at 0.1 to 1.
        check ("no click: " + what, seam.worst < 0.002f);
        check ("no gap: " + what, seam.dip > 0.5);
    };

    // Sections out of the middle of a song, at its own tempo and stretched
    const auto song = writeNotes (folder.getChildFile ("song.wav"), 14.3, { 110.3, 277.9, 331.1 });

    for (double songBpm : { 100.0, 113.0 })
    {
        auto edit = newSong (songBpm);
        chopper::Plan plan;
        plan.file = song;
        plan.barsPerSlice = 1;
        chopper::preparePlan (engine, plan);
        plan.useFixedGrid (100.0, 0.317);
        chopper::chopAlongTrack (*edit, plan, 0);

        for (int i = 0; i < 2; ++i)
            expectClean ("section " + juce::String (i + 1) + " of a 100 bpm song at " + juce::String (songBpm, 0) + " bpm",
                         playLoop (*edit, audio, *dynamic_cast<te::WaveAudioClip*> (slotsOf (*edit)[i]->getClip()), 4));
    }

    // A whole file in a cell: there is nothing after its end to blend with
    for (double seconds : { 4.0, 4.4 })
    {
        auto edit = newSong (120.0);
        auto clip = cliploader::loadFileIntoSlot (*slotsOf (*edit)[0], writeNotes (folder.getChildFile ("loop" + juce::String (seconds, 1) + ".wav"), seconds, { 110.3, 277.9, 331.1 }));
        expectClean ("a whole file of " + juce::String (seconds, 1) + " s at 120 bpm", playLoop (*edit, audio, *clip, 4));
    }

    // A recording that is cut off in the middle of its last section, which is filled up with silence
    {
        auto edit = newSong (100.0);
        chopper::Plan plan;
        plan.file = song;
        plan.barsPerSlice = 2;
        chopper::preparePlan (engine, plan);
        plan.useFixedGrid (100.0, 0.317);
        const int n = chopper::chopAlongTrack (*edit, plan, 0);
        const auto take = playLoop (*edit, audio, *dynamic_cast<te::WaveAudioClip*> (slotsOf (*edit)[n - 1]->getClip()), 3);
        const size_t cut = take.start + (size_t) ((14.3 - 0.317 - (n - 1) * 4.8) * sampleRate);
        std::printf ("  a recording cut off at its end: edge %.5f, then %.5f\n", sharpness (take.audio, cut), std::abs (take.audio[cut + 4410]));
        check ("no click where a recording is cut off", sharpness (take.audio, cut) < 0.01f && std::abs (take.audio[cut + 4410]) < 1.0e-4f);
    }

    for (auto& path : recordings)
    {
        auto edit = newSong (113.0);
        chopper::Plan plan;
        plan.file = juce::File::getCurrentWorkingDirectory().getChildFile (path);
        plan.barsPerSlice = 1;
        chopper::preparePlan (engine, plan);
        const auto analysis = beats::analyseFile (plan.file);
        plan.useDetectedBeats (analysis.beatTimes, analysis.bpm, analysis.downbeat);
        const int n = juce::jmin (8, chopper::chopAlongTrack (*edit, plan, 0));

        for (int i = 0; i < n; ++i)
        {
            const auto seam = measure (playLoop (*edit, audio, *dynamic_cast<te::WaveAudioClip*> (slotsOf (*edit)[i]->getClip()), 3));
            std::printf ("  %s section %d: edge at the seam %.4f, median %.4f, sharpest inside %.4f\n", plan.file.getFileName().toRawUTF8(),
                         i + 1, seam.worst, seam.typical, seam.sharpest);
        }
    }

    folder.deleteRecursively();
    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
