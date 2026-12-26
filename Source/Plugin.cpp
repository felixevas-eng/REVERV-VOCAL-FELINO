#include <juce_audio_utils/juce_audio_utils.h>
#include "Reverb.h"
#include "BinaryData.h"
using namespace juce;
using APVTS = AudioProcessorValueTreeState;

struct Preset { const char* name; int mode; float pre, decay, mix, width, cut; };
static const Preset presets[] {
 {"Vocal Hall Studio",1,20,2.5f,40,100,120}, {"Vocal Plate",2,15,1.8f,30,100,180},
 {"Vocal Room",0,8,0.8f,25,90,120},          {"Vocal Warm",1,25,2.2f,30,90,80},
 {"Vocal Bright",2,30,1.6f,28,120,300},      {"Vocal Deep",1,45,4.5f,35,110,100},
 {"Vocal Air",2,55,2.8f,22,150,450},         {"Vocal Space",1,80,6.0f,38,170,200},
 {"Vocal Modern",2,70,1.4f,20,130,250},      {"Vocal Professional",0,25,1.2f,22,100,180},
 {"Vocal Concert",1,35,3.8f,35,140,150},     {"Vocal Premium",2,40,2.3f,27,125,200} };
static const char* ids[] { "pre", "decay", "mix", "width", "cut", "out" };

