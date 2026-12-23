#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

using APVTS = juce::AudioProcessorValueTreeState;
static const char* bands[] = { "low", "mid", "high" };

static APVTS::ParameterLayout makeLayout()
{
    APVTS::ParameterLayout l;
    auto add = [&l](const juce::String& id, float lo, float hi, float def, float centre = 0.0f)
    {
        juce::NormalisableRange<float> r(lo, hi, 0.01f);
        if (centre > 0.0f) r.setSkewForCentre(centre);
        l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ id, 1 }, id, r, def));
    };
    add("input", -24, 24, 0);
    add("output", -24, 24, 0);
    add("mix", 0, 100, 100);
    const float lo[] = { 30, 200, 2000 }, hi[] = { 500, 5000, 18000 }, def[] = { 120, 1000, 8000 };
    for (int i = 0; i < 3; ++i)
    {
        juce::String b(bands[i]);
        add(b + "Gain", -15, 15, 0);
        add(b + "Freq", lo[i], hi[i], def[i], std::sqrt(lo[i] * hi[i]));
        add(b + "Q", 0.2f, 8.0f, 0.71f, 1.0f);
    }
    return l;
}

class Cream87 : public juce::AudioProcessor
{
public:
    Cream87() : AudioProcessor(BusesProperties()
                    .withInput("Input", juce::AudioChannelSet::stereo())
                    .withOutput("Output", juce::AudioChannelSet::stereo())) {}

    APVTS params { *this, nullptr, "params", makeLayout() };
    std::atomic<float> inLevel { 0.0f }, outLevel { 0.0f };

    void prepareToPlay(double sr, int block) override
    {
        rate = sr;
        const juce::dsp::ProcessSpec spec { sr, (juce::uint32) block, (juce::uint32) getTotalNumOutputChannels() };
        os = std::make_unique<juce::dsp::Oversampling<float>>(spec.numChannels, 2,
                 juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        os->initProcessing((size_t) block);

        // fixed "87" voicing: rumble cut, warm body, presence lift
        using C = juce::dsp::IIR::ArrayCoefficients<float>;
        *voice[0].state = C::makeHighPass(sr, 30.0f, 0.707f);
        *voice[1].state = C::makePeakFilter(sr, 180.0f, 0.7f, juce::Decibels::decibelsToGain(1.5f));
        *voice[2].state = C::makePeakFilter(sr, juce::jmin(8500.0f, (float) sr * 0.45f), 0.8f,
                                            juce::Decibels::decibelsToGain(3.0f));
        updateEq();
        for (auto& f : voice) f.prepare(spec);
        for (auto& f : eq) f.prepare(spec);

        for (auto* g : { &inGain, &outGain }) { g->setRampDurationSeconds(0.02); g->prepare(spec); }
        const float latency = os->getLatencyInSamples();
        mixer.prepare(spec);
        mixer.setWetLatency(latency);
        setLatencySamples(juce::roundToInt(latency));
    }
    void releaseResources() override {}

    bool isBusesLayoutSupported(const BusesLayout& l) const override
    {
        const auto out = l.getMainOutputChannelSet();
        return out == l.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        juce::dsp::AudioBlock<float> block(buffer);
        juce::dsp::ProcessContextReplacing<float> ctx(block);
        measure(buffer, inLevel);

        mixer.setWetMixProportion(get("mix") * 0.01f);
        mixer.pushDrySamples(block);

        inGain.setGainDecibels(get("input"));
        inGain.process(ctx);

        // tube stage: asymmetric soft clip (adds 2nd harmonic), 4x oversampled
        auto up = os->processSamplesUp(block);
        const float bias = 0.2f, offset = std::tanh(bias), norm = 1.0f - offset * offset;
        for (size_t c = 0; c < up.getNumChannels(); ++c)
        {
            auto* d = up.getChannelPointer(c);
            for (size_t i = 0; i < up.getNumSamples(); ++i)
                d[i] = (std::tanh(d[i] + bias) - offset) / norm;
        }
        os->processSamplesDown(block);

        for (auto& f : voice) f.process(ctx);
        updateEq();
        for (auto& f : eq) f.process(ctx);

        mixer.mixWetSamples(block);
        outGain.setGainDecibels(get("output"));
        outGain.process(ctx);
        measure(buffer, outLevel);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Cream 87 Preamp"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& data) override
    {
        if (auto xml = params.copyState().createXml()) copyXmlToBinary(*xml, data);
    }
    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size)) params.replaceState(juce::ValueTree::fromXml(*xml));
    }

private:
    float get(const juce::String& id) const { return params.getRawParameterValue(id)->load(); }

    static void measure(const juce::AudioBuffer<float>& b, std::atomic<float>& level)
    {
        float peak = b.getMagnitude(0, b.getNumSamples());
        level.store(juce::jmax(peak, level.load()));   // the UI reads and resets it
    }

    void updateEq()
    {
        using C = juce::dsp::IIR::ArrayCoefficients<float>;
        for (int i = 0; i < 3; ++i)
        {
            const juce::String b(bands[i]);
            const float f = juce::jmin(get(b + "Freq"), (float) rate * 0.45f), q = get(b + "Q");
            const float g = juce::Decibels::decibelsToGain(get(b + "Gain"));
            *eq[i].state = i == 0 ? C::makeLowShelf(rate, f, q, g)
                         : i == 1 ? C::makePeakFilter(rate, f, q, g)
                                  : C::makeHighShelf(rate, f, q, g);
        }
    }

    using Filter = juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>,
                                                  juce::dsp::IIR::Coefficients<float>>;
    Filter voice[3], eq[3];
    juce::dsp::Gain<float> inGain, outGain;
    juce::dsp::DryWetMixer<float> mixer { 512 };
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    double rate = 44100.0;
};

