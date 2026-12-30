#include "SpectrumAnalyzerComponent.h"
#include <algorithm>
#include <cmath>

namespace ui
{
    namespace
    {
        const juce::Colour kPlotBg        { 0xFF0A0D14 };
        const juce::Colour kGridLine      { 0xFF171D2A };
        const juce::Colour kBorderColour  { 0xFF23293A };
        const juce::Colour kTextMuted     { 0xFF6B7794 };
        const juce::Colour kBeforeCurve   { 0x88B4C2DC };
        const juce::Colour kAfterCurve    { 0xFF00E5FF };
        const juce::Colour kAfterFill     { 0x2800E5FF };
        const juce::Colour kCutMarker     { 0xDDFFB800 };
        const juce::Colour kCutShade      { 0x1AFFB800 };
    }

    SpectrumAnalyzerComponent::SpectrumAnalyzerComponent (analysis::LockFreeAudioFifo& pre,
                                                          analysis::LockFreeAudioFifo& post)
        : preFifo (pre),
          postFifo (post)
    {
        preState.smoothedDb.fill (kMinDb);
        postState.smoothedDb.fill (kMinDb);
        startTimerHz (30);
    }

    SpectrumAnalyzerComponent::~SpectrumAnalyzerComponent()
    {
        stopTimer();
    }

    void SpectrumAnalyzerComponent::setSampleRate (double newSampleRate) noexcept
    {
        if (newSampleRate > 0.0)
            sampleRate = newSampleRate;
    }

    void SpectrumAnalyzerComponent::setHighPassOverlay (bool active, float cutoffHz, bool is24dB) noexcept
    {
        hpActive   = active;
        hpCutoffHz = juce::jlimit (kMinFreqHz, kMaxFreqHz, cutoffHz);
        hpIs24dB   = is24dB;
    }

    void SpectrumAnalyzerComponent::setDynamicEqOverlay (bool active,
                                                         float newMudFreqHz, float newMudCutDb,
                                                         float newBoxFreqHz, float newBoxCutDb) noexcept
    {
        dynEqActive = active;
        mudFreqHz   = juce::jlimit (200.0f, 350.0f, newMudFreqHz);
        mudCutDb    = juce::jlimit (0.0f, 6.0f, newMudCutDb);
        boxFreqHz   = juce::jlimit (350.0f, 600.0f, newBoxFreqHz);
        boxCutDb    = juce::jlimit (0.0f, 6.0f, newBoxCutDb);
    }

    void SpectrumAnalyzerComponent::setResonanceOverlay (bool active,
                                                         const std::array<float, kResBands>& curveDb) noexcept
    {
        resActive = active;
        for (size_t i = 0; i < kResBands; ++i)
        {
            const float target = curveDb[i];
            if (target > resCurveDb[i])
                resCurveDb[i] = resCurveDb[i] + 0.5f * (target - resCurveDb[i]);
            else
                resCurveDb[i] = resCurveDb[i] * 0.85f;
        }
    }

    void SpectrumAnalyzerComponent::timerCallback()
    {
        drainAndProcess (preFifo,  preState);
        drainAndProcess (postFifo, postState);
        repaint();
    }

    void SpectrumAnalyzerComponent::drainAndProcess (analysis::LockFreeAudioFifo& fifo,
                                                     StreamState& state)
    {
        const int available = fifo.getNumReady();
        if (available <= 0)
            return;

        const int toRead = juce::jmin (available, kFftSize);
        // If far behind, read the newest chunk by draining in blocks.
        int remaining = available;
        while (remaining > kFftSize)
        {
            const int skipped = fifo.pop (state.pullScratch.data(), kFftSize);
            if (skipped <= 0)
                break;
            remaining -= skipped;
        }

        const int numRead = fifo.pop (state.pullScratch.data(), juce::jmin (remaining, toRead));
        if (numRead <= 0)
            return;

        if (numRead >= kFftSize)
        {
            std::copy_n (state.pullScratch.data() + (numRead - kFftSize), kFftSize, state.rolling.data());
        }
        else
        {
            const int keep = kFftSize - numRead;
            std::move (state.rolling.begin() + numRead, state.rolling.end(), state.rolling.begin());
            std::copy_n (state.pullScratch.data(), numRead, state.rolling.begin() + keep);
        }

        computeSpectrum (state);
    }

