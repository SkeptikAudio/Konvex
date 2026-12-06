// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

// Headless sample-rate / buffer-size sweep for KonvexProcessor — no DAW, no
// editor, just direct processBlock calls. Exercises the real per-sample
// waveshaper path across a spread of sample rates and host buffer sizes,
// checking for NaN/Inf output, a real state save/reload round-trip, and that
// Output Gain automation doesn't zipper across block boundaries.
#include "../Source/PluginProcessor.h"
#include <chrono>
#include <cstdio>
#include <cmath>
#include <random>
#include <vector>

static int checks = 0;
static int failures = 0;

#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { ++failures; std::printf ("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::abs((double)(a) - (double)(b)) < (eps))

static bool allFinite (const juce::AudioBuffer<float>& buf)
{
    for (int ch = 0; ch < buf.getNumChannels(); ++ch)
    {
        const float* d = buf.getReadPointer (ch);
        for (int i = 0; i < buf.getNumSamples(); ++i)
            if (! std::isfinite (d[i]))
                return false;
    }
    return true;
}

static void setParam (juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float rawValue)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (rawValue));
}

static float getParam (juce::AudioProcessorValueTreeState& apvts, const juce::String& id)
{
    return *apvts.getRawParameterValue (id);
}

// Single-bin magnitude via the Goertzel algorithm — cheap way to ask "how
// much energy sits at exactly this frequency" without a full FFT.
static double goertzelMagnitude (const std::vector<float>& samples, double targetFreq, double sampleRate)
{
    const int N = (int) samples.size();
    const double k = std::round ((N * targetFreq) / sampleRate);
    const double w = (2.0 * juce::MathConstants<double>::pi / N) * k;
    const double cosine = std::cos (w);
    const double coeff = 2.0 * cosine;
    double q0 = 0.0, q1 = 0.0, q2 = 0.0;
    for (int i = 0; i < N; ++i)
    {
        q0 = coeff * q1 - q2 + (double) samples[i];
        q2 = q1;
        q1 = q0;
    }
    const double real = q1 - q2 * cosine;
    const double imag = q2 * std::sin (w);
    return std::sqrt (real * real + imag * imag) / ((double) N / 2.0);
}

static void runSweep (double sampleRate, int blockSize, bool bandSplitOn)
{
    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    proc.prepareToPlay (sampleRate, blockSize);

    // Push Effect/Curve/Input Gain away from their transparent defaults so
    // the shaper is actually doing nonlinear work during the sweep, not
    // just passing through untouched.
    setParam (proc.apvts, "inGain", 6.0f);
    setParam (proc.apvts, "effect", 75.0f);
    setParam (proc.apvts, "curve", 30.0f);
    setParam (proc.apvts, "bandSplit", bandSplitOn ? 1.0f : 0.0f);

    std::mt19937 rng (12345);
    std::uniform_real_distribution<float> dist (-0.8f, 0.8f);
    juce::MidiBuffer midi;

    const int totalSamples = blockSize * 64;
    int samplesRun = 0;
    bool sawFiniteFailure = false;
    while (samplesRun < totalSamples)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            for (int i = 0; i < blockSize; ++i)
                d[i] = dist (rng);
        }
        proc.processBlock (buffer, midi);
        if (! allFinite (buffer))
            sawFiniteFailure = true;
        samplesRun += blockSize;
    }
    CHECK (! sawFiniteFailure);
}

static void runSilenceCheck (double sampleRate, int blockSize, bool bandSplitOn)
{
    // Feeding pure silence must stay pure silence out — no self-oscillation,
    // no denormal blow-up, no DC offset introduced by the shaper (the
    // polynomial has no constant term — see WaveshaperMathTests.cpp) and
    // none introduced by the crossover filters' recursive state either.
    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    proc.prepareToPlay (sampleRate, blockSize);
    setParam (proc.apvts, "effect", 100.0f);
    setParam (proc.apvts, "curve", 50.0f);
    setParam (proc.apvts, "bandSplit", bandSplitOn ? 1.0f : 0.0f);
    juce::MidiBuffer midi;

    float maxAbs = 0.0f;
    for (int b = 0; b < 32; ++b)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        buffer.clear();
        proc.processBlock (buffer, midi);
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                maxAbs = juce::jmax (maxAbs, std::abs (buffer.getReadPointer (ch)[i]));
    }
    CHECK (maxAbs < 1.0e-6f);
}