class Felino : public AudioProcessor {
public:
    APVTS apvts { *this, nullptr, "FELINO", layout() };
    std::atomic<float> level { 0 };
    Felino() : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo()).withOutput ("Out", AudioChannelSet::stereo())) {}

    static APVTS::ParameterLayout layout() {
        APVTS::ParameterLayout l;
        auto add = [&] (const char* id, const char* name, float lo, float hi, float def, float skewMid) {
            NormalisableRange<float> r (lo, hi, 0.1f); if (skewMid != 0) r.setSkewForCentre (skewMid);
            l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def)); };
        add ("pre", "Pre-Delay", 0, 200, 20, 50);  add ("decay", "Decay", 0.2f, 10, 2.5f, 2.5f);
        add ("mix", "Mix", 0, 100, 40, 0);         add ("width", "Width", 0, 200, 100, 0);
        add ("cut", "Low Cut", 20, 1000, 120, 150); add ("out", "Output", -24, 12, 0, 0);
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Room", "Hall", "Plate", "Spring", "Reverse" }, 1));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "on", 1 }, "On", true));
        return l;
    }
    float get (const char* id) const { return apvts.getRawParameterValue (id)->load(); }
    void set (const char* id, float v) {
        auto* p = apvts.getParameter (id);
        p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (v)); p->endChangeGesture();
    }
    int presetIndex() const { return apvts.state.getProperty ("preset", 0); }
    String presetName() const { return apvts.state.getProperty ("name", presets[0].name); }
    void loadPreset (int i) {
        i = (i + numElementsInArray (presets)) % numElementsInArray (presets);
        auto& p = presets[i];
        const float v[] { p.pre, p.decay, p.mix, p.width, p.cut };
        for (int k = 0; k < 5; ++k) set (ids[k], v[k]);
        set ("mode", (float) p.mode);
        apvts.state.setProperty ("preset", i, nullptr); apvts.state.setProperty ("name", p.name, nullptr);
    }

    void prepareToPlay (double sr, int block) override {
        reverb.prepare (sr);
        for (auto& l : pre) l.prepare ((int) (0.21 * sr));
        hp.prepare ({ sr, (uint32) block, 2 }); hp.setType (dsp::StateVariableTPTFilterType::highpass);
        for (int k = 0; k < 6; ++k) { sm[k].reset (sr, k == 0 ? 0.2 : 0.05); sm[k].setCurrentAndTargetValue (get (ids[k])); }
        onSm.reset (sr, 0.03); onSm.setCurrentAndTargetValue (get ("on"));
        fade.reset (sr, 0.02); fade.setCurrentAndTargetValue (1);
        mode = (int) get ("mode"); reverb.setMode (mode);
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override {
        const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
        return out == AudioChannelSet::stereo() && (in == out || in == AudioChannelSet::mono());
    }
    void processBlock (AudioBuffer<float>& buf, MidiBuffer&) override {
        ScopedNoDenormals noDenormals;
        for (int k = 0; k < 6; ++k) sm[k].setTargetValue (get (ids[k]));
        onSm.setTargetValue (get ("on"));
        const int want = (int) get ("mode");
        if (want != mode) {                       // cambio de modo sin chasquidos
            fade.setTargetValue (0);
            if (fade.getCurrentValue() <= 0.0001f) { mode = want; reverb.setMode (mode); reverb.reset(); fade.setTargetValue (1); }
        } else fade.setTargetValue (1);

        auto* L = buf.getWritePointer (0); auto* R = buf.getWritePointer (1);
        const bool mono = getMainBusNumInputChannels() == 1;
        const float sr = (float) getSampleRate();
        float peak = 0;
        for (int n = 0; n < buf.getNumSamples(); ++n) {
            float v[6]; for (int k = 0; k < 6; ++k) v[k] = sm[k].getNextValue();
            const float dry[2] { L[n], mono ? L[n] : R[n] };
            hp.setCutoffFrequency (jmin (v[4], sr * 0.45f));
            float x[2];
            for (int c = 0; c < 2; ++c) {
                pre[c].push (hp.processSample (c, dry[c]));
                x[c] = pre[c].read (1.f + v[0] * 0.001f * sr);
            }
            float wl, wr; reverb.process (x[0], x[1], v[1], wl, wr);
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * v[3] * 0.01f, f = fade.getNextValue();
            wl = (mid + side) * f; wr = (mid - side) * f;
            const float a = v[2] * 0.01f * MathConstants<float>::halfPi, on = onSm.getNextValue();
            const float g = Decibels::decibelsToGain (v[5]);
            const float yl = (dry[0] * std::cos (a) + wl * std::sin (a)) * g;
            const float yr = (dry[1] * std::cos (a) + wr * std::sin (a)) * g;
            L[n] = dry[0] + on * (yl - dry[0]); R[n] = dry[1] + on * (yr - dry[1]);
            peak = jmax (peak, std::abs (L[n]), std::abs (R[n]));
        }
        level.store (peak);
    }
    void getStateInformation (MemoryBlock& m) override { if (auto x = apvts.copyState().createXml()) copyXmlToBinary (*x, m); }
    void setStateInformation (const void* d, int n) override {
        if (auto x = getXmlFromBinary (d, n)) if (x->hasTagName ("FELINO")) apvts.replaceState (ValueTree::fromXml (*x));
    }
    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "Reverv Vocal Felino"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 10.2; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
private:
    FelinoVerb reverb; Retardo pre[2]; dsp::StateVariableTPTFilter<float> hp;
    SmoothedValue<float> sm[6], onSm, fade; int mode = 1;
};

// Perilla: el metal viene del fondo; aquí se dibujan el arco azul y el indicador
struct Knob : Slider {
    float ring, cap;
    Knob (float r, float c) : ring (r), cap (c) {
        setSliderStyle (RotaryHorizontalVerticalDrag); setTextBoxStyle (NoTextBox, true, 0, 0);
    }
    void paint (Graphics& g) override {
        const float cx = getWidth() * 0.5f, cy = getHeight() * 0.5f, a0 = -2.36f, a1 = 2.36f;
        const float a = a0 + (a1 - a0) * (float) valueToProportionOfLength (getValue());
        auto arc = [&] (float to, Colour c, float w) {
            Path p; p.addCentredArc (cx, cy, ring, ring, 0, a0, to, true);
            g.setColour (c); g.strokePath (p, PathStrokeType (w, PathStrokeType::curved, PathStrokeType::rounded)); };
        arc (a1, Colour (0xff0b1016), 13); arc (a, Colour (0x5500a2ff), 17); arc (a, Colour (0xff12a8ff), 9);
        g.setColour (Colour (0xffe8eef2));
        g.drawLine (Line<float> (Point<float> (cx, cy).getPointOnCircumference (cap * 0.55f, a), Point<float> (cx, cy).getPointOnCircumference (cap * 0.95f, a)), 5);
    }
};

