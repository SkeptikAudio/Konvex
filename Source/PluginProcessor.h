// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <array>

class KonvexProcessor : public juce::AudioProcessor
{
public:
    KonvexProcessor();
    ~KonvexProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;
    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    // 20ms ramp on Output Gain — long enough to kill block-boundary zipper
    // noise on fast automation, short enough to stay inaudible as a fade on
    // a deliberate knob move. Mirrors Refrakt's gainSmoothed.
    juce::SmoothedValue<float> outputGainSmoothed;

    // Bypass is LATENCY-ALIGNED: the plugin reports its oversampling latency to
    // the host (setLatencySamples), and the host delays every other track by
    // that much. A bypass that returned the input undelayed would therefore sit
    // that many samples EARLY against the rest of the project, shifting timing
    // every time the button is toggled. So the dry signal always runs through a
    // delay line of exactly the reported latency, and Bypass crossfades (10 ms,
    // click-free) between the processed signal and that delayed dry signal.
    // The full processing chain keeps running while bypassed so its filter
    // states are warm and un-bypassing is seamless.
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> bypassDelay { 1024 };
    juce::SmoothedValue<float> bypassMixSmoothed; // 0 = processed, 1 = bypassed (delayed dry)

    // Version of the saved-state layout (getStateInformation). Bump it -- and
    // add a migration in setStateInformation -- whenever the saved layout or a
    // parameter's meaning changes, so customers' saved projects keep loading.
    static constexpr int kStateVersion = 1;

    // Band Split: the real Inflator has a FIXED three-way LF/MF/HF split
    // (Sonnox's own manual; Paul Frindle's own recollection of "approximately
    // 300Hz and 2kHz"; a community clone's precisely-tuned 240Hz/2400Hz),
    // not a user-adjustable crossover — Konvex used to have one adjustable
    // Crossover knob wired to a 2-band split; once this fixed 3-band
    // architecture replaced it the knob had nothing left to control, so it
    // (and its "crossover" parameter) were removed rather than left as dead
    // weight in the GUI.
    //
    // Low/High are one-pole (6dB/oct) filters at the two fixed crossover
    // points; Mid is the algebraic remainder (dry-Low-High), which makes
    // Low+Mid+High reconstruct the input EXACTLY (not just approximately),
    // by construction, regardless of the compensation below. Each band then
    // runs through the SAME shape()/processSample() as Direct mode (one
    // Effect/Curve setting applied to each band independently, matching the
    // real Inflator's own architecture), then sums.
    //
    // kMidGainCompensation: a plain two-pole remainder is naturally quieter
    // than unity in its own passband (the two filters' skirts overlap and
    // eat into it) — measured directly for THIS specific filter pair by
    // simulating the exact same one-pole difference equations JUCE's
    // IIR::Coefficients::makeFirstOrderLowPass/HighPass produce, sweeping
    // frequency, and finding the remainder's peak magnitude: 0.8183, at
    // ~760Hz (the geometric mean of 240 and 2400Hz, as one-pole filter
    // theory predicts) — confirmed stable to within 0.01% across every
    // sample rate this oversamples to (44.1kHz-192kHz base, x4). 1/0.8183 =
    // the compensation applied to Mid before shaping (undone after), the
    // same structural technique the community clone above uses for its own
    // (differently-parameterized) one-pole filters — independently derived
    // for this implementation's own filters, not copied from theirs.
    static constexpr double kLowCrossoverHz = 240.0;
    static constexpr double kHighCrossoverHz = 2400.0;
    static constexpr double kMidGainCompensation = 1.222074;

    std::array<juce::dsp::IIR::Filter<float>, 2> lowSplitFilters, highSplitFilters;

    double shapeChannel (int filterChannel, double dry, float inGainDb, float effect, float curve, bool clipTo0dB, bool bandSplitOn);

    // 4x oversampling around the nonlinear shaping stage only (crossover
    // included, since it now runs at the oversampled rate — see
    // prepareToPlay) — a 4th-order polynomial waveshaper generates harmonics
    // well past Nyquist at high Effect/Curve, which fold back as audible
    // aliasing without this (the original design notes had
    // not covered it at all). Polyphase IIR, not linear-phase
    // FIR: near-zero latency matters more here than phase linearity for a
    // mix-bus exciter that may be used while tracking. useIntegerLatency
    // (true) keeps the reported/compensated latency a whole number of
    // samples — relevant to the host's own PDC, even with no in-plugin dry
    // blend left to time-align against.
    juce::dsp::Oversampling<float> oversampler;
    juce::AudioBuffer<float> wetScratchBuffer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KonvexProcessor)
};