static void runMonoInputCheck (double sampleRate, int blockSize)
{
    KonvexProcessor proc;

    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::mono());
    layout.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (proc.checkBusesLayoutSupported (layout));
    CHECK (proc.setBusesLayout (layout));

    proc.setPlayConfigDetails (1, 2, sampleRate, blockSize);
    proc.prepareToPlay (sampleRate, blockSize);
    setParam (proc.apvts, "effect", 50.0f);
    setParam (proc.apvts, "curve", 20.0f);

    std::mt19937 rng (777);
    std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
    juce::MidiBuffer midi;

    bool sawFiniteFailure = false;
    for (int b = 0; b < 32; ++b)
    {
        // Host allocates a buffer sized for the larger side (2 channels)
        // even though only channel 0 carries real input.
        juce::AudioBuffer<float> buffer (2, blockSize);
        auto* ch0 = buffer.getWritePointer (0);
        for (int i = 0; i < blockSize; ++i) ch0[i] = dist (rng);

        proc.processBlock (buffer, midi);
        if (! allFinite (buffer))
            sawFiniteFailure = true;
    }
    CHECK (! sawFiniteFailure);
}

static void runStateRoundTripTest()
{
    KonvexProcessor a;
    setParam (a.apvts, "inGain", 8.5f);
    setParam (a.apvts, "effect", 62.0f);
    setParam (a.apvts, "curve", -17.0f);
    setParam (a.apvts, "bandSplit", 1.0f);
    setParam (a.apvts, "clipTo0dB", 1.0f);
    setParam (a.apvts, "gain", -3.5f);
    setParam (a.apvts, "bypass", 1.0f);

    juce::MemoryBlock saved;
    a.getStateInformation (saved);

    KonvexProcessor b;
    // Pre-populate B with different state to prove restore actually
    // overwrites it, rather than merging with or leaving it untouched.
    setParam (b.apvts, "inGain", -20.0f);

    b.setStateInformation (saved.getData(), (int) saved.getSize());

    CHECK_NEAR (getParam (b.apvts, "inGain"), 8.5f, 1e-3f);
    CHECK_NEAR (getParam (b.apvts, "effect"), 62.0f, 1e-3f);
    CHECK_NEAR (getParam (b.apvts, "curve"), -17.0f, 1e-3f);
    CHECK (getParam (b.apvts, "bandSplit") > 0.5f);
    CHECK (getParam (b.apvts, "clipTo0dB") > 0.5f);
    CHECK_NEAR (getParam (b.apvts, "gain"), -3.5f, 1e-3f);
    CHECK (getParam (b.apvts, "bypass") > 0.5f);
}

// --- Bypass ---------------------------------------------------------------
// Bypass must be LATENCY-ALIGNED. The plugin reports its oversampling latency
// (L samples) to the host, which compensates every OTHER track by L samples.
// So when bypassed, the dry signal has to come out exactly L samples late too;
// a bypass that returns the input undelayed sits L samples EARLY against the
// rest of the project (phase/timing shift every time the button is toggled).
// Bypassed output must therefore equal the input delayed by getLatencySamples(),
// bit-exact, even with the shaper driven hard.
static void runBypassCheck()
{
    const double sampleRate = 44100.0;
    const int blockSize = 512;

    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    setParam (proc.apvts, "bypass", 1.0f);          // engaged BEFORE prepareToPlay: no fade-in from wet
    setParam (proc.apvts, "inGain", 20.0f);
    setParam (proc.apvts, "effect", 100.0f);
    setParam (proc.apvts, "curve", 50.0f);
    setParam (proc.apvts, "gain", 12.0f);
    proc.prepareToPlay (sampleRate, blockSize);

    const int latency = proc.getLatencySamples();
    CHECK (latency > 0);

    std::mt19937 rng (2468);
    std::uniform_real_distribution<float> dist (-0.9f, 0.9f);
    juce::MidiBuffer midi;

    const int numBlocks = 8;
    std::vector<float> original[2], produced[2];
    for (int b = 0; b < numBlocks; ++b)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            for (int i = 0; i < blockSize; ++i) { d[i] = dist (rng); original[ch].push_back (d[i]); }
        }
        proc.processBlock (buffer, midi);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
                produced[ch].push_back (buffer.getReadPointer (ch)[i]);
    }

    for (int ch = 0; ch < 2; ++ch)
        for (int n = 0; n < numBlocks * blockSize; ++n)
        {
            const float expected = (n - latency >= 0) ? original[ch][(size_t) (n - latency)] : 0.0f;
            CHECK_NEAR (produced[ch][(size_t) n], expected, 1e-9f);
        }
}