    void SpectrumAnalyzerComponent::computeSpectrum (StreamState& state)
    {
        state.fftData.fill (0.0f);
        std::copy_n (state.rolling.data(), kFftSize, state.fftData.data());

        window.multiplyWithWindowingTable (state.fftData.data(), kFftSize);
        forwardFFT.performFrequencyOnlyForwardTransform (state.fftData.data());

        // Coherent gain compensation for Hann window (~0.5) and N/2 FFT scaling.
        const float normFactor = 2.0f / (static_cast<float> (kFftSize) * 0.5f);

        for (int bin = 0; bin < kNumBins; ++bin)
        {
            const float mag = state.fftData[static_cast<size_t> (bin)] * normFactor;
            const float db  = juce::jlimit (kMinDb, kMaxDb,
                                            juce::Decibels::gainToDecibels (mag, kMinDb));

            // Fast attack, smooth visual decay.
            float& smoothed = state.smoothedDb[static_cast<size_t> (bin)];
            if (db > smoothed)
                smoothed = smoothed + 0.55f * (db - smoothed);
            else
                smoothed = smoothed + 0.16f * (db - smoothed);
        }
    }

    float SpectrumAnalyzerComponent::freqToX (float freqHz, juce::Rectangle<float> plotArea) const noexcept
    {
        const float safeFreq = juce::jlimit (kMinFreqHz, kMaxFreqHz, freqHz);
        const float norm = std::log (safeFreq / kMinFreqHz) / std::log (kMaxFreqHz / kMinFreqHz);
        return plotArea.getX() + norm * plotArea.getWidth();
    }

