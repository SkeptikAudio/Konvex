// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "WaveshaperMath.h"

using namespace KonvexWaveshaperMath;

KonvexProcessor::KonvexProcessor()
    : AudioProcessor (BusesProperties()
        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    , apvts (*this, &undoManager, "STATE", createParameterLayout())
    // 2^2 = 4x oversampling — see the header comment on `oversampler` for why
    // polyphase IIR (not FIR) and why integer latency.
    , oversampler (2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true)
{
}

KonvexProcessor::~KonvexProcessor() {}

juce::AudioProcessorValueTreeState::ParameterLayout
KonvexProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    // Ranges/defaults match the mockup's own `ranges`/`defaults` JS objects
    // exactly. The Crossover parameter (and its GUI knob) was removed once
    // Band Split moved to the real Inflator's fixed 240Hz/2400Hz split (see
    // WaveshaperMath.h/PluginProcessor's shapeChannel) and the knob had
    // nothing left to control — a project decision, not a GUI-frozen
    // constraint, since the knob itself was already dead weight by then.
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("inGain", "Input Gain", -24.0f, 24.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("effect", "Effect", 0.0f, 100.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("curve", "Curve", -50.0f, 50.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterBool>  ("bandSplit", "Band Split", false));
    params.push_back (std::make_unique<juce::AudioParameterBool>  ("clipTo0dB", "Clip 0dB", false));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("gain", "Output Gain", -24.0f, 24.0f, 0.0f));
    // Not part of the original 8-parameter set from the handoff doc — the
    // GUI's Bypass button existed from the start but only ever toggled a
    // CSS class, never anything real. Plain APVTS bool checked early in
    // processBlock, same convention as Refrakt's own "bypass" parameter.
    params.push_back (std::make_unique<juce::AudioParameterBool>  ("bypass", "Bypass", false));
    return { params.begin(), params.end() };
}

void KonvexProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    bypassMixSmoothed.reset (sampleRate, 0.01);
    bypassMixSmoothed.setCurrentAndTargetValue (*apvts.getRawParameterValue ("bypass") > 0.5f ? 1.0f : 0.0f);

    outputGainSmoothed.reset (sampleRate, 0.02);
    const float initialGainDb = *apvts.getRawParameterValue ("gain");
    outputGainSmoothed.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (initialGainDb));

    // The band-split filters now run on the OVERSAMPLED signal (see
    // processBlock), so their coefficients must be computed against the
    // oversampled rate — preparing them at the base rate would tune the
    // fixed 240Hz/2400Hz crossover points wrong by exactly the oversampling
    // factor.
    const double oversampledRate = sampleRate * (double) oversampler.getOversamplingFactor();
    auto lowCoeffs = juce::dsp::IIR::Coefficients<float>::makeFirstOrderLowPass (oversampledRate, kLowCrossoverHz);
    auto highCoeffs = juce::dsp::IIR::Coefficients<float>::makeFirstOrderHighPass (oversampledRate, kHighCrossoverHz);
    for (auto& f : lowSplitFilters) { f.coefficients = lowCoeffs; f.reset(); }
    for (auto& f : highSplitFilters) { f.coefficients = highCoeffs; f.reset(); }

    oversampler.initProcessing ((size_t) samplesPerBlock);
    oversampler.reset();
    wetScratchBuffer.setSize (2, samplesPerBlock);

    // useIntegerLatency(true) in the constructor guarantees this is already
    // a whole number — round only to satisfy the API's return type.
    const int oversamplingLatency = (int) std::round (oversampler.getLatencyInSamples());
    setLatencySamples (oversamplingLatency);

    // Dry path for Bypass: delayed by exactly the latency reported above.
    bypassDelay.setMaximumDelayInSamples (juce::jmax (1, oversamplingLatency + 8));
    bypassDelay.prepare ({ sampleRate, (juce::uint32) samplesPerBlock, 2 });
    bypassDelay.setDelay ((float) oversamplingLatency);
    bypassDelay.reset();
}