// Bypassed dry must also line up with the WET path's own latency, or toggling
// bypass would still shift timing. Impulse response of the (transparent,
// Effect=0) wet path peaks at the reported latency, within a sample.
static void runBypassAlignsWithWetPathCheck()
{
    const double sampleRate = 44100.0;
    const int blockSize = 512;
    juce::MidiBuffer midi;

    auto impulseResponsePeak = [&] (bool bypass)
    {
        KonvexProcessor proc;
        proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        setParam (proc.apvts, "bypass", bypass ? 1.0f : 0.0f);
        setParam (proc.apvts, "effect", 0.0f);
        proc.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> buffer (2, blockSize);
        buffer.clear();
        buffer.setSample (0, 100, 1.0f);
        buffer.setSample (1, 100, 1.0f);
        proc.processBlock (buffer, midi);

        int peak = 0; float best = 0.0f;
        for (int i = 0; i < blockSize; ++i)
            if (std::abs (buffer.getSample (0, i)) > best) { best = std::abs (buffer.getSample (0, i)); peak = i; }
        return std::make_pair (peak - 100, proc.getLatencySamples());
    };

    const auto bypassed = impulseResponsePeak (true);
    const auto wet = impulseResponsePeak (false);
    CHECK (bypassed.first == bypassed.second);                 // bypassed dry: exactly the reported latency
    CHECK (std::abs (wet.first - wet.second) <= 1);            // wet path peaks at the reported latency, +/-1
    CHECK (std::abs (wet.first - bypassed.first) <= 1);        // so toggling bypass doesn't shift timing
}

// Toggling bypass mid-stream must not click: wet and delayed dry are
// crossfaded, not hard-switched. Measured against the SAME signal with no
// toggling at all (whose own steepest sample-to-sample slope is the natural
// baseline for this heavily driven tone): across many toggles at different
// phases the largest jump must not exceed that baseline. A hard wet<->dry
// switch steps by the wet/dry difference, which at some phase is far larger.
static void runBypassToggleSmoothnessCheck()
{
    const double sampleRate = 44100.0;
    const int blockSize = 256;
    const double freq = 1000.0, amp = 0.5;
    const double phaseInc = juce::MathConstants<double>::twoPi * freq / sampleRate;
    juce::MidiBuffer midi;

    auto maxJumpFor = [&] (bool toggling)
    {
        KonvexProcessor proc;
        proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        proc.prepareToPlay (sampleRate, blockSize);
        setParam (proc.apvts, "effect", 100.0f);
        setParam (proc.apvts, "curve", 50.0f);
        setParam (proc.apvts, "inGain", 12.0f);
        setParam (proc.apvts, "gain", 6.0f);

        double phase = 0.0;
        float last = 0.0f, maxJump = 0.0f;
        bool haveLast = false;
        bool bypassOn = false;
        for (int b = 0; b < 400; ++b)
        {
            // toggle every 7 blocks (1792 samples: not a multiple of the 44.1-sample
            // period, so the toggles land on many different signal phases)
            if (toggling && b > 0 && b % 7 == 0) { bypassOn = ! bypassOn; setParam (proc.apvts, "bypass", bypassOn ? 1.0f : 0.0f); }

            juce::AudioBuffer<float> buffer (2, blockSize);
            for (int i = 0; i < blockSize; ++i)
            {
                const float v = (float) (amp * std::sin (phase));
                phase += phaseInc;
                buffer.setSample (0, i, v);
                buffer.setSample (1, i, v);
            }
            proc.processBlock (buffer, midi);

            if (b >= 10) // skip start-up settling
                for (int i = 0; i < blockSize; ++i)
                {
                    const float v = buffer.getSample (0, i);
                    if (haveLast) maxJump = juce::jmax (maxJump, std::abs (v - last));
                    last = v; haveLast = true;
                }
        }
        return maxJump;
    };

    const float baseline = maxJumpFor (false);
    const float toggled = maxJumpFor (true);
    std::printf ("Bypass toggle smoothness: steepest jump %.4f with toggling vs %.4f baseline\n", toggled, baseline);
    CHECK (toggled <= baseline * 1.10f);
}

