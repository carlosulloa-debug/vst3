#pragma once
#include "PluginProcessor.h"

//==============================================================================
// Estetica: gris calido, relieve suave. Plato grande = Nivel. Perillas chicas hundidas.
namespace Paleta
{
    static const juce::Colour fondo { 0xffdcdad6 };
    static const juce::Colour luz   { 0xfffbfaf8 };
    static const juce::Colour sombra{ 0xffb4b1ab };
    static const juce::Colour tinta { 0xff77736c };
}

class PolvoLook : public juce::LookAndFeel_V4
{
public:
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startA, float endA, juce::Slider&) override
    {
        using namespace juce;
        using namespace Paleta;

        auto area = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (8.0f);
        const float d  = jmin (area.getWidth(), area.getHeight());
        auto disc      = Rectangle<float> (d, d).withCentre (area.getCentre());
        const float cx = disc.getCentreX(), cy = disc.getCentreY(), r = d * 0.5f;
        const float ang = startA + pos * (endA - startA);
        const bool big  = w > 150;

        Path discPath;
        discPath.addEllipse (disc);

        auto dirX = [&] (float rad) { return cx + std::sin (ang) * rad; };
        auto dirY = [&] (float rad) { return cy - std::cos (ang) * rad; };

        if (big)
        {
            // ----- PLATO: borde elevado + fondo hundido y plano -----
            DropShadow (Colour (0x55504a40), 26, { 10, 14 }).drawForPath (g, discPath);
            DropShadow (Colour (0xccffffff), 22, { -10, -10 }).drawForPath (g, discPath);

            g.setGradientFill (ColourGradient (luz, disc.getTopLeft(), sombra, disc.getBottomRight(), false));
            g.fillEllipse (disc);

            auto well = disc.reduced (r * 0.16f);
            g.setGradientFill (ColourGradient (sombra.interpolatedWith (fondo, 0.35f), well.getTopLeft(),
                                               luz, well.getBottomRight(), false));
            g.fillEllipse (well);

            auto floorR = well.reduced (r * 0.14f);
            g.setGradientFill (ColourGradient (fondo.brighter (0.02f), floorR.getTopLeft(),
                                               fondo.darker (0.03f), floorR.getBottomRight(), false));
            g.fillEllipse (floorR);

            g.setColour (sombra.withAlpha (0.5f));
            g.drawEllipse (well, 1.0f);

            // arco de progreso en el borde + muesca
            Path arc;
            arc.addCentredArc (cx, cy, r * 0.92f, r * 0.92f, 0.0f, startA, ang, true);
            g.setColour (tinta.withAlpha (0.30f));
            g.strokePath (arc, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));

            g.setColour (tinta);
            g.drawLine (dirX (r * 0.86f), dirY (r * 0.86f), dirX (r * 0.97f), dirY (r * 0.97f), 2.5f);
        }
        else
        {
            // ----- PERILLA CHICA: pozo hundido con tapa dentro -----
            g.setGradientFill (ColourGradient (sombra, disc.getTopLeft(), luz, disc.getBottomRight(), false));
            g.fillEllipse (disc);

            auto cap = disc.reduced (r * 0.18f);
            Path capPath;
            capPath.addEllipse (cap);
            DropShadow (Colour (0x30000000), 5, { 2, 3 }).drawForPath (g, capPath);

            g.setGradientFill (ColourGradient (fondo.brighter (0.04f), cap.getTopLeft(),
                                               fondo.darker (0.04f), cap.getBottomRight(), false));
            g.fillEllipse (cap);

            g.setColour (tinta);
            g.drawLine (dirX (r * 0.28f), dirY (r * 0.28f), dirX (r * 0.62f), dirY (r * 0.62f), 2.0f);
        }
    }
};

//==============================================================================
class PolvoEditor : public juce::AudioProcessorEditor
{
public:
    explicit PolvoEditor (PolvoProcessor& p) : juce::AudioProcessorEditor (&p)
    {
        setLookAndFeel (&look);

        const char* ids[]   = { "nivel", "freq", "ancho", "calor", "polvo", "mezcla", "salida" };
        const char* names[] = { "NIVEL", "FREQ", "ANCHO", "CALOR", "POLVO", "MEZCLA", "SALIDA" };

        for (int i = 0; i < 7; ++i)
        {
            auto& k = knobs[(size_t) i];
            k.name = names[i];
            k.s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            k.s.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                     juce::MathConstants<float>::pi * 2.8f, true);
            k.s.setPopupDisplayEnabled (true, true, this);
            addAndMakeVisible (k.s);
            k.att = std::make_unique<Att> (p.apvts, ids[i], k.s);
        }

        setSize (540, 330);
    }

    ~PolvoEditor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        using namespace Paleta;
        g.setGradientFill (juce::ColourGradient (fondo.brighter (0.03f), 0, 0,
                                                 fondo.darker (0.04f), (float) getWidth(), (float) getHeight(), false));
        g.fillAll();

        g.setColour (tinta.withAlpha (0.85f));
        g.setFont (juce::Font (juce::FontOptions (10.5f)));
        for (auto& k : knobs)
        {
            auto b = k.s.getBounds();
            g.drawText (k.name, b.getX(), b.getBottom() - 2, b.getWidth(), 14, juce::Justification::centred);
        }
    }

    void resized() override
    {
        knobs[0].s.setBounds (24, 20, 280, 280);           // plato

        for (int i = 1; i < 7; ++i)                         // 2 columnas x 3 filas
        {
            const int idx = i - 1, col = idx % 2, row = idx / 2;
            knobs[(size_t) i].s.setBounds (330 + col * 95 + 12, 32 + row * 92, 70, 70);
        }
    }

private:
    using Att = juce::AudioProcessorValueTreeState::SliderAttachment;

    struct Knob
    {
        juce::Slider s;
        juce::String name;
        std::unique_ptr<Att> att;   // se destruye antes que el slider
    };

    PolvoLook look;
    std::array<Knob, 7> knobs;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PolvoEditor)
};
