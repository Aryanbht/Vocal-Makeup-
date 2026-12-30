#include "CompGraphComponent.h"
#include <cmath>

namespace ui
{
    namespace
    {
        const juce::Colour kPlotBg       { 0xFF0A0D14 };
        const juce::Colour kGridLine     { 0xFF171D2A };
        const juce::Colour kBorderColour { 0xFF23293A };
        const juce::Colour kTextMuted    { 0xFF6B7794 };
        const juce::Colour kInFill       { 0x28B4C2DC };
        const juce::Colour kInLine       { 0x88B4C2DC };
        const juce::Colour kOutLine      { 0xFF00E5FF };
        const juce::Colour kGrLine       { 0xFFFFB800 };
        const juce::Colour kGrFill       { 0x35FFB800 };
        const juce::Colour kThreshLine   { 0xCC00F5A0 };
        const juce::Colour kUnityLine    { 0x3CB4C2DC };
    }

    CompGraphComponent::CompGraphComponent (std::atomic<float>& inAtom,
                                            std::atomic<float>& grAtom)
        : inPeakDbAtom (inAtom),
          grDbAtom (grAtom)
    {
        inHistoryDb.fill (kMinDb);
        outHistoryDb.fill (kMinDb);
        grHistoryDb.fill (0.0f);
        startTimerHz (30);
    }

    CompGraphComponent::~CompGraphComponent()
    {
        stopTimer();
    }

    void CompGraphComponent::setCompState (float newThresholdDb, float newRatio, bool newBypassed) noexcept
    {
        thresholdDb = juce::jlimit (kMinDb, kMaxDb, newThresholdDb);
        ratio       = juce::jlimit (2.0f, 4.0f, newRatio);
        bypassed    = newBypassed;
    }

    float CompGraphComponent::computeOutputDb (float inputDb) const noexcept
    {
        if (bypassed)
            return inputDb;

        const float halfKnee = kSoftKneeDb * 0.5f;
        const float diff     = inputDb - thresholdDb;
        const float slope    = 1.0f - (1.0f / ratio);

        float gr = 0.0f;
        if (diff > -halfKnee)
        {
            if (diff < halfKnee)
            {
                const float x = diff + halfKnee;
                gr = slope * (x * x) / (2.0f * kSoftKneeDb);
            }
            else
            {
                gr = slope * diff;
            }
        }

        return inputDb - gr;
    }

    void CompGraphComponent::timerCallback()
    {
        // Consume max-held peak & GR since last UI frame so fast transients are never missed.
        const float polledIn = inPeakDbAtom.exchange (-96.0f, std::memory_order_relaxed);
        const float polledGr = grDbAtom.exchange (0.0f, std::memory_order_relaxed);

        const float safeIn = juce::jlimit (kMinDb, kMaxDb, polledIn);
        const float safeGr = bypassed ? 0.0f : juce::jlimit (0.0f, 24.0f, polledGr);
        const float outDb  = juce::jlimit (kMinDb, kMaxDb, safeIn - safeGr);

        currentInDb = (safeIn > currentInDb) ? safeIn : currentInDb * 0.85f + safeIn * 0.15f;
        currentGrDb = (safeGr > currentGrDb) ? safeGr : currentGrDb * 0.85f;

        inHistoryDb[static_cast<size_t> (writeIndex)]  = safeIn;
        outHistoryDb[static_cast<size_t> (writeIndex)] = outDb;
        grHistoryDb[static_cast<size_t> (writeIndex)]  = safeGr;
        writeIndex = (writeIndex + 1) % kHistorySize;

        if (isVisible())
            repaint();
    }

    void CompGraphComponent::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (kPlotBg);
        g.fillRoundedRectangle (bounds, 8.0f);

        auto content = bounds.reduced (12.0f, 12.0f);
        content.removeFromTop (14.0f); // space for top-left tab switcher