// Mono in / stereo out is a declared layout: only channel 0 of the host buffer
// holds real input, channel 1 is undefined. Bypass must not leak channel 1's
// garbage -- both output channels carry the (delayed) real input.
static void runBypassMonoInputCheck()
{
    const double sampleRate = 48000.0;
    const int blockSize = 256;
    juce::MidiBuffer midi;

    KonvexProcessor proc;
    proc.setPlayConfigDetails (1, 2, sampleRate, blockSize);
    setParam (proc.apvts, "bypass", 1.0f);
    proc.prepareToPlay (sampleRate, blockSize);
    const int latency = proc.getLatencySamples();

    std::mt19937 rng (13579);
    std::uniform_real_distribution<float> dist (-0.8f, 0.8f);
    std::vector<float> original, outL, outR;
    for (int b = 0; b < 6; ++b)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int i = 0; i < blockSize; ++i)
        {
            const float s = dist (rng);
            original.push_back (s);
            buffer.setSample (0, i, s);
            buffer.setSample (1, i, 0.777f); // undefined channel-1 content
        }
        proc.processBlock (buffer, midi);
        for (int i = 0; i < blockSize; ++i) { outL.push_back (buffer.getSample (0, i)); outR.push_back (buffer.getSample (1, i)); }
    }
    for (int n = 0; n < (int) original.size(); ++n)
    {
        const float expected = (n - latency >= 0) ? original[(size_t) (n - latency)] : 0.0f;
        CHECK_NEAR (outL[(size_t) n], expected, 1e-9f);
        CHECK_NEAR (outR[(size_t) n], expected, 1e-9f);
    }
}

// --- Saved state: version tag + forward/backward compatibility -------------
// Customers' saved projects must keep loading in every future release. Saved
// state carries an explicit version, a state WITHOUT one (anything saved before
// the tag existed) loads as version 1, and a state from a NEWER plugin still
// restores every parameter this version knows about instead of being rejected.
static void runStateVersionCheck()
{
    KonvexProcessor a;
    setParam (a.apvts, "inGain", 4.0f);
    setParam (a.apvts, "effect", 33.0f);
    setParam (a.apvts, "curve", 12.0f);
    juce::MemoryBlock saved;
    a.getStateInformation (saved);

    auto readXml = [&] { return juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize()); };

    {   // the tag is written
        auto xml = readXml();
        CHECK (xml != nullptr);
        CHECK (xml != nullptr && xml->getIntAttribute ("stateVersion", -1) == 1);
    }
    {   // legacy state with no tag loads
        auto xml = readXml();
        xml->removeAttribute ("stateVersion");
        juce::MemoryBlock legacy;
        juce::AudioProcessor::copyXmlToBinary (*xml, legacy);
        KonvexProcessor b;
        b.setStateInformation (legacy.getData(), (int) legacy.getSize());
        CHECK_NEAR (getParam (b.apvts, "inGain"), 4.0f, 1e-3f);
        CHECK_NEAR (getParam (b.apvts, "effect"), 33.0f, 1e-3f);
        CHECK_NEAR (getParam (b.apvts, "curve"), 12.0f, 1e-3f);
    }
    {   // state from a newer plugin (higher version, plus an unknown extra parameter) still loads what we know
        auto xml = readXml();
        xml->setAttribute ("stateVersion", 99);
        auto* extra = xml->createNewChildElement ("PARAM");
        extra->setAttribute ("id", "someFutureParam");
        extra->setAttribute ("value", 0.5);
        juce::MemoryBlock future;
        juce::AudioProcessor::copyXmlToBinary (*xml, future);
        KonvexProcessor b;
        b.setStateInformation (future.getData(), (int) future.getSize());
        CHECK_NEAR (getParam (b.apvts, "inGain"), 4.0f, 1e-3f);
        CHECK_NEAR (getParam (b.apvts, "effect"), 33.0f, 1e-3f);
    }
}

