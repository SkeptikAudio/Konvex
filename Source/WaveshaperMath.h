// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

#pragma once
#include <juce_core/juce_core.h>
#include <cmath>

// The waveshaper math. History of every earlier version of this file (a
// ported polynomial with even-power terms, a rational-cubic model, and
// eleven successive rounds of a 5-tanh-term sum independently curve-fit
// against recordings of an FL Studio "Patcher" preset built around a
// different plugin, not the real Sonnox Oxford Inflator) has been removed —
// none of that was ever measuring the real thing, and the last several
// rounds spent most of their effort chasing artifacts (an h3 sign error, a
// knob-sweep smoothness lurch) that turned out to be consequences of curve-
// fitting against the wrong reference, not of the real plugin's own
// behavior. That earlier work was not kept in the public history.
//
// This version is instead built from the real Inflator's own disclosed
// design, sourced directly:
//  - Sonnox's own Oxford Inflator User Guide (the official manual).
//  - Paul Frindle -- the Inflator's actual designer -- explaining its
//    internals directly in his own words on Gearspace forum threads (his
//    presence there is well documented; multiple independent people have
//    quoted the same explanations from him over many years). Load-bearing
//    quotes: "[the curve is] quite different to typical [curves] used to
//    apply non-linearity (such as tanh)"; "the harmonic distortion is
//    entirely odd-order"; "beyond 0dBr the output level in fact reduces";
//    band-split crossovers "approximately 300Hz and 2kHz".
//  - Two INDEPENDENT community reverse-engineerings that arrived at the
//    exact same four-coefficient formula by two different methods: one is
//    the literal source of a JSFX effect (RCInflator2_Oxford.jsfx, GPLv3,
//    read for understanding only -- see the licensing note below), the
//    other a separate person who null-tested against a general-purpose
//    waveshaper plugin (MeldaProduction MWaveShaper) and posted the same
//    A/B/C/D coefficients independently. Two unrelated derivations landing
//    on identical numbers is strong confirmation these are real facts about
//    the plugin's measured behavior, not a guess.
//
// LICENSING: the JSFX clone above and a second, more complete open-source
// clone (Kiriki-liszt/JS_Inflator) are both GPLv3 -- their own code was read
// to understand the TECHNIQUE (an abs/sign-wrapped polynomial, and which
// numbers make it up), never copied. The A/B/C/D coefficients and the 240Hz/
// 2400Hz crossover points are being treated as facts about how the real,
// commercially-sold plugin measurably behaves (independently confirmed
// twice, from two unrelated sources) -- not as copyrightable expression --
// the same posture applies to writing this file as would apply to matching
// a competitor's published frequency-response measurement. The actual code
// below (structure, names, comments) is written fresh, not copied from
// either GPLv3 source.
//
// THE CURVE: works on abs(x), then reapplies sign(x) -- guaranteeing the
// confirmed odd-only harmonic content by construction, the same way the
// removed tanh-sum model did, but via a genuinely disclosed mechanism this
// time instead of a curve-fit. For y = |x| < 1:
//   f(y) = A*y + B*y^2 + C*y^3 - D*(y^2 - 2*y^3 + y^4)
//     A = 1.5 + curve/100
//     B = -curve/50
//     C = curve/100 - 0.5
//     D = 1/16 - curve/400 + curve^2/40000
// For 1 <= y < 2 (only reachable when Clip 0dB is off and the driven signal
// is deliberately overdriven past unity -- see processSample): f(y) = 2y -
// y^2, a downward-curving parabola peaking at y=1 -- this is exactly what
// Frindle means by "beyond 0dBr the output level in fact reduces" (checked
// directly: shape(1,curve) == 1 for every curve, and shape(2,curve) == 0,
// so driving harder in this range trades level for a self-limiting rolloff
// rather than blowing up). The two branches meet exactly at y=1 for every
// curve value -- checked algebraically (A+B+C == 1 identically) and
// numerically (continuity verified to float noise, ~1e-12, across the full
// curve range). Unlike the removed tanh-sum model, this is UNCONDITIONALLY
// bounded to exactly |shape(x,curve)| <= 1 for every x and curve -- verified
// by direct numeric sweep, not assumed.
namespace KonvexWaveshaperMath
{
    inline double shape (double x, double curve)
    {
        const double y = std::abs (x);
        const double A = 1.5 + curve / 100.0;
        const double B = -curve / 50.0;
        const double C = curve / 100.0 - 0.5;
        const double D = (1.0 / 16.0) - curve / 400.0 + (curve * curve) / 40000.0;

        double core;
        if (y < 1.0)
            core = A * y + B * y * y + C * y * y * y - D * (y * y - 2.0 * y * y * y + y * y * y * y);
        else if (y < 2.0)
            core = 2.0 * y - y * y;
        else
            core = 0.0; // never reached in practice -- processSample clamps its input to |x|<=2 before calling shape()

        return (x < 0.0 ? -1.0 : 1.0) * core;
    }

    // Signal flow matches the real Inflator's own, per the same JSFX source
    // read for the curve above: Input Gain, THEN clip to the active ceiling,
    // THEN shape/blend using that already-clipped value for both the wet and
    // the dry side of the Effect mix -- not the older approach of blending
    // first and clipping the result afterward. The ceiling itself is now a
    // sourced fact rather than an arbitrary "soft headroom" guess: Clip 0dB
    // restricts to the normal 0dBFS ceiling (Sonnox's own manual, confirmed
    // independently by others describing the real meter's behavior); with it
    // off, the real plugin allows "up to +6dBr of useable overdrive" before
    // hard clipping -- +6.02dB is exactly 20*log10(2), i.e. a linear ceiling
    // of 2.0, not the old model's unsourced 1.2.
    inline double processSample (double x, double inGainDb, double effect, double curve, bool clipTo0dB)
    {
        const double inLin = std::pow (10.0, inGainDb / 20.0);
        const double driven = x * inLin;
        const double ceiling = clipTo0dB ? 1.0 : 2.0;
        const double clipped = juce::jlimit (-ceiling, ceiling, driven);
        const double drive = effect / 100.0;
        const double wet = shape (clipped, curve);
        const double mixed = clipped * (1.0 - drive) + wet * drive;
        // Defensive only -- shape() is proven bounded to exactly |.|<=1 and
        // clipped is bounded to the ceiling by construction, so a convex
        // combination of the two can never actually reach this limit.
        return juce::jlimit (-ceiling, ceiling, mixed);
    }
}