class Editor : public AudioProcessorEditor, private Timer {
    // Todo se dibuja en coordenadas de la imagen (1536 x 1024) y luego se escala
    struct Panel : Component {
        Felino& p; Image bg = ImageCache::getFromMemory (BinaryData::fondo_png, BinaryData::fondo_pngSize);
        float meter = 0;
        const Rectangle<int> modes[5] { {706,267,145,85}, {864,267,145,85}, {1023,267,143,85}, {1180,267,143,85}, {1338,267,148,85} };
        const Rectangle<int> preset {884,99,374,76}, prev {1273,98,66,76}, next {1347,98,64,76}, save {1428,98,68,76}, power {72,824,212,135};
        const Rectangle<int> boxes[6] { {91,720,181,57}, {375,720,181,57}, {645,731,251,66}, {986,720,181,57}, {1270,720,181,57}, {1355,937,112,37} };
        Knob knobs[6] { {88,66}, {88,66}, {122,96}, {88,66}, {88,66}, {48,38} };
        std::unique_ptr<APVTS::SliderAttachment> att[6];
        std::unique_ptr<FileChooser> chooser;

        Panel (Felino& f) : p (f) {
            const Point<int> c[6] { {182,608}, {464,608}, {769,604}, {1075,608}, {1357,608}, {1413,874} };
            for (int i = 0; i < 6; ++i) {
                const int r = (int) knobs[i].ring + 10;
                addAndMakeVisible (knobs[i]); knobs[i].setBounds (c[i].x - r, c[i].y - r, 2 * r, 2 * r);
                att[i] = std::make_unique<APVTS::SliderAttachment> (p.apvts, ids[i], knobs[i]);
                knobs[i].setDoubleClickReturnValue (true, p.apvts.getParameter (ids[i])->convertFrom0to1 (p.apvts.getParameter (ids[i])->getDefaultValue()));
                knobs[i].onValueChange = [this] { repaint(); };
            }
        }
        String text (int i) const {
            const float v = p.get (ids[i]);
            if (i == 0) return String (roundToInt (v)) + " ms";
            if (i == 1) return String (v, 1) + " s";
            if (i == 4) return String (roundToInt (v)) + " Hz";
            if (i == 5) return String (v, 1) + " dB";
            return String (roundToInt (v)) + " %";
        }
        void box (Graphics& g, Rectangle<int> r, Colour edge) {
            g.setColour (Colour (0xff0c0d10)); g.fillRoundedRectangle (r.toFloat(), 12);
            g.setColour (edge); g.drawRoundedRectangle (r.toFloat(), 12, 3);
        }
        void paint (Graphics& g) override {
            g.drawImage (bg, getLocalBounds().toFloat());
            for (int i = 0; i < 6; ++i) {
                box (g, boxes[i], Colour (0xff2b2e33)); g.setColour (Colours::white);
                g.setFont (Font (FontOptions (i == 2 ? 46.f : i == 5 ? 29.f : 39.f, Font::bold)));
                g.drawText (text (i), boxes[i], Justification::centred);
            }
            const char* names[] { "Room", "Hall", "Plate", "Spring", "Reverse" };
            for (int i = 0; i < 5; ++i) {
                const bool sel = (int) p.get ("mode") == i;
                if (sel) { g.setColour (Colour (0x66008cff)); g.drawRoundedRectangle (modes[i].expanded (5).toFloat(), 16, 9); }
                box (g, modes[i], sel ? Colour (0xff22b4ff) : Colour (0xff555a62));
                if (sel) { g.setColour (Colour (0x55007bff)); g.fillRoundedRectangle (modes[i].reduced (5).toFloat(), 9); }
                g.setColour (Colours::white); g.setFont (Font (FontOptions (34.f, Font::bold)));
                g.drawText (names[i], modes[i], Justification::centred);
            }
            g.setColour (Colour (0xff101114)); g.fillRect (preset.reduced (8));
            g.setColour (Colours::white); g.setFont (Font (FontOptions (34.f)));
            g.drawText (p.presetName(), preset.withTrimmedLeft (22).withTrimmedRight (60), Justification::centredLeft);
            Path tri; tri.addTriangle (1217, 128, 1243, 128, 1230, 147); g.fillPath (tri);
            for (int i = 0; i < 14; ++i) {
                const bool lit = i < roundToInt (meter * 14);
                g.setColour (lit ? (i < 8 ? Colour (0xff35d21c) : i < 13 ? Colour (0xffe6d21a) : Colours::red) : Colour (0xff1c1f22));
                g.fillRect (1110 + i * 15, 903, 11, 28);
            }
            if (p.get ("on") < 0.5f) { g.setColour (Colour (0xcc101114)); g.fillRoundedRectangle (140, 842, 76, 68, 20);
                g.setColour (Colours::grey); g.setFont (Font (FontOptions (34.f, Font::bold))); g.drawText ("OFF", 140, 842, 76, 68, Justification::centred); }
        }
        void mouseDown (const MouseEvent& e) override {
            const auto pt = e.getPosition();
            for (int i = 0; i < 5; ++i) if (modes[i].contains (pt)) p.set ("mode", (float) i);
            if (power.contains (pt)) p.set ("on", p.get ("on") > 0.5f ? 0.f : 1.f);
            if (prev.contains (pt)) p.loadPreset (p.presetIndex() - 1);
            else if (next.contains (pt)) p.loadPreset (p.presetIndex() + 1);
            else if (save.contains (pt)) savePreset();
            else if (preset.contains (pt)) menu();
            repaint();
        }
        static File folder() { return File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("Reverv Vocal Felino"); }
        void savePreset() {
            folder().createDirectory();
            chooser = std::make_unique<FileChooser> ("Guardar preset", folder().getChildFile ("Mi preset.felino"), "*.felino");
            chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting, [this] (const FileChooser& fc) {
                auto f = fc.getResult(); if (f == File()) return;
                p.apvts.state.setProperty ("name", f.getFileNameWithoutExtension(), nullptr);
                if (auto x = p.apvts.copyState().createXml()) x->writeTo (f.withFileExtension ("felino"));
                repaint(); });
        }
        void menu() {
            PopupMenu m; const int n = numElementsInArray (presets);
            for (int i = 0; i < n; ++i) m.addItem (i + 1, presets[i].name);
            auto files = folder().findChildFiles (File::findFiles, false, "*.felino");
            if (! files.isEmpty()) m.addSectionHeader ("Mis presets");
            for (int i = 0; i < files.size(); ++i) m.addItem (100 + i, files[i].getFileNameWithoutExtension());
            SafePointer<Panel> safe (this);
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (preset)), [safe, files] (int r) {
                if (safe == nullptr || r == 0) return;
                if (r < 100) safe->p.loadPreset (r - 1);
                else if (auto x = parseXML (files[r - 100])) if (x->hasTagName ("FELINO")) safe->p.apvts.replaceState (ValueTree::fromXml (*x));
                safe->repaint(); });
        }
    } panel;
    void timerCallback() override {
        const float db = Decibels::gainToDecibels (panel.p.level.exchange (0), -48.f);
        panel.meter = jmax (jlimit (0.f, 1.f, (db + 48.f) / 48.f), panel.meter * 0.85f);
        panel.repaint();
    }
public:
    Editor (Felino& p) : AudioProcessorEditor (p), panel (p) {
        addAndMakeVisible (panel); panel.setBounds (0, 0, 1536, 1024);
        setResizable (true, true); setResizeLimits (760, 507, 1536, 1024);
        getConstrainer()->setFixedAspectRatio (1.5);
        setSize (760, 507); startTimerHz (30);
    }
    void resized() override { panel.setTransform (AffineTransform::scale (getWidth() / 1536.f)); }
};
AudioProcessorEditor* Felino::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Felino(); }