        const float slopeW = juce::jlimit (140.0f, 210.0f, content.getHeight() * 1.05f);
        auto slopeArea = content.removeFromRight (slopeW).reduced (4.0f, 4.0f);
        content.removeFromRight (14.0f);
        auto timeArea = content.withTrimmedLeft (26.0f).withTrimmedBottom (10.0f);

        auto dbToY = [] (float db, juce::Rectangle<float> r)
        {
            const float norm = juce::jlimit (0.0f, 1.0f, (db - kMinDb) / (kMaxDb - kMinDb));
            return r.getBottom() - norm * r.getHeight();
        };

        // ---------- LEFT: Scrolling Peak + GR History ----------
        g.setFont (juce::FontOptions (10.0f));
        for (float db : { 0.0f, -12.0f, -24.0f, -36.0f, -48.0f })
        {
            const float y = dbToY (db, timeArea);
            g.setColour (kGridLine);
            g.drawHorizontalLine (static_cast<int> (y), timeArea.getX(), timeArea.getRight());
            g.setColour (kTextMuted);
            g.drawText (juce::String (static_cast<int> (db)),
                        juce::Rectangle<float> (bounds.getX() + 4.0f, y - 6.0f, 28.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }

        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (timeArea.toNearestInt());

            juce::Path inFill, inLine, outLine, grFill, grLine;
            const float stepX = timeArea.getWidth() / static_cast<float> (kHistorySize - 1);

            for (int i = 0; i < kHistorySize; ++i)
            {
                const int idx = (writeIndex + i) % kHistorySize;
                const float x = timeArea.getX() + static_cast<float> (i) * stepX;

                const float yIn  = dbToY (inHistoryDb[static_cast<size_t> (idx)], timeArea);
                const float yOut = dbToY (outHistoryDb[static_cast<size_t> (idx)], timeArea);
                const float grVal = grHistoryDb[static_cast<size_t> (idx)];
                // Scale GR 0 -> 18 dB across top-to-half-height-ish (downward from 0 dB)
                const float yGr  = timeArea.getY()
                                 + juce::jlimit (0.0f, 1.0f, grVal / 24.0f) * timeArea.getHeight();

                if (i == 0)
                {
                    inFill.startNewSubPath (x, timeArea.getBottom());
                    inFill.lineTo (x, yIn);
                    inLine.startNewSubPath (x, yIn);
                    outLine.startNewSubPath (x, yOut);

                    grFill.startNewSubPath (x, timeArea.getY());
                    grFill.lineTo (x, yGr);
                    grLine.startNewSubPath (x, yGr);
                }
                else
                {
                    inFill.lineTo (x, yIn);
                    inLine.lineTo (x, yIn);
                    outLine.lineTo (x, yOut);

                    grFill.lineTo (x, yGr);
                    grLine.lineTo (x, yGr);
                }
            }

            inFill.lineTo (timeArea.getRight(), timeArea.getBottom());
            inFill.closeSubPath();
            grFill.lineTo (timeArea.getRight(), timeArea.getY());
            grFill.closeSubPath();

            g.setColour (kInFill);
            g.fillPath (inFill);
            g.setColour (kInLine);
            g.strokePath (inLine, juce::PathStrokeType (1.0f));

            g.setColour (kOutLine);
            g.strokePath (outLine, juce::PathStrokeType (1.5f));

            g.setColour (kGrFill);
            g.fillPath (grFill);
            g.setColour (kGrLine);
            g.strokePath (grLine, juce::PathStrokeType (1.7f));

            // Threshold dashed line
            const float threshY = dbToY (thresholdDb, timeArea);
            g.setColour (kThreshLine);
            const float dashes[2] = { 5.0f, 4.0f };
            g.drawDashedLine (juce::Line<float> (timeArea.getX(), threshY, timeArea.getRight(), threshY),
                              dashes, 2, 1.3f);
        }

        // Legend
        auto leg = juce::Rectangle<float> (timeArea.getRight() - 190.0f, timeArea.getY() + 2.0f, 186.0f, 14.0f);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.setColour (kInLine);
        g.drawText ("IN", leg.removeFromLeft (28.0f), juce::Justification::centredLeft, false);
        g.setColour (kOutLine);
        g.drawText ("OUT", leg.removeFromLeft (36.0f), juce::Justification::centredLeft, false);
        g.setColour (kGrLine);
        g.drawText ("GR", leg.removeFromLeft (30.0f), juce::Justification::centredLeft, false);
        g.setColour (kThreshLine);
        g.drawText ("THRESH " + juce::String (thresholdDb, 1) + " dB", leg, juce::Justification::centredLeft, false);

        g.setColour (kBorderColour);
        g.drawRect (timeArea, 1.0f);

        // ---------- RIGHT: Soft-Knee Slope / Transfer Curve ----------
        g.setColour (kPlotBg.brighter (0.04f));
        g.fillRoundedRectangle (slopeArea, 4.0f);

        for (float db : { -12.0f, -24.0f, -36.0f })
        {
            const float norm = (db - kMinDb) / (kMaxDb - kMinDb);
            const float x = slopeArea.getX() + norm * slopeArea.getWidth();
            const float y = slopeArea.getBottom() - norm * slopeArea.getHeight();
            g.setColour (kGridLine);
            g.drawVerticalLine (static_cast<int> (x), slopeArea.getY(), slopeArea.getBottom());
            g.drawHorizontalLine (static_cast<int> (y), slopeArea.getX(), slopeArea.getRight());
        }

        // Unity 1:1 line
        g.setColour (kUnityLine);
        g.drawLine (slopeArea.getX(), slopeArea.getBottom(), slopeArea.getRight(), slopeArea.getY(), 1.0f);

        // Transfer curve
        juce::Path curve;
        constexpr int kCurveSteps = 80;
        for (int i = 0; i <= kCurveSteps; ++i)
        {
            const float norm = static_cast<float> (i) / static_cast<float> (kCurveSteps);
            const float inDb = kMinDb + norm * (kMaxDb - kMinDb);
            const float outDb = computeOutputDb (inDb);
            const float outNorm = juce::jlimit (0.0f, 1.0f, (outDb - kMinDb) / (kMaxDb - kMinDb));

            const float x = slopeArea.getX() + norm * slopeArea.getWidth();
            const float y = slopeArea.getBottom() - outNorm * slopeArea.getHeight();

            if (i == 0)
                curve.startNewSubPath (x, y);
            else
                curve.lineTo (x, y);
        }

        g.setColour (bypassed ? kInLine : kOutLine);
        g.strokePath (curve, juce::PathStrokeType (2.0f));

        // Live operating-point dot riding the knee
        const float dotInNorm  = juce::jlimit (0.0f, 1.0f, (currentInDb - kMinDb) / (kMaxDb - kMinDb));
        const float dotOutDb   = computeOutputDb (currentInDb);
        const float dotOutNorm = juce::jlimit (0.0f, 1.0f, (dotOutDb - kMinDb) / (kMaxDb - kMinDb));
        const float dotX = slopeArea.getX() + dotInNorm * slopeArea.getWidth();
        const float dotY = slopeArea.getBottom() - dotOutNorm * slopeArea.getHeight();

        g.setColour (currentGrDb > 0.2f ? kGrLine : kOutLine);
        g.fillEllipse (dotX - 4.5f, dotY - 4.5f, 9.0f, 9.0f);

        g.setColour (kTextMuted);
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText ("KNEE " + juce::String (ratio, 1) + ":1",
                    slopeArea.reduced (6.0f, 4.0f).withHeight (14.0f),
                    juce::Justification::centredLeft, false);

        g.setColour (kBorderColour);
        g.drawRoundedRectangle (slopeArea, 4.0f, 1.0f);

        // Outer frame
        g.setColour (kBorderColour);
        g.drawRoundedRectangle (bounds, 8.0f, 1.0f);
    }
}