// --- Parameter freeze ------------------------------------------------------
// From the first sale on, parameter IDs / ranges / defaults are a promise: a
// rename, removal or range change silently breaks customers' saved projects and
// automation. This pins the released set; changing it must be a deliberate,
// migrated decision (bump the state version, add migration), never an accident.
static void runParameterFreezeCheck()
{
    KonvexProcessor proc;
    struct Frozen { const char* id; float lo, hi, def; };
    const Frozen frozen[] = {
        { "inGain",    -24.0f,  24.0f, 0.0f },
        { "effect",      0.0f, 100.0f, 0.0f },
        { "curve",     -50.0f,  50.0f, 0.0f },
        { "bandSplit",   0.0f,   1.0f, 0.0f },
        { "clipTo0dB",   0.0f,   1.0f, 0.0f },
        { "gain",      -24.0f,  24.0f, 0.0f },
        { "bypass",      0.0f,   1.0f, 0.0f },
    };
    CHECK (proc.getParameters().size() == (int) (sizeof (frozen) / sizeof (frozen[0])));
    for (const auto& f : frozen)
    {
        auto* p = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (f.id));
        CHECK (p != nullptr);
        if (p == nullptr) continue;
        CHECK_NEAR (p->getNormalisableRange().start, f.lo, 1e-6f);
        CHECK_NEAR (p->getNormalisableRange().end, f.hi, 1e-6f);
        CHECK_NEAR (p->convertFrom0to1 (p->getDefaultValue()), f.def, 1e-4f); // normalise round-trip drifts ~1e-6 on Apple clang
    }
}

// --- CPU cost --------------------------------------------------------------
// Worst realistic case (Band Split on, everything driven, 4x oversampling,
// stereo, 44.1 kHz): the plugin must stay a small fraction of one core. Also
// prints the number so it shows up in the test log; the limit is loose on
// purpose (catches an accidental 10x regression, not normal variation).
static void runPerformanceReport()
{
    const double sampleRate = 44100.0;
    const int blockSize = 512;
    const double seconds = 6.0;
    juce::MidiBuffer midi;

    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    proc.prepareToPlay (sampleRate, blockSize);
    setParam (proc.apvts, "bandSplit", 1.0f);
    setParam (proc.apvts, "effect", 100.0f);
    setParam (proc.apvts, "curve", 30.0f);
    setParam (proc.apvts, "inGain", 6.0f);

    std::mt19937 rng (97531);
    std::uniform_real_distribution<float> dist (-0.7f, 0.7f);
    juce::AudioBuffer<float> buffer (2, blockSize);

    const int numBlocks = (int) (seconds * sampleRate / blockSize);
    double busy = 0.0;
    for (int b = 0; b < numBlocks; ++b)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < blockSize; ++i)
                buffer.setSample (ch, i, dist (rng));
        const auto t0 = std::chrono::steady_clock::now();
        proc.processBlock (buffer, midi);
        busy += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }
    const double cpuPercent = 100.0 * busy / ((double) numBlocks * blockSize / sampleRate);
    std::printf ("Performance: %.2f%% of one core (stereo, 44.1 kHz, Band Split on, 4x oversampling)\n", cpuPercent);
    CHECK (cpuPercent < 25.0);
}

static void runCorruptStateDoesNotCrash()
{
    KonvexProcessor b;
    setParam (b.apvts, "curve", 42.0f);

    std::vector<char> garbage (64);
    for (size_t i = 0; i < garbage.size(); ++i)
        garbage[i] = (char) (i * 37 + 3);
    b.setStateInformation (garbage.data(), (int) garbage.size()); // must not crash

    CHECK_NEAR (getParam (b.apvts, "curve"), 42.0f, 1e-3f);
}