void KonvexProcessor::releaseResources() {}

bool KonvexProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    const auto in  = layouts.getMainInputChannelSet();
    if (out != juce::AudioChannelSet::stereo()) return false;
    if (in != juce::AudioChannelSet::stereo() && in != juce::AudioChannelSet::mono()) return false;
    return true;
}

double KonvexProcessor::shapeChannel (int filterChannel, double dry, float inGainDb, float effect, float curve, bool clipTo0dB, bool bandSplitOn)
{
    if (! bandSplitOn)
        return processSample (dry, inGainDb, effect, curve, clipTo0dB);

    // Fixed 3-band LF/MF/HF split — see the header comment on
    // lowSplitFilters/kMidGainCompensation for the sourcing and derivation.
    // One shared Effect/Curve setting run independently on each band, then
    // summed (matches the real Inflator: not three separately-dialed shaper
    // instances).
    const float low = lowSplitFilters[(size_t) filterChannel].processSample ((float) dry);
    const float high = highSplitFilters[(size_t) filterChannel].processSample ((float) dry);
    const double mid = dry - (double) low - (double) high;

    return processSample ((double) low, inGainDb, effect, curve, clipTo0dB)
         + processSample (mid * kMidGainCompensation, inGainDb, effect, curve, clipTo0dB) / kMidGainCompensation
         + processSample ((double) high, inGainDb, effect, curve, clipTo0dB);
}

void KonvexProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const float inGainDb   = *apvts.getRawParameterValue ("inGain");
    const float effect     = *apvts.getRawParameterValue ("effect");
    const float curve      = *apvts.getRawParameterValue ("curve");
    const bool  bandSplitOn = *apvts.getRawParameterValue ("bandSplit") > 0.5f;
    const bool  clipTo0dB  = *apvts.getRawParameterValue ("clipTo0dB") > 0.5f;
    const float outGainDb  = *apvts.getRawParameterValue ("gain");

    outputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (outGainDb));

    bypassMixSmoothed.setTargetValue (*apvts.getRawParameterValue ("bypass") > 0.5f ? 1.0f : 0.0f);

    const int numSamples = buffer.getNumSamples();
    const int numInCh = getTotalNumInputChannels();

    // Mono-in/stereo-out (declared supported by isBusesLayoutSupported) means
    // the host's buffer has 2 channels allocated but only channel 0 holds
    // real input — channel 1's pre-existing content is undefined, not
    // silence, so it must never be read as if it were real audio. Duplicate
    // channel 0 into the right-channel read, same as Refrakt's processBlock.
    const auto* inL = buffer.getReadPointer (0);
    const auto* inR = numInCh > 1 ? buffer.getReadPointer (1) : inL;
    auto* outL = buffer.getWritePointer (0);
    auto* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : outL;

    // --- Wet path: oversample, shape (incl. band split), downsample -------
    wetScratchBuffer.copyFrom (0, 0, inL, numSamples);
    wetScratchBuffer.copyFrom (1, 0, inR, numSamples);

    // Sub-blocked to the ACTUAL numSamples, not wetScratchBuffer's full
    // (prepareToPlay-sized) capacity — a host is free to send a smaller
    // final block than the maximum declared in prepareToPlay.
    auto wetBlockAtBaseRate = juce::dsp::AudioBlock<float> (wetScratchBuffer).getSubBlock (0, (size_t) numSamples);
    auto oversampledBlock = oversampler.processSamplesUp (wetBlockAtBaseRate);

    for (size_t ch = 0; ch < oversampledBlock.getNumChannels(); ++ch)
    {
        auto* data = oversampledBlock.getChannelPointer (ch);
        for (size_t i = 0; i < oversampledBlock.getNumSamples(); ++i)
            data[i] = (float) shapeChannel ((int) ch, (double) data[i], inGainDb, effect, curve, clipTo0dB, bandSplitOn);
    }

    oversampler.processSamplesDown (wetBlockAtBaseRate); // writes the downsampled result back into wetScratchBuffer

    const auto* wetL = wetScratchBuffer.getReadPointer (0);
    const auto* wetR = wetScratchBuffer.getReadPointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        const float gainNow = outputGainSmoothed.getNextValue();

        // Dry input for Bypass. Read BEFORE outL/outR are written below:
        // processBlock is in-place, so reading inL[i] after the write would
        // return this sample's own output. inR aliases channel 0 for a mono
        // input (channel 1 of the host buffer is undefined in that layout).
        bypassDelay.pushSample (0, inL[i]);
        bypassDelay.pushSample (1, inR[i]);
        const float delayedDryL = bypassDelay.popSample (0);
        const float delayedDryR = bypassDelay.popSample (1);
        const float bypassMix = bypassMixSmoothed.getNextValue();

        float sampleOutL = (float) ((double) wetL[i] * gainNow);
        float sampleOutR = (float) ((double) wetR[i] * gainNow);

        // Clip 0dB must cap the ACTUAL FINAL output, not just the internal
        // shaper stage (WaveshaperMath.h's own ±1.0/±2.0 ceiling only bounds
        // the wet signal BEFORE Output Gain is applied) — Output Gain above
        // 0dB could otherwise push the real output past 0dBFS even with the
        // toggle engaged, which defeats the entire point of the control.
        // Matches the real Inflator: Clip 0dB is a safety ceiling on what
        // actually leaves the plugin, regardless of what Output Gain is doing.
        if (clipTo0dB)
        {
            sampleOutL = juce::jlimit (-1.0f, 1.0f, sampleOutL);
            sampleOutR = juce::jlimit (-1.0f, 1.0f, sampleOutR);
        }

        // Fully bypassed: exactly the delayed dry input (no Output Gain, no clip).
        // Fully active: exactly the processed signal. In between: crossfade.
        if (bypassMix >= 1.0f)
        {
            sampleOutL = delayedDryL;
            sampleOutR = delayedDryR;
        }
        else if (bypassMix > 0.0f)
        {
            sampleOutL = sampleOutL * (1.0f - bypassMix) + delayedDryL * bypassMix;
            sampleOutR = sampleOutR * (1.0f - bypassMix) + delayedDryR * bypassMix;
        }

        outL[i] = sampleOutL;
        outR[i] = sampleOutR;
    }
}

