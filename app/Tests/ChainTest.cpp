/*
    Plays a chopped song through the engine without an audio device and
    checks that the sections along a row hand over to each other exactly on
    the beat, and that the last one stops.

    Build with -DTVAND_BUILD_TESTS=ON and run TVANDChainTest <song.wav>.
    The song should have a clear hit on every downbeat (the drum pattern
    the beat detector test generates is ideal).
*/

#include <JuceHeader.h>
#include "engine/SongChopper.h"
#include "engine/SliceChain.h"
#include "engine/Launch.h"
#include "engine/BeatDetector.h"
#include <cstdio>

namespace te = tracktion;

namespace
{
    struct TestEngineBehaviour : public te::EngineBehaviour
    {
        bool autoInitialiseDeviceManager() override      { return false; }
        bool addSystemAudioIODeviceTypes() override      { return false; }
    };

    bool check (const char* what, bool ok)
    {
        std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what);
        return ok;
    }

    /** Energy of the output in a window, to spot the drum hit on a downbeat. */
    double energy (const std::vector<float>& out, double from, double to, double sampleRate)
    {
        double sum = 0.0;
        const int a = juce::jmax (0, (int) (from * sampleRate)), b = juce::jmin ((int) out.size(), (int) (to * sampleRate));

        for (int i = a; i < b; ++i)
            sum += (double) out[(size_t) i] * out[(size_t) i];

        return b > a ? sum / (b - a) : 0.0;
    }
}

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf ("usage: TVANDChainTest <song.wav>\n");
        return 2;
    }

    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::MessageManager::getInstance()->setCurrentThreadAsMessageThread();

    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);
    const double sampleRate = 44100.0;
    const int blockSize = 512;
    const double songBpm = 120.0;
    int failures = 0;

    te::Engine engine ("TVAND Chain Test", nullptr, std::make_unique<TestEngineBehaviour>());
    auto& audio = engine.getDeviceManager().getHostedAudioDeviceInterface();
    te::HostedAudioDeviceInterface::Parameters params;
    params.sampleRate = sampleRate;
    params.blockSize = blockSize;
    params.inputChannels = 0;
    audio.initialise (params);
    audio.prepareToPlay (sampleRate, blockSize);

    auto editFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("chaintest.tvand");
    auto edit = te::createEmptyEdit (engine, editFile);
    edit->ensureNumberOfAudioTracks (2);
    edit->getSceneList().ensureNumberOfScenes (4);
    edit->tempoSequence.getTempo (0)->setBpm (songBpm);
    edit->getLaunchQuantisation().type = te::LaunchQType::bar;
    edit->getTransport().ensureContextAllocated();

    // The plan: detected beats, 4-bar sections
    chopper::Plan plan;
    plan.file = file;
    plan.barsPerSlice = 4;

    if (! chopper::preparePlan (engine, plan))
    {
        std::printf ("Couldn't read %s\n", argv[1]);
        return 2;
    }

    const auto analysis = beats::analyseFile (file);
    failures += ! check ("beats detected", analysis.ok());

    if (analysis.ok())
        plan.useDetectedBeats (analysis.beatTimes, analysis.bpm, analysis.downbeat);
    else
        plan.useFixedGrid (100.0, 0.0);

    const int numSections = chopper::chopAlongTrack (*edit, plan, 0);
    std::printf ("%d sections of %d bars at %.1f bpm\n", numSections, plan.barsPerSlice, plan.sourceBpm);
    failures += ! check ("at least three sections", numSections >= 3);

    auto track = te::getAudioTracks (*edit)[0];
    auto slots = track->getClipSlotList().getClipSlots();
    auto first = slots[0]->getClip();
    failures += ! check ("first section is chained to the second",
                         first != nullptr && chain::playsOnce (*first) && chain::getNextClip (*first) == slots[1]->getClip());
    failures += ! check ("last section ends the chain",
                         slots[numSections - 1]->getClip() != nullptr && ! chain::getNext (*slots[numSections - 1]->getClip()).isValid());

    // Pump audio from a second thread a few times faster than real time
    std::vector<float> output;
    std::atomic<bool> running { true };
    const double speed = 4.0;

    std::thread pump ([&]
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        while (running)
        {
            buffer.clear();
            audio.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                output.push_back (0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i)));

            std::this_thread::sleep_for (std::chrono::microseconds ((long) (blockSize / sampleRate * 1e6 / speed)));
        }
    });

    juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

    SliceSequencer sequencer (*edit);
    launch::launchClip (*first);

    const double sectionSeconds = plan.barsPerSlice * 4 * 60.0 / songBpm;   // 8 s at 120 bpm
    const double songSeconds = (numSections + 1.5) * sectionSeconds;

    // Record which clip plays as time goes by, from the message thread like the app does
    std::vector<std::pair<double, int>> playingLog;   // (seconds of output, clip index or -1)

    while ((double) output.size() / sampleRate < songSeconds)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
        sequencer.checkNow();

        int playingIndex = -1;

        for (int i = 0; i < numSections; ++i)
            if (auto c = slots[i]->getClip())
                if (auto lh = c->getLaunchHandle())
                    if (launch::isPlaying (*lh))
                        playingIndex = i;

        playingLog.emplace_back ((double) output.size() / sampleRate, playingIndex);
    }

    running = false;
    pump.join();

    // Where did section 1 start? The first block with sound.
    double start = -1.0;

    for (size_t i = 0; i < output.size(); ++i)
        if (std::abs (output[i]) > 0.01f)
        {
            start = (double) i / sampleRate;
            break;
        }

    std::printf ("Output: %.1f s, first sound at %.3f s\n", output.size() / sampleRate, start);
    failures += ! check ("section 1 produced sound", start >= 0.0);

    // Each hand-over should bring the next section's downbeat hit right on time
    for (int s = 1; s < numSections && start >= 0.0; ++s)
    {
        const double at = start + s * sectionSeconds;
        const double before = energy (output, at - 0.06, at - 0.01, sampleRate);
        const double after = energy (output, at, at + 0.05, sampleRate);
        std::printf ("Section %d at %.3f s: energy before %.5f, after %.5f\n", s + 1, at, before, after);
        failures += ! check ("downbeat hit lands on the hand-over", after > 10.0 * before && after > 1e-4);
    }

    // Which clip was playing when
    auto playingAt = [&] (double seconds)
    {
        int result = -1;

        for (auto& [t, idx] : playingLog)
            if (t <= seconds)
                result = idx;

        return result;
    };

    for (int s = 0; s < numSections && start >= 0.0; ++s)
    {
        const double mid = start + (s + 0.5) * sectionSeconds;
        std::printf ("At %.1f s clip %d is playing (expected %d)\n", mid, playingAt (mid), s);
        failures += ! check ("the right section is playing", playingAt (mid) == s);
    }

    if (start >= 0.0)
    {
        const double after = start + numSections * sectionSeconds + 1.0;
        failures += ! check ("nothing plays after the last section", playingAt (after) == -1);
        failures += ! check ("output is silent after the last section",
                             energy (output, after, after + 1.0, sampleRate) < 1e-6);
    }

    edit->getTransport().stop (false, false);
    edit = nullptr;
    editFile.deleteFile();

    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