// output_gain/mix are ramped over 20ms (see PluginProcessor.h) specifically
// to avoid a hard step at a block boundary when a host automates either
// fast enough to change value between blocks — this proves the ramp holds
// under a worst-case instantaneous jump, mirroring Refrakt's equivalent test.
static void runGainAutomationZipperCheck()
{
    const double sampleRate = 44100.0;
    const int blockSize = 64; // small block = frequent boundaries = worst case

    KonvexProcessor baseline, jumped;
    for (auto* p : { &baseline, &jumped })
    {
        p->setPlayConfigDetails (2, 2, sampleRate, blockSize);
        p->prepareToPlay (sampleRate, blockSize);
        setParam (p->apvts, "gain", 0.0f);
        setParam (p->apvts, "effect", 0.0f); // pure passthrough shaper, isolates the gain ramp
    }

    juce::MidiBuffer midi;
    const double freq = 1000.0;
    const double phaseInc = juce::MathConstants<double>::twoPi * freq / sampleRate;

    double runPhase = 0.0;
    auto makeInput = [&] (double startPhase)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            double p = startPhase;
            for (int i = 0; i < blockSize; ++i) { d[i] = 0.2f * (float) std::sin (p); p += phaseInc; }
        }
        return buffer;
    };
    auto advance = [&] () { runPhase = std::fmod (runPhase + phaseInc * blockSize, juce::MathConstants<double>::twoPi); };

    // Reach steady state on both processors identically before the jump.
    for (int b = 0; b < 8; ++b)
    {
        auto bufA = makeInput (runPhase);
        auto bufB = makeInput (runPhase);
        baseline.processBlock (bufA, midi);
        jumped.processBlock (bufB, midi);
        advance();
    }

    setParam (jumped.apvts, "gain", 24.0f); // worst-case instantaneous jump, ~15.85x

    float prevRatio = 1.0f;
    float maxRatioStep = 0.0f;
    float finalRatio = 1.0f;
    for (int b = 0; b < 40; ++b)
    {
        auto bufA = makeInput (runPhase);
        auto bufB = makeInput (runPhase);
        baseline.processBlock (bufA, midi);
        jumped.processBlock (bufB, midi);
        advance();

        const auto* a = bufA.getReadPointer (0);
        const auto* bOut = bufB.getReadPointer (0);
        for (int i = 0; i < blockSize; ++i)
        {
            if (std::abs (a[i]) > 0.02f)
            {
                const float ratio = bOut[i] / a[i];
                maxRatioStep = juce::jmax (maxRatioStep, std::abs (ratio - prevRatio));
                prevRatio = ratio;
                finalRatio = ratio;
            }
        }
    }

    CHECK (maxRatioStep < 1.0f);   // no hard block-boundary step (would be ~14.85)
    CHECK (finalRatio > 10.0f);    // and the ramp did complete near the ~15.85x target
}

// --- Band Split reconstruction check -----------------------------------
// Mid is defined as the algebraic remainder (dry - Low - High -- see
// shapeChannel), which makes Low+Mid+High reconstruct the input EXACTLY,
// sample-for-sample, not just approximately -- unlike the old Linkwitz-
// Riley 2-band crossover (a real phase-shifting filter, which could only
// ever be checked for energy preservation, not exact equality). At
// Effect=0, processSample() is an exact passthrough for every band
// (WaveshaperMathTests.cpp), and the mid-band gain compensation cancels
// itself out exactly at Effect=0 too (scale up, pass through unchanged,
// scale back down by the same factor) -- so a bandSplit=on processor at
// Effect=0 should match a bandSplit=off processor fed identical input to
// float precision, proving the fixed 3-band split is wired correctly.
static void runBandSplitReconstructionCheck (double sampleRate, int blockSize)
{
    KonvexProcessor direct, split;
    for (auto* p : { &direct, &split })
    {
        p->setPlayConfigDetails (2, 2, sampleRate, blockSize);
        p->prepareToPlay (sampleRate, blockSize);
        setParam (p->apvts, "effect", 0.0f); // isolates the split from the shaper's own nonlinearity
        setParam (p->apvts, "gain", 0.0f);
    }
    setParam (split.apvts, "bandSplit", 1.0f);

    std::mt19937 rng (2024);
    std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
    juce::MidiBuffer midi;

    const int totalSamples = blockSize * 64;
    int samplesRun = 0;
    double maxAbsDiff = 0.0;
    while (samplesRun < totalSamples)
    {
        juce::AudioBuffer<float> bufA (2, blockSize), bufB (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* dA = bufA.getWritePointer (ch);
            auto* dB = bufB.getWritePointer (ch);
            for (int i = 0; i < blockSize; ++i)
            {
                const float s = dist (rng);
                dA[i] = s; dB[i] = s;
            }
        }
        direct.processBlock (bufA, midi);
        split.processBlock (bufB, midi);

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto* a = bufA.getReadPointer (ch);
            const auto* b = bufB.getReadPointer (ch);
            for (int i = 0; i < blockSize; ++i)
                maxAbsDiff = juce::jmax (maxAbsDiff, (double) std::abs (a[i] - b[i]));
        }
        samplesRun += blockSize;
    }

    // Float-precision tolerance only (not the old crossover's 5% energy
    // slack) -- a real wiring bug (wrong compensation direction, a missing
    // band, mid computed with the wrong sign) would show up as a
    // consistently large difference, not a rounding-sized one.
    CHECK (maxAbsDiff < 1.0e-4);
}