    float SpectrumAnalyzerComponent::dbToY (float db, juce::Rectangle<float> plotArea) const noexcept
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (db - kMinDb) / (kMaxDb - kMinDb));
        return plotArea.getBottom() - norm * plotArea.getHeight();
    }

    juce::Path SpectrumAnalyzerComponent::buildCurvePath (const std::array<float, kNumBins>& binsDb,
                                                          juce::Rectangle<float> plotArea,
                                                          bool closeForFill) const
    {
        juce::Path path;
        const float binHz = static_cast<float> (sampleRate) / static_cast<float> (kFftSize);

        bool started = false;
        const int numSteps = juce::jmax (120, static_cast<int> (plotArea.getWidth()));

        for (int i = 0; i <= numSteps; ++i)
        {
            const float normX = static_cast<float> (i) / static_cast<float> (numSteps);
            const float freq  = kMinFreqHz * std::pow (kMaxFreqHz / kMinFreqHz, normX);
            const float binF  = juce::jlimit (1.0f, static_cast<float> (kNumBins - 2), freq / binHz);
            const int   b0    = static_cast<int> (binF);
            const float frac  = binF - static_cast<float> (b0);

            const float db = binsDb[static_cast<size_t> (b0)] * (1.0f - frac)
                           + binsDb[static_cast<size_t> (b0 + 1)] * frac;

            const float x = plotArea.getX() + normX * plotArea.getWidth();
            const float y = dbToY (db, plotArea);

            if (! started)
            {
                if (closeForFill)
                {
                    path.startNewSubPath (x, plotArea.getBottom());
                    path.lineTo (x, y);
                }
                else
                {
                    path.startNewSubPath (x, y);
                }
                started = true;
            }
            else
            {
                path.lineTo (x, y);
            }
        }

        if (closeForFill && started)
        {
            path.lineTo (plotArea.getRight(), plotArea.getBottom());
            path.closeSubPath();
        }

        return path;
    }

    void SpectrumAnalyzerComponent::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (kPlotBg);
        g.fillRoundedRectangle (bounds, 8.0f);

        const auto plotArea = bounds.reduced (34.0f, 18.0f).withTrimmedTop (10.0f).withTrimmedBottom (10.0f);

        // Horizontal dB grid
        g.setFont (juce::FontOptions (10.5f));
        for (float db : { -12.0f, -24.0f, -36.0f, -48.0f, -60.0f })
        {
            const float y = dbToY (db, plotArea);
            g.setColour (kGridLine);
            g.drawHorizontalLine (static_cast<int> (y), plotArea.getX(), plotArea.getRight());
            g.setColour (kTextMuted);
            g.drawText (juce::String (static_cast<int> (db)),
                        juce::Rectangle<float> (bounds.getX() + 2.0f, y - 7.0f, 28.0f, 14.0f),
                        juce::Justification::centredRight, false);
        }

        // Vertical frequency grid
        constexpr std::pair<float, const char*> kFreqTicks[] = {
            { 50.0f, "50" }, { 100.0f, "100" }, { 200.0f, "200" }, { 500.0f, "500" },
            { 1000.0f, "1k" }, { 2000.0f, "2k" }, { 5000.0f, "5k" },
            { 10000.0f, "10k" }, { 20000.0f, "20k" }
        };

        for (const auto& tick : kFreqTicks)
        {
            const float x = freqToX (tick.first, plotArea);
            g.setColour (kGridLine);
            g.drawVerticalLine (static_cast<int> (x), plotArea.getY(), plotArea.getBottom());
            g.setColour (kTextMuted);
            g.drawText (tick.second,
                        juce::Rectangle<float> (x - 18.0f, plotArea.getBottom() + 4.0f, 36.0f, 14.0f),
                        juce::Justification::centred, false);
        }

        // Clip curves strictly inside plot area
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (plotArea.toNearestInt());

            // Highlight High-Pass cut zone
            if (hpActive)
            {
                const float hpX = freqToX (hpCutoffHz, plotArea);
                g.setColour (kCutShade);
                g.fillRect (plotArea.withRight (hpX));

                g.setColour (kCutMarker);
                const float dashes[2] = { 4.0f, 4.0f };
                g.drawDashedLine (juce::Line<float> (hpX, plotArea.getY(), hpX, plotArea.getBottom()),
                                  dashes, 2, 1.4f);

                g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
                g.drawText ("HP " + juce::String (static_cast<int> (std::round (hpCutoffHz))) + " Hz ("
                                + (hpIs24dB ? "24" : "12") + ")",
                            juce::Rectangle<float> (hpX + 5.0f, plotArea.getY() + 18.0f, 92.0f, 15.0f),
                            juce::Justification::centredLeft, false);
            }

            // Highlight live Dynamic EQ cuts (Mud & Boxiness)
            if (dynEqActive)
            {
                auto drawCutDip = [&] (float freqHz, float cutDb, juce::Colour col, const juce::String& name)
                {
                    const float cx = freqToX (freqHz, plotArea);
                    const float dipDepth = (cutDb / 6.0f) * (plotArea.getHeight() * 0.28f);
                    const float halfWidthPx = 28.0f;

                    juce::Path dip;
                    dip.startNewSubPath (cx - halfWidthPx, plotArea.getY());
                    dip.quadraticTo (cx, plotArea.getY() + dipDepth * 1.9f,
                                     cx + halfWidthPx, plotArea.getY());

                    g.setColour (col.withAlpha (0.22f));
                    g.fillPath (dip);
                    g.setColour (col.withAlpha (0.85f));
                    g.strokePath (dip, juce::PathStrokeType (1.5f));

                    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                    g.drawText (name + " -" + juce::String (cutDb, 1),
                                juce::Rectangle<float> (cx - 34.0f, plotArea.getY() + dipDepth + 3.0f, 68.0f, 13.0f),
                                juce::Justification::centred, false);
                };

                drawCutDip (mudFreqHz, mudCutDb, juce::Colour (0xFFC084FC), "MUD");
                drawCutDip (boxFreqHz, boxCutDb, juce::Colour (0xFF2DD4BF), "BOX");
            }

            // Highlight live STFT Resonance Suppressor cuts (300-5500 Hz)
            if (resActive)
            {
                constexpr float kResMinHz = 300.0f;
                constexpr float kResMaxHz = 5500.0f;
                juce::Path resFill, resLine;
                const float maxDipPx = plotArea.getHeight() * 0.42f;
                float peakCutDb = 0.0f;
                float peakCutX  = 0.0f;

                for (int b = 0; b < kResBands; ++b)
                {
                    const float t = (static_cast<float> (b) + 0.5f) / static_cast<float> (kResBands);
                    const float freq = kResMinHz * std::pow (kResMaxHz / kResMinHz, t);
                    const float x = freqToX (freq, plotArea);
                    const float cutDb = juce::jlimit (0.0f, 6.0f, resCurveDb[static_cast<size_t> (b)]);
                    const float y = plotArea.getY() + (cutDb / 6.0f) * maxDipPx;

                    if (cutDb > peakCutDb)
                    {
                        peakCutDb = cutDb;
                        peakCutX  = x;
                    }

                    if (b == 0)
                    {
                        resFill.startNewSubPath (x, plotArea.getY());
                        resFill.lineTo (x, y);
                        resLine.startNewSubPath (x, y);
                    }
                    else
                    {
                        resFill.lineTo (x, y);
                        resLine.lineTo (x, y);
                    }
                }

                resFill.lineTo (freqToX (kResMaxHz, plotArea), plotArea.getY());
                resFill.closeSubPath();

                const juce::Colour kResCol { 0xFFFF6B6B };
                g.setColour (kResCol.withAlpha (0.24f));
                g.fillPath (resFill);
                g.setColour (kResCol.withAlpha (0.90f));
                g.strokePath (resLine, juce::PathStrokeType (1.5f));

                if (peakCutDb >= 0.3f)
                {
                    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                    g.drawText ("RES -" + juce::String (peakCutDb, 1),
                                juce::Rectangle<float> (peakCutX - 30.0f, plotArea.getY() + (peakCutDb / 6.0f) * maxDipPx + 2.0f, 60.0f, 13.0f),
                                juce::Justification::centred, false);
                }
            }

            // Before curve (input)
            const auto beforePath = buildCurvePath (preState.smoothedDb, plotArea, false);
            g.setColour (kBeforeCurve);
            g.strokePath (beforePath, juce::PathStrokeType (1.4f));

            // After curve (output) with subtle fill
            const auto afterFill = buildCurvePath (postState.smoothedDb, plotArea, true);
            g.setColour (kAfterFill);
            g.fillPath (afterFill);

            const auto afterLine = buildCurvePath (postState.smoothedDb, plotArea, false);
            g.setColour (kAfterCurve);
            g.strokePath (afterLine, juce::PathStrokeType (1.9f));
        }

        // Legend (top-right inside plot)
        auto legendArea = juce::Rectangle<float> (plotArea.getRight() - 140.0f, plotArea.getY() + 4.0f, 134.0f, 18.0f);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.setColour (kBeforeCurve);
        g.drawText ("--- Before", legendArea.removeFromLeft (68.0f), juce::Justification::centredRight, false);
        g.setColour (kAfterCurve);
        g.drawText ("--- After", legendArea, juce::Justification::centredRight, false);

        // Outer border
        g.setColour (kBorderColour);
        g.drawRoundedRectangle (bounds, 8.0f, 1.0f);
    }
}
