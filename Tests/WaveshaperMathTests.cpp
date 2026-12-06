// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

// Regression suite for the pure math in Source/WaveshaperMath.h. Originally
// ported 1:1 from the mockup's JS; that mockup code and every earlier round
// of tanh-sum curve-fitting this file went through are gone from history --
// WaveshaperMath.h now implements a sourced formula (Paul Frindle's own
// description of the real Inflator plus two independent community
// derivations landing on the same numbers, see that file's header comment),
// so these tests pin down THAT formula's exact values instead of a fit.
#include "../Source/WaveshaperMath.h"
#include <cstdio>
#include <cmath>

using namespace KonvexWaveshaperMath;

static int checks = 0;
static int failures = 0;

#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { ++failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::abs((double)(a) - (double)(b)) < (eps))

static void testShapeAtCurveMinus50()
{
    CHECK_NEAR(shape (0.05, -50.0), 0.05181093750000001, 1e-9);
    CHECK_NEAR(shape (0.5, -50.0), 0.609375, 1e-9);
    CHECK_NEAR(shape (1.0, -50.0), 1.0, 1e-12);
    CHECK_NEAR(shape (0.0, -50.0), 0.0, 1e-12);
}

static void testShapeAtCurveZero()
{
    CHECK_NEAR(shape (0.05, 0.0), 0.07479648437500001, 1e-9);
    CHECK_NEAR(shape (0.5, 0.0), 0.68359375, 1e-9);
    CHECK_NEAR(shape (1.0, 0.0), 1.0, 1e-12);
    CHECK_NEAR(shape (0.0, 0.0), 0.0, 1e-12);
}

static void testShapeAtCurvePlus50()
{
    CHECK_NEAR(shape (0.05, 50.0), 0.0975, 1e-9);
    CHECK_NEAR(shape (0.5, 50.0), 0.75, 1e-9);
    CHECK_NEAR(shape (1.0, 50.0), 1.0, 1e-12);
    CHECK_NEAR(shape (0.0, 50.0), 0.0, 1e-12);
}

// The 1<=y<2 branch (2y-y^2, only reachable when Clip 0dB is off and the
// driven signal is deliberately pushed past unity) has NO curve dependence
// at all -- checked here across three very different curve settings landing
// on identical values, exactly as WaveshaperMath.h's derivation predicts.
static void testOverdriveBranchIsCurveIndependent()
{
    for (double curve : { -50.0, -8.0, 0.0, 25.0, 50.0 })
    {
        CHECK_NEAR(shape (1.3, curve), 0.9099999999999999, 1e-9);
        CHECK_NEAR(shape (1.5, curve), 0.75, 1e-9);
        CHECK_NEAR(shape (1.8, curve), 0.3599999999999999, 1e-9);
        CHECK_NEAR(shape (2.0, curve), 0.0, 1e-9);
    }
}

static void testShapeNoDcOffset()
{
    // shape(0, curve) must be exactly 0 for any curve -- no term has a
    // constant component, so silence in must stay silence out.
    for (double curve = -50.0; curve <= 50.0; curve += 5.0)
        CHECK_NEAR(shape (0.0, curve), 0.0, 1e-12);
}

static void testShapeAtUnityIsAlwaysExactlyOne()
{
    // Direct algebraic consequence of the formula (A+B+C == 1 identically,
    // and 2*1-1^2 == 1), checked numerically across the full curve range --
    // this is the exact point the two branches meet, and it's also where
    // Frindle's "beyond 0dBr the output level in fact reduces" starts: shape
    // peaks at exactly 1.0 here for every curve, then declines for y>1.
    for (double curve = -50.0; curve <= 50.0; curve += 1.0)
        CHECK_NEAR(shape (1.0, curve), 1.0, 1e-9);
}

static void testBranchesAreContinuousAtTheBoundary()
{
    // The two curve branches (cubic-quartic below y=1, parabolic above) must
    // meet exactly, not just approximately -- any real gap here would be an
    // audible click/discontinuity in the transfer curve.
    for (double curve = -50.0; curve <= 50.0; curve += 1.0)
    {
        const double left = shape (0.999999, curve);
        const double right = shape (1.000001, curve);
        CHECK_NEAR(left, right, 1e-5);
    }
}

static void testProcessSampleEffectZeroIsClippedPassthrough()
{
    // Effect=0 means drive=0, so mixed = clipped exactly -- Effect controls
    // how much of the SHAPED signal you hear, and at 0 none of it should
    // reach the output regardless of curve. Amplitudes here stay safely
    // under both ceilings (1.0/2.0) so clipped == x exactly.
    for (double curve : { -50.0, -10.0, 0.0, 25.0, 50.0 })
        for (double x : { -0.9, -0.3, 0.0, 0.3, 0.9 })
            for (bool clipOn : { false, true })
                CHECK_NEAR(processSample (x, 0.0, 0.0, curve, clipOn), x, 1e-9);
}

static void testProcessSampleEffectFullIsShapedOutput()
{
    // Effect=100 means drive=1, so mixed = wet exactly (fully shaped, no dry
    // blend) -- amplitudes here stay under both ceilings so clipped == x.
    for (double curve : { -50.0, 0.0, 50.0 })
        for (double x : { -0.5, 0.2, 0.7 })
            for (bool clipOn : { false, true })
                CHECK_NEAR(processSample (x, 0.0, 100.0, curve, clipOn), shape (x, curve), 1e-9);
}