juce::AudioProcessorEditor* KonvexProcessor::createEditor()
{
    return new KonvexEditor (*this);
}

bool KonvexProcessor::hasEditor() const { return true; }
const juce::String KonvexProcessor::getName() const { return "Konvex"; }
bool KonvexProcessor::acceptsMidi() const  { return false; }
bool KonvexProcessor::producesMidi() const { return false; }
bool KonvexProcessor::isMidiEffect() const { return false; }
double KonvexProcessor::getTailLengthSeconds() const { return 0.0; }
int KonvexProcessor::getNumPrograms()    { return 1; }
int KonvexProcessor::getCurrentProgram() { return 0; }
void KonvexProcessor::setCurrentProgram (int) {}
// Steinberg's VST3 validator fails a program list entry with an empty name.
const juce::String KonvexProcessor::getProgramName (int) { return "Default"; }
void KonvexProcessor::changeProgramName (int, const juce::String&) {}

void KonvexProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    xml->setAttribute ("stateVersion", kStateVersion);
    copyXmlToBinary (*xml, destData);
}

void KonvexProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;
    // stateVersion: 1 (or absent -- anything saved before the tag existed) is
    // the current layout. A HIGHER version was saved by a newer plugin: still
    // restore every parameter this version knows (unknown ones are ignored)
    // rather than rejecting the whole project. Add migrations for older
    // versions here when the layout ever changes.
    const int savedVersion = xml->getIntAttribute ("stateVersion", 1);
    juce::ignoreUnused (savedVersion);
    apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new KonvexProcessor();
}
