/*
    Checks the beat detector on a generated drum pattern, and on any audio
    files given on the command line (prints what it finds).

    Build with -DTVAND_BUILD_TESTS=ON and run TVANDBeatTest.
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include "engine/BeatDetector.h"
#include <cstdio>
#include <cmath>
#include <vector>

namespace
{
    // A kick on beat 1, snare on 2 and 4, hats on every eighth, bass note on
    // the downbeat, with a silent lead-in. Nothing fancy, but it has the
    // shape of a real rhythm track.
    std::vector<float> makePattern (double sampleRate, double bpm, int bars, double leadInSeconds)
    {
        const double beat = 60.0 / bpm;
        const int total = (int) ((leadInSeconds + bars * 4 * beat + 1.0) * sampleRate);
        std::vector<float> out ((size_t) total, 0.0f);
        juce::Random random (1);

        auto addHit = [&] (double at, double freq, double decay, float gain, bool noise)
        {
            const int start = (int) (at * sampleRate);
            const int len = (int) (decay * 4 * sampleRate);

            for (int i = 0; i < len && start + i < total; ++i)
            {
                const double t = i / sampleRate;
                const float env = (float) std::exp (-t / decay);
                const float s = noise ? random.nextFloat() * 2.0f - 1.0f
                                      : (float) std::sin (2.0 * juce::MathConstants<double>::pi * freq * t * (noise ? 1.0 : (1.0 + 2.0 * std::exp (-t * 40.0))));
                out[(size_t) (start + i)] += gain * env * s;
            }
        };

        for (int bar = 0; bar < bars; ++bar)
        {
            const double barStart = leadInSeconds + bar * 4 * beat;
            addHit (barStart, 55.0, 0.25, 0.9f, false);                 // kick + bass on the downbeat
            addHit (barStart, 110.0, 0.6, 0.4f, false);
            addHit (barStart + 2 * beat, 60.0, 0.12, 0.6f, false);      // kick on 3

            for (int b : { 1, 3 })
                addHit (barStart + b * beat, 0.0, 0.08, 0.5f, true);    // snare

            for (int e = 0; e < 8; ++e)
                addHit (barStart + e * beat / 2, 0.0, 0.015, 0.2f, true);   // hats
        }

        return out;
    }

    bool check (const char* what, bool ok)
    {
        std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what);
        return ok;
    }
}

int main (int argc, char** argv)
{
    int failures = 0;

    for (double bpm : { 92.0, 120.0, 138.0 })
    {
        const double sampleRate = 44100.0, leadIn = 1.3;
        auto audio = makePattern (sampleRate, bpm, 16, leadIn);
        auto result = beats::analyse (audio.data(), (int) audio.size(), sampleRate, 4);

        std::printf ("Pattern at %.0f bpm: found %.2f bpm, %d beats, downbeat index %d, first bar at %.3f s\n",
                     bpm, result.bpm, (int) result.beatTimes.size(), result.downbeat,
                     result.ok() ? result.beatTimes[(size_t) result.downbeat] : -1.0);

        failures += ! check ("tempo within 2%", result.ok() && std::abs (result.bpm - bpm) / bpm < 0.02);
        failures += ! check ("first bar line within 40 ms of the first downbeat",
                             result.ok() && std::abs (result.beatTimes[(size_t) result.downbeat] - leadIn) < 0.04);

        // Every bar line should be close to a real downbeat
        double worst = 0.0;
        if (result.ok())
            for (size_t i = (size_t) result.downbeat; i < result.beatTimes.size(); i += 4)
            {
                const double nearest = leadIn + std::round ((result.beatTimes[i] - leadIn) / (240.0 / bpm)) * (240.0 / bpm);
                worst = std::max (worst, std::abs (result.beatTimes[i] - nearest));
            }
        std::printf ("  worst bar line error %.1f ms\n", worst * 1000.0);
        failures += ! check ("all bar lines within 40 ms", result.ok() && worst < 0.04);
    }

    // Files on the command line are analysed and their beats printed, one per
    // line as "seconds position-in-bar", the same layout as .beats annotation
    // files, so a script can score them against a reference.
    for (int i = 1; i < argc; ++i)
    {
        auto result = beats::analyseFile (juce::File::getCurrentWorkingDirectory().getChildFile (argv[i]));
        std::printf ("%s: %.2f bpm, %d beats, first bar at %.3f s\n", argv[i], result.bpm, (int) result.beatTimes.size(),
                     result.ok() ? result.beatTimes[(size_t) result.downbeat] : -1.0);

        for (int b = 0; b < (int) result.beatTimes.size(); ++b)
            std::printf ("BEAT %.4f %d\n", result.beatTimes[(size_t) b],
                         ((b - result.downbeat) % result.beatsPerBar + result.beatsPerBar) % result.beatsPerBar + 1);
    }

    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
