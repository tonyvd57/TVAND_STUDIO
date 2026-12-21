#include "BeatDetector.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace beats
{

namespace
{
    constexpr int fftOrder = 10;
    constexpr int fftSize = 1 << fftOrder;       // 1024 samples per frame
    constexpr int hopSize = 256;                 // ~86 frames a second at 22 kHz
    // A tempo is ambiguous by a factor of two (is it 69 or 138?), so the search
    // is kept to one octave where most songs sit, with a soft preference for
    // the middle of it. A faster song comes out at half tempo, which still
    // cuts on its bar lines, just two of its bars per "bar".
    constexpr double minBpm = 70.0, maxBpm = 150.0;
    constexpr double preferredBpm = 105.0;       // centre of the tempo prior
    constexpr double priorWidth = 1.0;           // its width in octaves
    constexpr double tightness = 100.0;          // how hard the tracker holds the tempo
    constexpr int numBands = 40;
    // The "low" curve covers only the kick and bass register. 150 Hz keeps the
    // low strings of a strummed guitar out of it, which matters for the bar
    // line: on a boom-chick rhythm the bass note marks the beat and the strum
    // the off-beat. Measured on an annotated country clip and a rendered
    // drums/bass/guitar/piano mix (see app/Tests).
    constexpr double lowBandTopHz = 150.0;
    constexpr float lowWeight = 1.0f;            // how much extra the low bands count when tracking

    bool aborted (const std::function<bool()>& shouldAbort)
    {
        return shouldAbort && shouldAbort();
    }

    /** Onset strength per frame, overall and for the low bands. */
    struct OnsetCurves
    {
        std::vector<float> all, low;
        std::vector<float> level;       ///< Frame level in dB, to tell silence from music
        double frameRate = 0.0;
    };

    OnsetCurves computeOnsets (const float* mono, int numSamples, double sampleRate,
                               const std::function<bool()>& shouldAbort)
    {
        OnsetCurves out;
        out.frameRate = sampleRate / hopSize;

        if (numSamples < fftSize)
            return out;

        // Log-spaced band edges from 40 Hz up to 8 kHz (or what the rate allows)
        const double top = std::min (8000.0, sampleRate * 0.45);
        std::vector<int> bandOfBin ((size_t) fftSize / 2 + 1, -1);
        int numLowBands = 0;

        {
            std::vector<double> edges;

            for (int b = 0; b <= numBands; ++b)
                edges.push_back (40.0 * std::pow (top / 40.0, (double) b / numBands));

            for (int b = 0; b < numBands; ++b)
                if (edges[(size_t) b] < lowBandTopHz)
                    numLowBands = b + 1;

            for (size_t bin = 1; bin < bandOfBin.size(); ++bin)
            {
                const double hz = (double) bin * sampleRate / fftSize;

                for (int b = 0; b < numBands; ++b)
                    if (hz >= edges[(size_t) b] && hz < edges[(size_t) b + 1])
                    {
                        bandOfBin[bin] = b;
                        break;
                    }
            }
        }

        juce::dsp::FFT fft (fftOrder);
        juce::dsp::WindowingFunction<float> window (fftSize, juce::dsp::WindowingFunction<float>::hann);
        std::vector<float> frame ((size_t) fftSize * 2);
        std::vector<float> bandEnergy ((size_t) numBands), previous ((size_t) numBands, 0.0f);

        const int numFrames = (numSamples - fftSize) / hopSize + 1;
        out.all.reserve ((size_t) numFrames);
        out.low.reserve ((size_t) numFrames);
        out.level.reserve ((size_t) numFrames);

        for (int f = 0; f < numFrames; ++f)
        {
            if ((f & 255) == 0 && aborted (shouldAbort))
                return {};

            std::fill (frame.begin(), frame.end(), 0.0f);
            std::copy (mono + (size_t) f * hopSize, mono + (size_t) f * hopSize + fftSize, frame.begin());
            window.multiplyWithWindowingTable (frame.data(), fftSize);
            fft.performFrequencyOnlyForwardTransform (frame.data(), true);

            std::fill (bandEnergy.begin(), bandEnergy.end(), 0.0f);

            for (size_t bin = 1; bin < bandOfBin.size(); ++bin)
                if (bandOfBin[bin] >= 0)
                    bandEnergy[(size_t) bandOfBin[bin]] += frame[bin] * frame[bin];

            float flux = 0.0f, lowFlux = 0.0f, power = 0.0f;

            for (int b = 0; b < numBands; ++b)
            {
                power += bandEnergy[(size_t) b];

                // Log compression makes quiet and loud passages count alike
                const float e = std::log1p (1000.0f * bandEnergy[(size_t) b]);
                const float rise = std::max (0.0f, e - previous[(size_t) b]);
                flux += rise;

                if (b < numLowBands)
                    lowFlux += rise;

                previous[(size_t) b] = e;
            }

            out.all.push_back (flux);
            out.low.push_back (lowFlux);
            out.level.push_back (10.0f * std::log10 (power + 1e-12f));
        }

        return out;
    }

    /** Beat period in frames from the autocorrelation of the onset curve,
        with a gentle preference for tempos near 120 bpm. */
    double estimatePeriod (const std::vector<float>& onset, double frameRate)
    {
        const int n = (int) onset.size();
        const float mean = std::accumulate (onset.begin(), onset.end(), 0.0f) / (float) std::max (1, n);
        std::vector<float> centred ((size_t) n);

        for (int i = 0; i < n; ++i)
            centred[(size_t) i] = onset[(size_t) i] - mean;

        const int minLag = (int) std::floor (frameRate * 60.0 / maxBpm);
        const int maxLag = (int) std::ceil (frameRate * 60.0 / minBpm);

        double bestScore = -1.0;
        int bestLag = (int) std::round (frameRate * 60.0 / preferredBpm);

        for (int lag = minLag; lag <= maxLag && lag < n; ++lag)
        {
            double sum = 0.0;

            for (int i = lag; i < n; ++i)
                sum += centred[(size_t) i] * centred[(size_t) (i - lag)];

            const double bpm = 60.0 * frameRate / lag;
            const double octaves = std::log2 (bpm / preferredBpm);
            const double prior = std::exp (-0.5 * (octaves / priorWidth) * (octaves / priorWidth));
            const double score = sum * prior / (n - lag);

            if (score > bestScore)
            {
                bestScore = score;
                bestLag = lag;
            }
        }

        return bestLag;
    }

    std::vector<int> trackBeats (const std::vector<float>& onset, const std::vector<float>& level, double period)
    {
        const int n = (int) onset.size();

        // Smooth the onsets a little so a beat slightly off an onset still scores
        std::vector<float> local ((size_t) n, 0.0f);
        {
            const double sigma = std::max (1.0, period / 32.0);
            const int radius = (int) std::ceil (3.0 * sigma);

            for (int i = 0; i < n; ++i)
            {
                float sum = 0.0f;

                for (int k = -radius; k <= radius; ++k)
                {
                    const int j = i + k;

                    if (j >= 0 && j < n)
                        sum += onset[(size_t) j] * (float) std::exp (-0.5 * (k / sigma) * (k / sigma));
                }

                local[(size_t) i] = sum;
            }
        }

        // Dynamic programming: each frame's score is its onset strength plus the
        // best score one beat earlier, with a penalty for straying from the period.
        std::vector<double> cumscore ((size_t) n, 0.0);
        std::vector<int> backlink ((size_t) n, -1);
        const int minStep = std::max (1, (int) std::round (period / 2.0));
        const int maxStep = (int) std::round (period * 2.0);

        for (int i = 0; i < n; ++i)
        {
            double best = 0.0;
            int bestPrev = -1;

            for (int step = minStep; step <= maxStep; ++step)
            {
                const int j = i - step;

                if (j < 0)
                    break;

                const double penalty = std::log ((double) step / period);
                const double score = cumscore[(size_t) j] - tightness * penalty * penalty;

                if (score > best)
                {
                    best = score;
                    bestPrev = j;
                }
            }

            cumscore[(size_t) i] = local[(size_t) i] + best;
            backlink[(size_t) i] = bestPrev;
        }

        // Start the backtrace from the last strong local maximum of the score
        std::vector<double> maxima;

        for (int i = 1; i + 1 < n; ++i)
            if (cumscore[(size_t) i] >= cumscore[(size_t) i - 1] && cumscore[(size_t) i] >= cumscore[(size_t) i + 1])
                maxima.push_back (cumscore[(size_t) i]);

        if (maxima.empty())
            return {};

        std::nth_element (maxima.begin(), maxima.begin() + (long) maxima.size() / 2, maxima.end());
        const double threshold = 0.5 * maxima[maxima.size() / 2];

        int start = -1;

        for (int i = n - 2; i > 0; --i)
            if (cumscore[(size_t) i] >= threshold
                && cumscore[(size_t) i] >= cumscore[(size_t) i - 1] && cumscore[(size_t) i] >= cumscore[(size_t) i + 1])
            {
                start = i;
                break;
            }

        std::vector<int> frames;

        for (int i = start; i >= 0; i = backlink[(size_t) i])
            frames.push_back (i);

        std::reverse (frames.begin(), frames.end());

        // Drop beats in silence at the start and end (count-in gaps, fade
        // tails): a beat is in silence when the frame is far below the
        // recording's peak level, or when nothing starts there.
        const float strongest = *std::max_element (local.begin(), local.end());
        const float quiet = 0.1f * strongest;
        const float loudest = *std::max_element (level.begin(), level.end());
        const float silent = loudest - 35.0f;

        auto inSilence = [&] (int f) { return local[(size_t) f] < quiet || level[(size_t) f] < silent; };

        while (! frames.empty() && inSilence (frames.front()))
            frames.erase (frames.begin());

        while (! frames.empty() && inSilence (frames.back()))
            frames.pop_back();

        return frames;
    }

    int findDownbeat (const std::vector<int>& beatFrames, const OnsetCurves& onsets, int beatsPerBar)
    {
        auto strengthAt = [] (const std::vector<float>& curve, int frame)
        {
            float best = 0.0f;

            for (int k = -2; k <= 2; ++k)
            {
                const int j = frame + k;

                if (j >= 0 && j < (int) curve.size())
                    best = std::max (best, curve[(size_t) j]);
            }

            return best;
        };

        int best = 0;
        double bestScore = -1.0;

        for (int phase = 0; phase < beatsPerBar; ++phase)
        {
            double score = 0.0;

            for (size_t i = (size_t) phase; i < beatFrames.size(); i += (size_t) beatsPerBar)
                score += strengthAt (onsets.low, beatFrames[i]);

            if (score > bestScore)
            {
                bestScore = score;
                best = phase;
            }
        }

        return best;
    }
}

Analysis analyse (const float* mono, int numSamples, double sampleRate, int beatsPerBar,
                  const std::function<bool()>& shouldAbort)
{
    Analysis result;
    result.beatsPerBar = std::max (1, beatsPerBar);

    if (mono == nullptr || numSamples <= 0 || sampleRate <= 0.0)
        return result;

    // Work at about 22 kHz: plenty for beats, and four times faster than 96 kHz
    const int factor = std::max (1, (int) std::round (sampleRate / 22050.0));
    std::vector<float> reduced;
    const float* samples = mono;
    int count = numSamples;

    if (factor > 1)
    {
        reduced.resize ((size_t) numSamples / (size_t) factor);

        for (size_t i = 0; i < reduced.size(); ++i)
        {
            float sum = 0.0f;

            for (int k = 0; k < factor; ++k)
                sum += mono[i * (size_t) factor + (size_t) k];

            reduced[i] = sum / (float) factor;
        }

        samples = reduced.data();
        count = (int) reduced.size();
        sampleRate /= factor;
    }

    auto onsets = computeOnsets (samples, count, sampleRate, shouldAbort);

    if (onsets.all.size() < 8 || aborted (shouldAbort))
        return result;

    // Scale the curve so the tracker's tempo penalty means the same for every recording
    for (auto* curve : { &onsets.all, &onsets.low })
    {
        double sum = 0.0, sumSq = 0.0;

        for (float v : *curve)
        {
            sum += v;
            sumSq += (double) v * v;
        }

        const double mean = sum / (double) curve->size();
        const double sd = std::sqrt (std::max (1e-12, sumSq / (double) curve->size() - mean * mean));

        for (auto& v : *curve)
            v = (float) (v / sd);
    }

    // Track on a mix that leans on the low end: in a busy arrangement the
    // kick and bass sit on the beat while strums and hats fill the off-beats
    std::vector<float> weighted (onsets.all.size());

    for (size_t i = 0; i < weighted.size(); ++i)
        weighted[i] = onsets.all[i] + lowWeight * onsets.low[i];

    const double period = estimatePeriod (onsets.all, onsets.frameRate);
    const auto frames = trackBeats (weighted, onsets.level, period);

    if (frames.size() < 2 || aborted (shouldAbort))
        return result;

    // Frame f is centred on sample f*hop + fft/2; the flux peaks when the onset reaches the centre
    for (int f : frames)
        result.beatTimes.push_back ((f * hopSize + fftSize / 2) / sampleRate);

    std::vector<double> intervals;

    for (size_t i = 1; i < result.beatTimes.size(); ++i)
        intervals.push_back (result.beatTimes[i] - result.beatTimes[i - 1]);

    std::nth_element (intervals.begin(), intervals.begin() + (long) intervals.size() / 2, intervals.end());
    result.bpm = 60.0 / intervals[intervals.size() / 2];
    result.downbeat = findDownbeat (frames, onsets, result.beatsPerBar);

    return result;
}

Analysis analyseFile (const juce::File& file, int beatsPerBar, const std::function<bool()>& shouldAbort)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return {};

    const int channels = (int) reader->numChannels;
    const juce::int64 total = reader->lengthInSamples;
    std::vector<float> mono ((size_t) total, 0.0f);
    juce::AudioBuffer<float> block (channels, 1 << 16);

    for (juce::int64 pos = 0; pos < total; pos += block.getNumSamples())
    {
        if (aborted (shouldAbort))
            return {};

        const int n = (int) std::min<juce::int64> (block.getNumSamples(), total - pos);

        if (! reader->read (&block, 0, n, pos, true, true))
            return {};

        for (int ch = 0; ch < channels; ++ch)
        {
            const float* in = block.getReadPointer (ch);

            for (int i = 0; i < n; ++i)
                mono[(size_t) (pos + i)] += in[i];
        }
    }

    const float scale = 1.0f / (float) channels;

    for (auto& s : mono)
        s *= scale;

    return analyse (mono.data(), (int) mono.size(), reader->sampleRate, beatsPerBar, shouldAbort);
}

} // namespace beats
