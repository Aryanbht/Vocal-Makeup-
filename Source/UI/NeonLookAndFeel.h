#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace ui
{
    /**
        Modern Gen-Z digital cyber-studio LookAndFeel:
        - Deep obsidian glass surfaces with crisp neon borders
        - Cyan (#00E5FF) -> Violet (#9B5CFF) gradient rotary arcs & sliders
        - Glowing LED pill toggles instead of classic checkboxes
        - Sleek pill buttons & dark machined dropdown menus
    */
    class NeonLookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        static inline const juce::Colour kBg           { 0xFF08090D };
        static inline const juce::Colour kBgGlow       { 0xFF131126 };
        static inline const juce::Colour kCard         { 0xFF10131C };
        static inline const juce::Colour kCardInner    { 0xFF0B0E15 };
        static inline const juce::Colour kBorder       { 0xFF23293A };
        static inline const juce::Colour kTextPrimary  { 0xFFF2F6FF };
        static inline const juce::Colour kTextMuted    { 0xFF8390AD };
        static inline const juce::Colour kCyan         { 0xFF00E5FF };
        static inline const juce::Colour kViolet       { 0xFF9B5CFF };
        static inline const juce::Colour kMint         { 0xFF00F5A0 };
        static inline const juce::Colour kAmber        { 0xFFFFB800 };
        static inline const juce::Colour kCoral        { 0xFFFF4D6D };

        NeonLookAndFeel()
        {
            setColour (juce::PopupMenu::backgroundColourId,           kCard);
            setColour (juce::PopupMenu::textColourId,                 kTextPrimary);
            setColour (juce::PopupMenu::highlightedBackgroundColourId, kViolet.withAlpha (0.45f));
            setColour (juce::PopupMenu::highlightedTextColourId,      kTextPrimary);
            setColour (juce::AlertWindow::backgroundColourId,         kCard);
            setColour (juce::AlertWindow::textColourId,               kTextPrimary);
            setColour (juce::AlertWindow::outlineColourId,            kCyan.withAlpha (0.5f));
        }

        void drawRotarySlider (juce::Graphics& g,
                               int x, int y, int width, int height,
                               float sliderPos,
                               float rotaryStartAngle,
                               float rotaryEndAngle,
                               juce::Slider& slider) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (3.0f);
            const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
            const auto centre  = bounds.getCentre();
            const float angle  = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);
            const float arcR   = radius - 2.5f;
            const float thick  = juce::jlimit (2.5f, 4.2f, radius * 0.14f);

            // Background track arc
            juce::Path bgArc;
            bgArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
            g.setColour (kBorder.brighter (0.1f));
            g.strokePath (bgArc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Active glowing gradient arc (Cyan -> Violet)
            if (sliderPos > 0.005f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);

                // Subtle outer neon bloom
                g.setColour (kCyan.withAlpha (0.20f));
                g.strokePath (valArc, juce::PathStrokeType (thick + 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                juce::ColourGradient grad (kCyan,   centre.x - arcR, centre.y + arcR,
                                           kViolet, centre.x + arcR, centre.y - arcR, false);
                g.setGradientFill (grad);
                g.strokePath (valArc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Inner dark machined dial cap
            const float capR = arcR - thick - 2.5f;
            if (capR > 4.0f)
            {
                juce::ColourGradient capGrad (juce::Colour (0xFF1A2030), centre.x, centre.y - capR,
                                              juce::Colour (0xFF0B0D14), centre.x, centre.y + capR, false);
                g.setGradientFill (capGrad);
                g.fillEllipse (centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f);

                g.setColour (kBorder.brighter (0.2f));
                g.drawEllipse (centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f, 1.0f);

                // Glowing pointer dot
                const float dotDist = capR * 0.66f;
                const float dx = centre.x + std::sin (angle) * dotDist;
                const float dy = centre.y - std::cos (angle) * dotDist;
                g.setColour (slider.isEnabled() ? kCyan : kTextMuted);
                g.fillEllipse (dx - 2.4f, dy - 2.4f, 4.8f, 4.8f);
            }
        }

        void drawLinearSlider (juce::Graphics& g,
                               int x, int y, int width, int height,
                               float sliderPos, float /*minSliderPos*/, float /*maxSliderPos*/,
                               juce::Slider::SliderStyle /*style*/,
                               juce::Slider& /*slider*/) override
        {
            const float cy = static_cast<float> (y) + static_cast<float> (height) * 0.5f;
            const float trackH = 5.0f;
            const auto track = juce::Rectangle<float> (static_cast<float> (x) + 4.0f, cy - trackH * 0.5f,
                                                       static_cast<float> (width) - 8.0f, trackH);

            g.setColour (kCardInner);
            g.fillRoundedRectangle (track, trackH * 0.5f);
            g.setColour (kBorder);
            g.drawRoundedRectangle (track, trackH * 0.5f, 1.0f);

            const float fillW = juce::jlimit (0.0f, track.getWidth(), sliderPos - track.getX());
            if (fillW > 1.0f)
            {
                const auto fill = track.withWidth (fillW);
                juce::ColourGradient grad (kCyan, fill.getX(), cy, kViolet, fill.getRight(), cy, false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (fill, trackH * 0.5f);
            }

            // Glowing circular thumb
            const float tx = juce::jlimit (track.getX(), track.getRight(), sliderPos);
            g.setColour (kCyan.withAlpha (0.28f));
            g.fillEllipse (tx - 9.0f, cy - 9.0f, 18.0f, 18.0f);
            g.setColour (kTextPrimary);
            g.fillEllipse (tx - 5.5f, cy - 5.5f, 11.0f, 11.0f);
            g.setColour (kCyan);
            g.drawEllipse (tx - 5.5f, cy - 5.5f, 11.0f, 11.0f, 1.4f);
        }

        void drawToggleButton (juce::Graphics& g,
                               juce::ToggleButton& button,
                               bool shouldDrawButtonAsHighlighted,
                               bool /*shouldDrawButtonAsDown*/) override
        {
            const auto bounds = button.getLocalBounds().toFloat();
            const bool on = button.getToggleState();

            // Modern LED pill switch
            const float pillW = 26.0f;
            const float pillH = 14.0f;
            const auto pill = juce::Rectangle<float> (bounds.getX() + 2.0f,
                                                      bounds.getCentreY() - pillH * 0.5f,
                                                      pillW, pillH);

            g.setColour (on ? kCyan.withAlpha (0.22f) : kCardInner);
            g.fillRoundedRectangle (pill, pillH * 0.5f);
            g.setColour (on ? kCyan : (shouldDrawButtonAsHighlighted ? kTextMuted : kBorder));
            g.drawRoundedRectangle (pill, pillH * 0.5f, 1.0f);

            const float knobD = 8.0f;
            const float kx = on ? (pill.getRight() - knobD - 3.0f) : (pill.getX() + 3.0f);
            g.setColour (on ? kCyan : kTextMuted);
            g.fillEllipse (kx, pill.getCentreY() - knobD * 0.5f, knobD, knobD);

            g.setColour (button.findColour (juce::ToggleButton::textColourId));
            g.setFont (juce::FontOptions (10.5f, on ? juce::Font::bold : juce::Font::plain));
            g.drawText (button.getButtonText(),
                        bounds.withTrimmedLeft (pillW + 7.0f),
                        juce::Justification::centredLeft, true);
        }

        void drawButtonBackground (juce::Graphics& g,
                                   juce::Button& button,
                                   const juce::Colour& backgroundColour,
                                   bool shouldDrawButtonAsHighlighted,
                                   bool shouldDrawButtonAsDown) override
        {
            const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
            const bool toggled = button.getToggleState();

            if (button.getButtonText() == "LEARN" || button.getButtonText() == "STOP & APPLY")
            {
                const bool recording = (button.getButtonText() == "STOP & APPLY");
                juce::ColourGradient grad = recording
                    ? juce::ColourGradient (kAmber, bounds.getX(), bounds.getY(),
                                            kCoral, bounds.getRight(), bounds.getBottom(), false)
                    : juce::ColourGradient (kCyan, bounds.getX(), bounds.getY(),
                                            kViolet, bounds.getRight(), bounds.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (bounds, 6.0f);
                return;
            }

            auto col = toggled ? button.findColour (juce::TextButton::buttonOnColourId) : backgroundColour;
            if (shouldDrawButtonAsDown)
                col = col.brighter (0.14f);
            else if (shouldDrawButtonAsHighlighted)
                col = col.brighter (0.07f);

            g.setColour (col);
            g.fillRoundedRectangle (bounds, 6.0f);
            g.setColour (toggled ? kCyan.withAlpha (0.6f) : kBorder);
            g.drawRoundedRectangle (bounds, 6.0f, 1.0f);
        }

        void drawComboBox (juce::Graphics& g, int width, int height, bool /*isButtonDown*/,
                           int /*buttonX*/, int /*buttonY*/, int /*buttonW*/, int /*buttonH*/,
                           juce::ComboBox& box) override
        {
            const auto bounds = juce::Rectangle<int> (0, 0, width, height).toFloat().reduced (0.5f);
            g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
            g.fillRoundedRectangle (bounds, 6.0f);
            g.setColour (box.findColour (juce::ComboBox::outlineColourId));
            g.drawRoundedRectangle (bounds, 6.0f, 1.0f);

            // Minimal chevron
            juce::Path arrow;
            const float cx = bounds.getRight() - 11.0f;
            const float cy = bounds.getCentreY();
            arrow.startNewSubPath (cx - 3.5f, cy - 1.5f);
            arrow.lineTo (cx, cy + 2.0f);
            arrow.lineTo (cx + 3.5f, cy - 1.5f);
            g.setColour (kCyan.withAlpha (0.85f));
            g.strokePath (arrow, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    };
}