static void testInputGainScalesBeforeShaping()
{
    // +20dB input gain -> 10x linear scaling of x before anything else
    // happens. At Effect=0 (pure clipped-passthrough) this is directly
    // observable, as long as the driven result stays under the ceiling.
    CHECK_NEAR(processSample (0.05, 20.0, 0.0, 0.0, false), 0.5, 1e-6);
    CHECK_NEAR(processSample (0.0, 20.0, 0.0, 0.0, false), 0.0, 1e-9);
    CHECK_NEAR(processSample (0.3, 0.0, 0.0, 0.0, false), 0.3, 1e-9);
}

static void testClipCeiling()
{
    // The real, sourced ceilings: Clip 0dB restricts to the normal digital
    // maximum (+-1.0); off, the real plugin allows "up to +6dBr of useable
    // overdrive" per Sonnox/Frindle -- +6.02dB is exactly 20*log10(2), a
    // linear ceiling of 2.0 (not the old model's unsourced 1.2). Effect=0
    // isolates the clip logic from the shaper's own output entirely (see
    // testProcessSampleEffectZeroIsClippedPassthrough) -- a large +60dB
    // input gain drives +-1 well past either ceiling regardless of curve.
    CHECK_NEAR(processSample (1.0, 60.0, 0.0, 50.0, false), 2.0, 1e-9);
    CHECK_NEAR(processSample (-1.0, 60.0, 0.0, 50.0, false), -2.0, 1e-9);
    CHECK_NEAR(processSample (1.0, 60.0, 0.0, 50.0, true), 1.0, 1e-9);
    CHECK_NEAR(processSample (-1.0, 60.0, 0.0, 50.0, true), -1.0, 1e-9);
}

static void testShapeIsOddSymmetric()
{
    // shape(-x, curve) must exactly mirror -shape(x, curve) for every curve
    // -- guaranteed by construction (the sign(x) wrapper around a function
    // of |x|), matching the real plugin's confirmed odd-only harmonic
    // content (Frindle: "the harmonic distortion is entirely odd-order").
    for (double curve : { -50.0, -25.0, 0.0, 25.0, 50.0 })
        for (double x : { 0.1, 0.5, 1.0, 1.5, 2.0, 10.0 })
            CHECK_NEAR(shape (-x, curve), -shape (x, curve), 1e-12);
}

static void testShapeIsSmoothAndFiniteEverywhere()
{
    // General smoothness/finiteness regression across the full curve and
    // amplitude range -- no pole, no NaN, no sample-to-sample jump larger
    // than a real transfer curve should ever produce.
    for (double curve = -50.0; curve <= 50.0; curve += 1.0)
    {
        double prev = shape (-3.0, curve);
        CHECK (std::isfinite (prev));
        for (double x = -3.0 + 0.01; x <= 3.0; x += 0.01)
        {
            const double y = shape (x, curve);
            CHECK (std::isfinite (y));
            CHECK (std::abs (y - prev) < 0.05);
            prev = y;
        }
    }
}

static void testShapeIsUnconditionallyBoundedToOne()
{
    // Proven property of the formula, not a fit that happens to stay under a
    // cap: |shape(x,curve)| <= 1 for every x and every curve. Swept well
    // past the |x|>=2 region (where shape() itself is defined as exactly 0,
    // never reached in practice since processSample clamps its input first).
    for (double curve = -50.0; curve <= 50.0; curve += 1.0)
        for (double x = -5.0; x <= 5.0; x += 0.05)
            CHECK (std::abs (shape (x, curve)) <= 1.0 + 1e-9);
}

static void testAlwaysFiniteAndBounded()
{
    // Sweep a wide range of every parameter and confirm the output never
    // goes non-finite and never exceeds whichever ceiling is currently
    // active -- this is the property real-time audio code can least afford
    // to violate.
    for (double x = -3.0; x <= 3.0; x += 0.2)
        for (double inGain = -24.0; inGain <= 24.0; inGain += 12.0)
            for (double effect = 0.0; effect <= 100.0; effect += 25.0)
                for (double curve = -50.0; curve <= 50.0; curve += 10.0)
                    for (bool clipOn : { false, true })
                    {
                        const double y = processSample (x, inGain, effect, curve, clipOn);
                        CHECK (std::isfinite (y));
                        const double ceiling = clipOn ? 1.0 : 2.0;
                        CHECK (y >= -ceiling - 1e-9 && y <= ceiling + 1e-9);
                    }
}

int main()
{
    testShapeAtCurveMinus50();
    testShapeAtCurveZero();
    testShapeAtCurvePlus50();
    testOverdriveBranchIsCurveIndependent();
    testShapeNoDcOffset();
    testShapeAtUnityIsAlwaysExactlyOne();
    testBranchesAreContinuousAtTheBoundary();
    testProcessSampleEffectZeroIsClippedPassthrough();
    testProcessSampleEffectFullIsShapedOutput();
    testInputGainScalesBeforeShaping();
    testClipCeiling();
    testShapeIsOddSymmetric();
    testShapeIsSmoothAndFiniteEverywhere();
    testShapeIsUnconditionallyBoundedToOne();
    testAlwaysFiniteAndBounded();

    std::printf ("%d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