// --- Clip 0dB output-ceiling check ---------------------------------------
// Found via real-world testing in a DAW: with Clip 0dB engaged, the ACTUAL
// output still exceeded 0dBFS. Root cause was that WaveshaperMath.h's own
// ±1.0 ceiling only bounds the wet signal BEFORE Output Gain is applied -- a
// hot Output Gain could push the real final sample past it. Drives every
// combination of high Output Gain and heavy Effect/Curve, and checks the
// real output sample never exceeds ±1.0 whenever Clip 0dB is on.
static void runClipTo0dBOutputCeilingCheck()
{
    const double sampleRate = 44100.0;
    const int blockSize = 512;

    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    proc.prepareToPlay (sampleRate, blockSize);
    setParam (proc.apvts, "clipTo0dB", 1.0f);
    setParam (proc.apvts, "inGain", 20.0f);   // drive hard into the shaper
    setParam (proc.apvts, "effect", 100.0f);
    setParam (proc.apvts, "curve", 50.0f);
    setParam (proc.apvts, "gain", 24.0f);     // the actual bug: max Output Gain applied AFTER the internal clip

    std::mt19937 rng (5150);
    std::uniform_real_distribution<float> dist (-1.0f, 1.0f); // already-hot input, not just a quiet test tone
    juce::MidiBuffer midi;

    float maxAbsOut = 0.0f;
    for (int b = 0; b < 32; ++b)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            for (int i = 0; i < blockSize; ++i) d[i] = dist (rng);
        }
        proc.processBlock (buffer, midi);
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                maxAbsOut = juce::jmax (maxAbsOut, std::abs (buffer.getReadPointer (ch)[i]));
    }

    CHECK (maxAbsOut <= 1.0001f); // small float-rounding margin only
}

