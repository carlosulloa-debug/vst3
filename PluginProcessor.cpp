#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

//==============================================================================
AudioProcessorValueTreeState::ParameterLayout PolvoProcessor::createLayout()
{
    using FA = AudioParameterFloatAttributes;
    auto pct = [] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; };

    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    // Nivel: cuanta saturacion (el plato grande)
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "nivel", 1 }, "Nivel",
        NormalisableRange<float> (0.0f, 1.0f), 0.35f, FA().withStringFromValueFunction (pct)));

    // Freq: centro de la zona donde actua el efecto
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "freq", 1 }, "Frecuencia",
        NormalisableRange<float> (40.0f, 16000.0f, 0.0f, 0.3f), 900.0f,
        FA().withStringFromValueFunction ([] (float v, int)
        {
            return v >= 1000.0f ? String (v / 1000.0f, 2) + " kHz" : String (roundToInt (v)) + " Hz";
        })));

    // Ancho: 0 = banda estrecha, 1 = muy ancha
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "ancho", 1 }, "Ancho",
        NormalisableRange<float> (0.0f, 1.0f), 0.6f, FA().withStringFromValueFunction (pct)));

    // Calor: bias asimetrico + realce de graves + techo suave en agudos
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "calor", 1 }, "Calor",
        NormalisableRange<float> (0.0f, 1.0f), 0.4f, FA().withStringFromValueFunction (pct)));

    // Polvo: crujidos y velo de ruido que viven dentro del sonido
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "polvo", 1 }, "Polvo",
        NormalisableRange<float> (0.0f, 1.0f), 0.25f, FA().withStringFromValueFunction (pct)));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "mezcla", 1 }, "Mezcla",
        NormalisableRange<float> (0.0f, 1.0f), 1.0f, FA().withStringFromValueFunction (pct)));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "salida", 1 }, "Salida",
        NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f,
        FA().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));

    return { p.begin(), p.end() };
}

//==============================================================================
PolvoProcessor::PolvoProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  AudioChannelSet::stereo(), true)
                        .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    pNivel  = apvts.getRawParameterValue ("nivel");
    pFreq   = apvts.getRawParameterValue ("freq");
    pAncho  = apvts.getRawParameterValue ("ancho");
    pCalor  = apvts.getRawParameterValue ("calor");
    pPolvo  = apvts.getRawParameterValue ("polvo");
    pMezcla = apvts.getRawParameterValue ("mezcla");
    pSalida = apvts.getRawParameterValue ("salida");
}

bool PolvoProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    auto out = l.getMainOutputChannelSet();
    return (out == AudioChannelSet::mono() || out == AudioChannelSet::stereo())
           && out == l.getMainInputChannelSet();
}

void PolvoProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    const float fs = (float) sr;
    auto onePole = [fs] (float hz) { return 1.0f - std::exp (-MathConstants<float>::twoPi * hz / fs); };

    envA   = 1.0f - std::exp (-1.0f / (0.003f * fs));   // ataque del seguidor
    envR   = 1.0f - std::exp (-1.0f / (0.200f * fs));   // release
    aPopA  = onePole (5000.0f);                          // el "toc" del crujido
    aPopB  = onePole (400.0f);
    aLow   = onePole (180.0f);                           // zona del realce calido
    aHiss  = onePole (6000.0f);

    sNivel.reset (sr, 0.03);  sNivel.setCurrentAndTargetValue (pNivel->load());
    sCalor.reset (sr, 0.03);  sCalor.setCurrentAndTargetValue (pCalor->load());
    sPolvo.reset (sr, 0.03);  sPolvo.setCurrentAndTargetValue (pPolvo->load());
    sMezcla.reset (sr, 0.03); sMezcla.setCurrentAndTargetValue (pMezcla->load());
    sSalida.reset (sr, 0.03); sSalida.setCurrentAndTargetValue (pSalida->load());

    for (int c = 0; c < 2; ++c)
    {
        chans[c] = {};
        chans[c].rng = 0x9E3779B9u * (uint32_t) (c + 1);
        chans[c].ph2 = 0.37f * (float) c;
    }
}

//==============================================================================
// Integral de tanh (para anti-aliasing ADAA de primer orden): log(cosh(x))
static inline float logCosh (float x) noexcept
{
    const float a = std::abs (x);
    return a + std::log1p (std::exp (-2.0f * a)) - 0.6931472f;
}

static inline float tanhAdaa (float x, float& xPrev) noexcept
{
    const float d = x - xPrev;
    float y;
    if (std::abs (d) < 1.0e-4f)
        y = std::tanh (0.5f * (x + xPrev));
    else
        y = (logCosh (x) - logCosh (xPrev)) / d;
    xPrev = x;
    return y;
}

void PolvoProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;

    const int nCh = jmin (buffer.getNumChannels(), 2);
    const int n   = buffer.getNumSamples();
    const float fs = (float) sr;

    // --- filtro de banda (Cytomic SVF) ---
    const float freq = jlimit (20.0f, 0.45f * fs, pFreq->load());
    const float Q    = 0.3f * std::pow (12.0f, 1.0f - pAncho->load());   // ancho 1 -> Q 0.3 ; ancho 0 -> Q 3.6
    const float k    = 1.0f / Q;
    const float g    = std::tan (MathConstants<float>::pi * freq / fs);
    const float a1   = 1.0f / (1.0f + g * (g + k));
    const float a2   = g * a1;
    const float a3   = g * a2;

    sNivel.setTargetValue  (pNivel->load());
    sCalor.setTargetValue  (pCalor->load());
    sPolvo.setTargetValue  (pPolvo->load());
    sMezcla.setTargetValue (pMezcla->load());
    sSalida.setTargetValue (pSalida->load());

    float* data[2] = { buffer.getWritePointer (0), nCh > 1 ? buffer.getWritePointer (1) : nullptr };

    for (int i = 0; i < n; ++i)
    {
        const float nivel = sNivel.getNextValue();
        const float calor = sCalor.getNextValue();
        const float polvo = sPolvo.getNextValue();
        const float mezcla = sMezcla.getNextValue();
        const float outG  = Decibels::decibelsToGain (sSalida.getNextValue());

        const float drive = 1.0f + nivel * 8.0f;
        const float comp  = 1.0f / std::pow (drive, 0.6f);
        const float fcHi  = 18000.0f - calor * 10000.0f;                 // techo suave de agudos
        const float aHi   = 1.0f - std::exp (-MathConstants<float>::twoPi * jmin (fcHi, 0.45f * fs) / fs);

        for (int ch = 0; ch < nCh; ++ch)
        {
            auto& c = chans[ch];
            const float x = data[ch][i];

            // 1) separar la banda donde actua el efecto
            const float v3 = x - c.ic2;
            const float v1 = a1 * c.ic1 + a2 * v3;
            const float v2 = c.ic2 + a2 * c.ic1 + a3 * v3;
            c.ic1 = 2.0f * v1 - c.ic1;
            c.ic2 = 2.0f * v2 - c.ic2;
            const float bp   = k * v1;
            const float rest = x - bp;

            // 2) seguidor de nivel: el polvo solo respira cuando hay sonido
            const float ax = std::abs (x);
            c.env += (ax - c.env) * (ax > c.env ? envA : envR);
            const float lvl = jmin (1.0f, c.env * 4.0f);

            // 3) polvo: crujidos aleatorios + velo de ruido, ligados al nivel
            float imp = 0.0f;
            if (polvo > 0.0001f)
            {
                const float rate = polvo * (4.0f + 50.0f * polvo);            // eventos por segundo
                if (c.rnd() < rate * (0.2f + lvl) / fs)
                {
                    const float r = c.rnd();
                    imp = (c.rnd() < 0.5f ? -1.0f : 1.0f) * (0.3f + 0.7f * r * r);
                }
            }
            c.lpA += aPopA * (imp - c.lpA);
            c.lpB += aPopB * (imp - c.lpB);
            const float click = (c.lpA - c.lpB) * 6.0f * polvo * (0.2f + lvl);

            c.hiss += aHiss * ((c.rnd() * 2.0f - 1.0f) - c.hiss);
            const float veil = c.hiss * 0.004f * polvo * lvl;

            const float band = bp + click + veil;

            // 4) saturacion analogica: tanh asimetrico + deriva lenta del bias
            c.ph1 += (0.31f + 0.07f * (float) ch) / fs;  if (c.ph1 > 1.0f) c.ph1 -= 1.0f;
            c.ph2 += (1.13f - 0.11f * (float) ch) / fs;  if (c.ph2 > 1.0f) c.ph2 -= 1.0f;
            const float drift = 0.6f * std::sin (MathConstants<float>::twoPi * c.ph1)
                              + 0.4f * std::sin (MathConstants<float>::twoPi * c.ph2);
            const float bias = calor * 0.3f + drift * 0.08f * nivel;

            float y = tanhAdaa (band * drive + bias, c.xPrev) * comp;

            // quitar DC creado por el bias
            const float yd = y - c.dcX + 0.995f * c.dcY;
            c.dcX = y;  c.dcY = yd;
            y = yd;

            // 5) calidez: realce suave de graves + agudos redondeados
            c.lpLow += aLow * (y - c.lpLow);
            y += calor * 0.5f * c.lpLow;
            c.lpHigh += aHi * (y - c.lpHigh);
            y = c.lpHigh;

            // 6) recomponer, mezcla y salida
            const float wet = rest + y;
            data[ch][i] = (x * (1.0f - mezcla) + wet * mezcla) * outG;
        }
    }
}

//==============================================================================
AudioProcessorEditor* PolvoProcessor::createEditor() { return new PolvoEditor (*this); }

void PolvoProcessor::getStateInformation (MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void PolvoProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (ValueTree::fromXml (*xml));
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PolvoProcessor(); }