namespace theme
{
    const juce::Colour cream(0xfff3ead3), panel(0xfffbf6e8), ink(0xff3d3024), brass(0xffa8823c);
}

struct Knob : juce::Component
{
    juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    juce::Label label;
    std::unique_ptr<APVTS::SliderAttachment> link;

    void init(APVTS& p, const juce::String& id, const juce::String& text, const juce::String& unit)
    {
        label.setText(text, juce::dontSendNotification);
        label.setJustificationType(juce::Justification::centred);
        slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 80, 18);
        addAndMakeVisible(label);
        addAndMakeVisible(slider);
        link = std::make_unique<APVTS::SliderAttachment>(p, id, slider);
        slider.textFromValueFunction = [unit](double v)
        { return juce::String(v, std::abs(v) >= 100 ? 0 : 1) + unit; };
        slider.setDoubleClickReturnValue(true, p.getParameter(id)->convertFrom0to1(p.getParameter(id)->getDefaultValue()));
        slider.updateText();
    }
    void resized() override
    {
        auto r = getLocalBounds();
        label.setBounds(r.removeFromTop(18));
        slider.setBounds(r);
    }
};

struct Meter : juce::Component
{
    float db = -60.0f;
    juce::String name;
    void push(float peak)
    {
        db = juce::jmax(juce::Decibels::gainToDecibels(peak, -60.0f), db - 1.0f);
        repaint();
    }
    void paint(juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour(theme::ink);
        g.drawText(name, r.removeFromTop(20), juce::Justification::centred);
        g.drawText(juce::String(db, 1) + " dB", r.removeFromBottom(20), juce::Justification::centred);
        auto bar = r.reduced(r.getWidth() * 0.32f, 4);
        g.setColour(theme::ink.withAlpha(0.12f));
        g.fillRoundedRectangle(bar, 4);
        g.setColour(db > -1.0f ? juce::Colour(0xffb23a2a) : db > -12.0f ? theme::brass : juce::Colour(0xff6f8560));
        g.fillRoundedRectangle(bar.removeFromBottom(bar.getHeight() * juce::jlimit(0.0f, 1.0f, (db + 60) / 60)), 4);
    }
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor(Cream87& p) : AudioProcessorEditor(p), proc(p)
    {
        auto& lf = getLookAndFeel();
        lf.setColour(juce::Label::textColourId, theme::ink);
        lf.setColour(juce::Slider::textBoxTextColourId, theme::ink);
        lf.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        lf.setColour(juce::Slider::rotarySliderFillColourId, theme::brass);
        lf.setColour(juce::Slider::rotarySliderOutlineColourId, theme::ink.withAlpha(0.15f));
        lf.setColour(juce::Slider::thumbColourId, theme::ink);
        sendLookAndFeelChange();

        inMeter.name = "In";
        outMeter.name = "Out";
        addAndMakeVisible(inMeter);
        addAndMakeVisible(outMeter);

        main[0].init(p.params, "input", "Input gain", " dB");
        main[1].init(p.params, "output", "Output gain", " dB");
        main[2].init(p.params, "mix", "Mix", " %");
        for (int i = 0; i < 3; ++i)
        {
            const juce::String b(bands[i]);
            eq[i][0].init(p.params, b + "Gain", "Gain", " dB");
            eq[i][1].init(p.params, b + "Freq", "Frequency", " Hz");
            eq[i][2].init(p.params, b + "Q", "Q", "");
        }
        for (auto& k : main) addAndMakeVisible(k);
        for (auto& band : eq) for (auto& k : band) addAndMakeVisible(k);
        setSize(760, 500);
        startTimerHz(30);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::cream);
        g.setColour(theme::ink);
        g.setFont(juce::FontOptions(24.0f, juce::Font::bold));
        g.drawText("Cream 87 tube preamp", 0, 8, getWidth(), 36, juce::Justification::centred);
        const char* names[] = { "Low", "Mid", "High" };
        g.setFont(juce::FontOptions(17.0f, juce::Font::bold));
        for (int i = 0; i < 3; ++i)
        {
            juce::Rectangle<int> col(220 + i * 110, 56, 100, 428);
            g.setColour(theme::panel);
            g.fillRoundedRectangle(col.toFloat(), 10);
            g.setColour(theme::ink);
            g.drawText(names[i], col.removeFromTop(30), juce::Justification::centred);
        }
    }
    void resized() override
    {
        inMeter.setBounds(10, 56, 70, 428);
        outMeter.setBounds(680, 56, 70, 428);
        main[0].setBounds(90, 190, 120, 140);
        main[2].setBounds(555, 110, 120, 140);
        main[1].setBounds(555, 290, 120, 140);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                eq[i][j].setBounds(222 + i * 110, 90 + j * 130, 96, 120);
    }

private:
    void timerCallback() override
    {
        inMeter.push(proc.inLevel.exchange(0.0f));
        outMeter.push(proc.outLevel.exchange(0.0f));
    }
    Cream87& proc;
    Meter inMeter, outMeter;
    Knob main[3], eq[3][3];
};

juce::AudioProcessorEditor* Cream87::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Cream87(); }
