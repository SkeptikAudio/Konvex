// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

// End-to-end smoke test of the REAL plugin editor: the real KonvexEditor, the real
// WebView2, the GUI served from the copy embedded in the binary (BinaryData) --
// exactly the path a customer's copy takes. Everything else in Tests/ tests the
// DSP or the page in isolation; this is the only test that proves the shipped
// GUI actually loads inside the plugin, talks to it, and fits the window the
// plugin gives it.
//
// Passes when the page has loaded, run its JavaScript and reported its size to
// the native side (the same call that sizes the host window), and the live page
// then fits its window exactly. In a RELEASE build it also requires that the GUI
// came from the embedded copy, not from disk.
//
// Exit codes: 0 pass, 1 fail, 77 skipped (WebView2 runtime not installed).
// Needs an interactive desktop session; do not run while a DAW has Konvex open
// (they would share WebView2's profile folder).
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/GuiScaleSetting.h"
#include <cstdio>

static void pump (int milliseconds)
{
    const auto start = juce::Time::getMillisecondCounter();
    while (juce::Time::getMillisecondCounter() - start < (juce::uint32) milliseconds)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    // Settings go to a temporary folder: never read or change the user's own GUI size.
    const auto settingsDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getNonexistentChildFile ("konvex-smoke-settings", {});
    skeptik::guiscale::folderOverride() = settingsDir;

    KonvexProcessor proc;
    proc.setPlayConfigDetails (2, 2, 44100.0, 512);
    proc.prepareToPlay (44100.0, 512);

    std::unique_ptr<juce::AudioProcessorEditor> base (proc.createEditor());
    auto* editor = dynamic_cast<KonvexEditor*> (base.get());
    if (editor == nullptr) { std::printf ("FAIL: createEditor() did not return a KonvexEditor\n"); return 1; }

    if (! editor->isWebViewAvailable())
    {
        std::printf ("SKIP: Microsoft Edge WebView2 Runtime is not installed\n");
        return 77;
    }

    editor->addToDesktop (0);
    editor->setVisible (true);
    const int initialW = editor->getWidth(), initialH = editor->getHeight();

    const auto start = juce::Time::getMillisecondCounter();
    while (! editor->hasReceivedSizeReport() && juce::Time::getMillisecondCounter() - start < 30000)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);

    int failures = 0;
    auto check = [&] (bool ok, const char* what) { std::printf ("%s %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failures; };

    check (editor->hasReceivedSizeReport(), "page loaded, ran its JS and reported its size to the plugin");
   #if ! JUCE_DEBUG
    check (editor->usesEmbeddedUi(), "release build serves the GUI from the embedded copy (not from disk)");
   #endif

    // Let a couple of seconds of state-sync traffic (the 30 Hz timer, the page's
    // initial state push) and the window resize run, to catch crashes/hangs in
    // the live bridge.
    pump (2500);

    check (editor->getWidth() > 0 && editor->getHeight() > 0, "editor has a real size after correction");
    std::printf ("editor size: %dx%d (started at %dx%d)\n", editor->getWidth(), editor->getHeight(), initialW, initialH);

    // Ask the LIVE page how it fits the window it was given: layout size, drawn
    // size, the fit scale factor and the viewport. In the real WebView2 the window
    // must end up sized so the GUI fits exactly (scale 1, nothing cropped).
    juce::String fitJson;
    editor->evaluateScriptForTest (
        "(function(){var p=document.getElementById('plugin'),r=p.getBoundingClientRect();"
        "return JSON.stringify({lw:p.offsetWidth,lh:p.offsetHeight,dw:r.width,dh:r.height,"
        "vw:innerWidth,vh:innerHeight,fit:fitScale,dpr:devicePixelRatio,"
        "ov:getComputedStyle(document.body).overflow,ver:KONVEX_VERSION});})()",
        [&fitJson] (juce::String s) { fitJson = s; });
    const auto evalStart = juce::Time::getMillisecondCounter();
    while (fitJson.isEmpty() && juce::Time::getMillisecondCounter() - evalStart < 5000)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);

    check (fitJson.isNotEmpty() && fitJson != "ERROR", "can query the live page");
    if (fitJson.isNotEmpty() && fitJson != "ERROR")
    {
        std::printf ("live page: %s\n", fitJson.toRawUTF8());
        const auto v = juce::JSON::parse (fitJson);
        const double dw = v["dw"], dh = v["dh"], vw = v["vw"], vh = v["vh"], fit = v["fit"];
        check (dw <= vw + 0.5 && dh <= vh + 0.5, "GUI is fully inside the window (nothing cropped)");
        check (fit > 0.995, "GUI drawn at natural scale (window matches the GUI)");
        check (vw - dw <= 4.0 && vh - dh <= 6.0, "no dead space around the GUI");
        check (v["ov"].toString() == "hidden", "page cannot show a scrollbar");
        check (v["ver"].toString() != "%%KONVEX_VERSION%%", "version token was replaced when the page was served");
    }

    // --- GUI scale (Settings menu) -----------------------------------------------------------
    // The page asks (applyScale -> native setScale), the plugin resizes its REAL window, and the
    // page must then fill that window exactly at that scale. Runs through every menu step in the
    // real WebView2, ending back at 100% (which must restore the original window size).
    auto runScript = [&] (const juce::String& script)
    {
        bool done = false;
        editor->evaluateScriptForTest (script, [&done] (juce::String) { done = true; });
        const auto t0 = juce::Time::getMillisecondCounter();
        while (! done && juce::Time::getMillisecondCounter() - t0 < 5000)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
    };
    auto queryFit = [&]() -> juce::var
    {
        juce::String json;
        editor->evaluateScriptForTest (
            "(function(){var p=document.getElementById('plugin'),r=p.getBoundingClientRect();"
            "return JSON.stringify({vw:innerWidth,vh:innerHeight,fit:fitScale,right:r.right,bottom:r.bottom});})()",
            [&json] (juce::String r) { json = r; });
        const auto t0 = juce::Time::getMillisecondCounter();
        while (json.isEmpty() && juce::Time::getMillisecondCounter() - t0 < 5000)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        return juce::JSON::parse (json);
    };

    const int baseW = editor->getWidth(), baseH = editor->getHeight();   // natural (100%) window size
    for (int pct : { 150, 75, 125, 100 })
    {
        runScript ("applyScale(" + juce::String (pct) + ")");
        pump (1500);
        const auto v = queryFit();
        const double vw = v["vw"], vh = v["vh"], right = v["right"], bottom = v["bottom"], fit = v["fit"];
        const juce::String tag (juce::String (pct) + "%: ");
        std::printf ("scale %d%%: window %dx%d, page viewport %.0fx%.0f, drawn to %.1fx%.1f, fit %.4f\n",
                     pct, editor->getWidth(), editor->getHeight(), vw, vh, right, bottom, fit);
        check (std::abs (editor->getWidth()  - std::ceil (baseW * pct / 100.0)) <= 1
            && std::abs (editor->getHeight() - std::ceil (baseH * pct / 100.0)) <= 1,
               (tag + "the real window was resized to the chosen scale").toRawUTF8());
        check (right <= vw + 0.5 && bottom <= vh + 0.5, (tag + "GUI fits the resized window (nothing cropped)").toRawUTF8());
        check (fit >= pct / 100.0 * 0.995 && fit <= pct / 100.0 * 1.001, (tag + "GUI is drawn at the chosen scale").toRawUTF8());
    }
    check (editor->getWidth() == baseW && editor->getHeight() == baseH, "back at 100%: window is exactly its original size");

    // The GUI size is remembered: pick 150%, close the plugin window, open a new
    // one. It must come back at 150%, window and page.
    {
        runScript ("applyScale(150)");
        pump (1500);
        editor->setVisible (false);
        base.reset();

        base.reset (proc.createEditor());
        editor = dynamic_cast<KonvexEditor*> (base.get());
        check (editor->getWidth() > baseW * 1.45, "reopened window starts at the remembered 150%");
        editor->addToDesktop (0);
        editor->setVisible (true);
        const auto t0 = juce::Time::getMillisecondCounter();
        while (! editor->hasReceivedSizeReport() && juce::Time::getMillisecondCounter() - t0 < 30000)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        pump (1500);
        const auto v = queryFit();
        const double vw = v["vw"], vh = v["vh"], right = v["right"], bottom = v["bottom"], fit = v["fit"];
        std::printf ("reopened: window %dx%d, page viewport %.0fx%.0f, drawn to %.1fx%.1f, fit %.4f\n",
                     editor->getWidth(), editor->getHeight(), vw, vh, right, bottom, fit);
        check (fit > 1.49 && fit < 1.502, "reopened GUI is drawn at 150%");
        check (right <= vw + 0.5 && bottom <= vh + 0.5, "reopened GUI fits its window (nothing cropped)");
        skeptik::guiscale::settingsFile ("Konvex").replaceWithText ("not xml");
        check (skeptik::guiscale::load ("Konvex") == 100.0, "damaged settings file falls back to 100%");
    }

    editor->setVisible (false);
    base.reset();
    settingsDir.deleteRecursively();
    std::printf (failures == 0 ? "ALL PASS\n" : "FAILURES: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