// --- Oversampling / anti-aliasing check ---------------------------------
// The whole point of the 4x oversampling wrapped around the shaper: the
// waveshaper's sharp abs()/sign() corners generate real harmonic content
// well beyond the 3rd (checked numerically -- see the 5th-harmonic scan
// this test's Curve choice is based on), which for a high enough test tone
// lands ABOVE Nyquist and, without oversampling, would fold back (alias)
// down into the audible band at fs - 5*f0. With oversampling actually
// working, that harmonic is generated and filtered out at 4x the sample
// rate (well below the OVERSAMPLED Nyquist), so it should never appear at
// its aliased frequency in the final output.
static void runAntiAliasingCheck()
{
    const double sampleRate = 44100.0;
    const int blockSize = 512;

    // Coherent sampling: N=4410 samples (0.1s) at fs=44100Hz gives an exact
    // 10Hz bin spacing, and every frequency below is chosen as a whole
    // multiple of 10Hz -- so each one completes an EXACT whole number of
    // cycles within the analysis window. That makes the rectangular-window
    // Goertzel measurement free of spectral leakage between bins, which
    // otherwise swamps a weak aliased component with leakage from the much
    // stronger fundamental/harmonics sitting nearby (confirmed by hand: an
    // earlier non-coherent version of this test produced ~6% "aliasing"
    // even with oversampling completely disabled -- a leakage artifact, not
    // a real measurement).
    const int N = 4410;
    const double f0 = 4900.0;                                   // fundamental: 490 * 10Hz -- chosen so 3*f0 stays under Nyquist but 5*f0 doesn't
    const double thirdHarmonic = 3.0 * f0;                      // 14700 Hz (1470 * 10Hz), legitimately below Nyquist
    const double fifthHarmonicAliased = sampleRate - 5.0 * f0;  // 19600 Hz (1960 * 10Hz) -- where a 24500 Hz alias folds to

    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, sampleRate, blockSize);
    proc.prepareToPlay (sampleRate, blockSize);
    setParam (proc.apvts, "effect", 100.0f);
    // Curve=-50: checked numerically across the full curve range at this
    // test's amplitude, -50 produces the single strongest 5th harmonic of
    // any curve setting under the current (sourced) polynomial shape() --
    // see WaveshaperMath.h -- giving this test the most margin to work with.
    setParam (proc.apvts, "curve", -50.0f);
    setParam (proc.apvts, "gain", 0.0f);

    const double phaseInc = juce::MathConstants<double>::twoPi * f0 / sampleRate;
    double phase = 0.0;
    juce::MidiBuffer midi;

    // Skip a short warm-up (the oversampling/crossover filters' own settling
    // time, a handful of samples) -- also a whole number of fundamental
    // cycles so the analysis window below still starts phase-coherently.
    const int warmupSamples = 2205; // exactly 0.05s = 245 cycles of f0
    std::vector<float> captured;
    captured.reserve ((size_t) N);

    int samplesRun = 0;
    while (samplesRun < warmupSamples + N)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            double p = phase;
            // Amplitude 1.0: at Curve=-50 this gives a strong, clearly
            // measurable 5th harmonic (checked numerically) -- shape() is
            // unconditionally bounded to exactly |.|<=1 by construction
            // (see WaveshaperMath.h), not merely saturating close to it.
            for (int i = 0; i < blockSize; ++i) { d[i] = 1.0f * (float) std::sin (p); p += phaseInc; }
        }
        proc.processBlock (buffer, midi);
        phase = std::fmod (phase + phaseInc * blockSize, juce::MathConstants<double>::twoPi);

        const auto* outL = buffer.getReadPointer (0);
        for (int i = 0; i < blockSize && samplesRun + i >= warmupSamples && (int) captured.size() < N; ++i)
            captured.push_back (outL[i]);
        samplesRun += blockSize;
    }

    const double magThirdHarmonic = goertzelMagnitude (captured, thirdHarmonic, sampleRate);
    const double magAliasedFifth = goertzelMagnitude (captured, fifthHarmonicAliased, sampleRate);

    CHECK (magThirdHarmonic > 0.01); // sanity: the shaper is actually generating real harmonic content
    // The aliased image must sit far below the real harmonic -- a factor of
    // 20x (26dB) comfortably separates "properly suppressed" from "clearly
    // aliasing", without demanding near-total (60dB+) suppression that a
    // modest half-band IIR filter isn't designed to hit.
    CHECK (magAliasedFifth < magThirdHarmonic * 0.05);
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const double sampleRates[] = { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
    const int blockSizes[] = { 1, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096 };

    for (double sr : sampleRates)
        for (int bs : blockSizes)
            for (bool bandSplit : { false, true })
                runSweep (sr, bs, bandSplit);

    for (double sr : sampleRates)
        for (bool bandSplit : { false, true })
            runSilenceCheck (sr, 512, bandSplit);

    for (double sr : sampleRates)
        for (int bs : { 64, 512, 4096 })
            runMonoInputCheck (sr, bs);

    runStateRoundTripTest();
    runBypassCheck();
    runBypassAlignsWithWetPathCheck();
    runBypassToggleSmoothnessCheck();
    runBypassMonoInputCheck();
    runStateVersionCheck();
    runParameterFreezeCheck();
    runCorruptStateDoesNotCrash();
    runGainAutomationZipperCheck();

    for (double sr : sampleRates)
        for (int bs : { 64, 512, 4096 })
            runBandSplitReconstructionCheck (sr, bs);


    runClipTo0dBOutputCeilingCheck();

    runAntiAliasingCheck();

    runPerformanceReport();

    std::printf ("%d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
