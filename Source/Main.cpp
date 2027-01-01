#include <JuceHeader.h>
#include "Engine.h"

namespace ink
{
    const juce::Colour bg (0xff0d0f14), panel (0xff161a23), line (0xff262c39), text (0xffe8eaf0),
                       rec (0xffff4d5e), amber (0xffffb347), mint (0xff4fe0b0), violet (0xff9b8cff);
}

struct Look : juce::LookAndFeel_V4
{
    Look()
    {
        setColour (juce::TextButton::buttonColourId, ink::panel);
        setColour (juce::TextButton::buttonOnColourId, ink::rec);
        setColour (juce::TextButton::textColourOffId, ink::text);
        setColour (juce::Slider::rotarySliderFillColourId, ink::rec);
        setColour (juce::Slider::rotarySliderOutlineColourId, ink::line);
        setColour (juce::Slider::thumbColourId, ink::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::ComboBox::backgroundColourId, ink::panel);
    }
    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down) override
    {
        g.setColour (down ? c.darker() : over ? c.brighter (0.2f) : c);
        g.fillRoundedRectangle (b.getLocalBounds().toFloat().reduced (1), 8.0f);
    }
};

// Rejilla comun para secuenciador, piano roll y playlist
struct Grid : juce::Component
{
    int rows = 1, cols = 16, head = -1;
    bool paintValue = true;
    std::function<std::atomic<bool>& (int, int)> cell;
    std::function<juce::String (int)> name;
    std::function<juce::Colour (int)> colour;
    std::function<void()> onEdit;

    void paint (juce::Graphics& g) override
    {
        const float left = 70, w = (getWidth() - left) / cols, h = (float) getHeight() / rows;
        for (int r = 0; r < rows; ++r)
        {
            g.setColour (ink::text.withAlpha (0.7f));
            g.setFont (juce::jmin (14.0f, h * 0.8f));
            g.drawText (name (r), 0, (int) (r * h), (int) left - 8, (int) h, juce::Justification::centredRight);
            for (int c = 0; c < cols; ++c)
            {
                auto box = juce::Rectangle<float> (left + c * w, r * h, w, h).reduced (1.5f);
                g.setColour (cell (r, c).load() ? colour (r) : (c / 4 % 2 ? ink::panel : ink::line));
                if (c == head) g.setColour (cell (r, c) ? juce::Colours::white : ink::line.brighter (0.4f));
                g.fillRoundedRectangle (box, juce::jmin (6.0f, h / 4));
            }
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { apply (e, true); }
    void mouseDrag (const juce::MouseEvent& e) override { apply (e, false); }
    void apply (const juce::MouseEvent& e, bool first)
    {
        if (e.x < 70) return;
        const int c = (e.x - 70) * cols / juce::jmax (1, getWidth() - 70), r = e.y * rows / juce::jmax (1, getHeight());
        if (r < 0 || r >= rows || c < 0 || c >= cols) return;
        if (first) { if (onEdit) onEdit(); paintValue = ! cell (r, c); }
        cell (r, c) = paintValue;
        repaint();
    }
};

struct Automation : juce::Component
{
    Song& song;
    Automation (Song& s) : song (s) {}
    void paint (juce::Graphics& g) override
    {
        const float w = (float) getWidth() / kBars;
        for (int b = 0; b < kBars; ++b)
        {
            const float h = song.autom[b] * getHeight();
            g.setColour (ink::violet);
            g.fillRoundedRectangle (b * w + 2, getHeight() - h, w - 4, h, 5);
            g.setColour (ink::text);
            g.drawText (juce::String (b + 1), (int) (b * w), 4, (int) w, 18, juce::Justification::centred);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const int b = juce::jlimit (0, kBars - 1, e.x * kBars / juce::jmax (1, getWidth()));
        song.autom[b] = juce::jlimit (0.0f, 1.0f, 1.0f - (float) e.y / juce::jmax (1, getHeight()));
        repaint();
    }
};

struct FxView : juce::Component
{
    FxParams& p;
    juce::Slider knob[5];
    juce::Label label[5];
    int sel = -1;
    static constexpr int low = 100;

    std::array<std::atomic<float>*, 5> targets() { return { &p.size, &p.decay, &p.predelay, &p.bright, &p.mod }; }
    FxView (FxParams& params) : p (params)
    {
        const char* names[] = { "Reverb: tamano", "Decay (s)", "Predelay (ms)", "Brillo (Hz)", "Modulacion" };
        const double range[5][2] = { { 0.5, 1.5 }, { 0.2, 20 }, { 0, 200 }, { 500, 18000 }, { 0, 1 } };
        for (int i = 0; i < 5; ++i)
        {
            knob[i].setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            knob[i].setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
            knob[i].setRange (range[i][0], range[i][1], i == 3 ? 10 : 0.01);
            knob[i].onValueChange = [this, i] { *targets()[i] = (float) knob[i].getValue(); };
            label[i].setText (names[i], juce::dontSendNotification);
            addAndMakeVisible (knob[i]);
            addAndMakeVisible (label[i]);
        }
        knob[1].setSkewFactorFromMidPoint (3);
        refresh();
    }
    void refresh() { for (int i = 0; i < 5; ++i) knob[i].setValue (targets()[i]->load(), juce::dontSendNotification); }
    float graphH() const { return (float) juce::jmax (1, getHeight() - low); }
    float xOf (double f) const { return (float) (getWidth() * std::log10 (f / 20) / 3); }
    float yOf (double db) const { return (float) (graphH() * (0.5 - db / 48)); }
    juce::Point<float> node (int i) const { return { xOf (p.freq[i]), yOf (p.gain[i]) }; }

    void paint (juce::Graphics& g) override
    {
        g.setColour (ink::panel);
        g.fillRoundedRectangle (0, 0, (float) getWidth(), graphH(), 10);
        g.setColour (ink::line);
        for (double f : { 100.0, 1000.0, 10000.0 }) g.drawVerticalLine ((int) xOf (f), 0, graphH());
        for (int db : { -12, 0, 12 }) g.drawHorizontalLine ((int) yOf (db), 0, (float) getWidth());
        Band b[kBands];
        for (int i = 0; i < kBands; ++i) b[i].set (i, p.freq[i], p.gain[i], p.q[i], 48000);
        juce::Path curve;
        for (int x = 0; x < getWidth(); x += 2)
        {
            const double f = 20 * std::pow (1000.0, (double) x / getWidth());
            double db = 0;
            for (auto& band : b) db += band.magDb (f, 48000);
            const float y = juce::jlimit (0.0f, graphH(), yOf (db));
            if (x == 0) curve.startNewSubPath (0, y); else curve.lineTo ((float) x, y);
        }
        g.setColour (ink::mint);
        g.strokePath (curve, juce::PathStrokeType (2.5f));
        for (int i = 0; i < kBands; ++i)
        {
            const auto c = juce::Point<float> (juce::jlimit (10.0f, getWidth() - 10.0f, node (i).x), node (i).y);
            g.setColour (i == sel ? ink::rec : ink::violet);
            g.fillEllipse (c.x - 9, c.y - 9, 18, 18);
            g.setColour (ink::text);
            g.drawText (juce::String (i + 1), (int) c.x - 9, (int) c.y - 9, 18, 18, juce::Justification::centred);
        }
    }
    int nearest (juce::Point<float> m) const
    {
        int best = 0;
        for (int i = 1; i < kBands; ++i)
            if (node (i).getDistanceFrom (m) < node (best).getDistanceFrom (m)) best = i;
        return best;
    }
    void mouseDown (const juce::MouseEvent& e) override { sel = e.y < graphH() ? nearest (e.position) : -1; repaint(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (sel < 0) return;
        p.freq[sel] = (float) (20 * std::pow (1000.0, juce::jlimit (0.0, 1.0, (double) e.position.x / getWidth())));
        if (sel > 0 && sel < 5) p.gain[sel] = juce::jlimit (-18.0f, 18.0f, (0.5f - e.position.y / graphH()) * 48);
        repaint();
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int i = nearest (e.position);
        p.q[i] = juce::jlimit (0.2f, 12.0f, p.q[i] * std::pow (2.0f, w.deltaY));
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.y >= graphH()) return;
        const int i = nearest (e.position);
        FxParams def;
        p.freq[i] = def.freq[i].load(); p.q[i] = def.q[i].load(); p.gain[i] = 0;
        repaint();
    }
    void resized() override
    {
        const int w = getWidth() / 5;
        for (int i = 0; i < 5; ++i)
        {
            label[i].setBounds (i * w, getHeight() - low + 6, w, 20);
            knob[i].setBounds (i * w, getHeight() - low + 28, w, 66);
        }
    }
};

class Studio : public juce::AudioAppComponent, private juce::Timer
{
public:
    Studio()
    {
        setLookAndFeel (&look);
        defaults();

        drums.rows = kDrums;
        drums.cell = [this] (int r, int c) -> std::atomic<bool>& { return song.drum[pattern][r][c]; };
        drums.name = [] (int r) { return juce::StringArray { "Bombo", "Caja", "Hi-hat" }[r]; };
        drums.colour = [] (int r) { return r == 0 ? ink::rec : r == 1 ? ink::amber : ink::mint; };
        roll.rows = kKeys;
        roll.cell = [this] (int r, int c) -> std::atomic<bool>& { return song.note[pattern][r][c]; };
        roll.name = [] (int r) { return juce::MidiMessage::getMidiNoteName (kLow + kKeys - 1 - r, true, true, 4); };
        roll.colour = [] (int) { return ink::violet; };
        list.rows = kPat;
        list.cell = [this] (int r, int c) -> std::atomic<bool>& { return song.clip[r][c]; };
        list.name = [] (int r) { return "Patron " + juce::String::charToString ((juce::juce_wchar) ('A' + r)); };
        list.colour = [] (int r) { return r % 2 ? ink::amber : ink::mint; };

        for (auto* v : views()) addChildComponent (v);
        const char* titles[] = { "Ritmo", "Piano roll", "Playlist", "Automatizacion", "EQ + Reverb" };
        for (int i = 0; i < 5; ++i)
        {
            tab[i].setButtonText (titles[i]);
            tab[i].onClick = [this, i] { show (i); };
            addAndMakeVisible (tab[i]);
        }
        for (int i = 0; i < 6; ++i)
        {
            addAndMakeVisible (knob[i]);
            knob[i].setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            knob[i].setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            knob[i].setRange (0, 1, 0.01);
            knob[i].onValueChange = [this, i] { song.vol[i] = (float) knob[i].getValue(); };
        }
        for (int i = 0; i < kPat; ++i) patBox.addItem ("Patron " + juce::String::charToString ((juce::juce_wchar) ('A' + i)), i + 1);
        patBox.setSelectedId (1);
        patBox.onChange = [this] { pattern = patBox.getSelectedId() - 1; drums.repaint(); roll.repaint(); };
        tempo.setSliderStyle (juce::Slider::IncDecButtons);
        tempo.setRange (60, 200, 1);
        tempo.setTextValueSuffix (" BPM");
        tempo.onValueChange = [this] { song.bpm = (float) tempo.getValue(); };
        for (juce::Component* c : { (juce::Component*) &patBox, (juce::Component*) &tempo, (juce::Component*) &play, (juce::Component*) &mode,
                                    (juce::Component*) &save, (juce::Component*) &open, (juce::Component*) &wavOut, (juce::Component*) &audio })
            addAndMakeVisible (c);

        mode.setClickingTogglesState (true);
        mode.onClick = [this] { songMode = mode.getToggleState(); mode.setButtonText (songMode ? "Cancion" : "Patron"); restart = true; };
        play.onClick = [this] { restart = true; playing = ! playing.load(); play.setToggleState (playing, juce::dontSendNotification); play.setButtonText (playing ? "Parar" : "Play"); };
        save.onClick = [this] { choose ("*.record", true, [this] (juce::File f) { report (f.replaceWithText (serialise())); }); };
        open.onClick = [this] { choose ("*.record", false, [this] (juce::File f) { load (f.loadFileAsString()); }); };
        wavOut.onClick = [this] { choose ("*.wav", true, [this] (juce::File f) { report (render (f)); }); };
        audio.onClick = [this] { audioDialog(); };
        for (int d = 0; d < kDrums; ++d)
        {
            addAndMakeVisible (sampleBtn[d]);
            sampleBtn[d].setButtonText (juce::String ("Sample ") + juce::StringArray { "bombo", "caja", "hi-hat" }[d]);
            sampleBtn[d].onClick = [this, d] { choose ("*.wav", false, [this, d] (juce::File f) { report (loadSample (d, f)); }); };
        }
        addAndMakeVisible (undo);
        undo.onClick = [this] { if (history.empty()) return; applyBits (history.back()); history.pop_back(); repaint(); };
        for (auto* g : { &drums, &roll, &list })
            g->onEdit = [this] { history.push_back (bits()); if (history.size() > 100) history.erase (history.begin()); };

        refresh();
        show (0);
        setSize (1100, 680);
        setAudioChannels (0, 2);
        lowLatency();
        startTimerHz (30);
    }
    ~Studio() override { shutdownAudio(); setLookAndFeel (nullptr); }

    void prepareToPlay (int, double sr) override { engine.prepare (sr); }
    void releaseResources() override {}
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        juce::ScopedNoDenormals noDenormals;
        info.clearActiveBufferRegion();
        if (restart.exchange (false)) engine.reset();
        if (! playing) return;
        for (int i = 0; i < info.numSamples; ++i)
        {
            const auto v = engine.process (song, songMode, pattern);
            for (int ch = 0; ch < info.buffer->getNumChannels(); ++ch)
                info.buffer->setSample (ch, info.startSample + i, ch == 0 ? v.l : v.r);
        }
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (ink::bg);
        g.setColour (ink::rec);
        g.fillEllipse (18, 22, 16, 16);
        g.setColour (ink::text);
        g.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
        g.drawText ("RECORD STUDIO", 42, 12, 220, 36, juce::Justification::centredLeft);
        g.setFont (13.0f);
        g.drawText (latency, getWidth() - 330, getHeight() - 28, 310, 20, juce::Justification::centredRight);
        const char* mix[] = { "Bombo", "Caja", "Hi-hat", "Synth", "Reverb", "Delay" };
        for (int i = 0; i < 6; ++i)
            g.drawText (mix[i], 20 + i * 80, getHeight() - 22, 70, 18, juce::Justification::centred);
    }
    void resized() override
    {
        auto a = getLocalBounds().reduced (12);
        auto top = a.removeFromTop (38);
        top.removeFromLeft (230);
        auto place = [&top] (juce::Component& c, int w) { c.setBounds (top.removeFromLeft (w).reduced (3)); };
        place (play, 80); place (mode, 90); place (patBox, 110); place (tempo, 150);
        place (save, 80); place (open, 70); place (wavOut, 110); place (audio, 70); place (undo, 80);
        a.removeFromTop (10);
        auto tabs = a.removeFromTop (34);
        for (auto& t : tab) t.setBounds (tabs.removeFromLeft (150).reduced (3));
        auto mixer = a.removeFromBottom (80);
        for (auto& k : knob) k.setBounds (mixer.removeFromLeft (80).withTrimmedBottom (18));
        for (auto& b : sampleBtn) b.setBounds (mixer.removeFromLeft (130).reduced (4, 22));
        a.reduce (0, 10);
        for (auto* v : views()) v->setBounds (a);
    }
private:
    std::array<juce::Component*, 5> views() { return { &drums, &roll, &list, &curve, &fxView }; }
    void show (int i)
    {
        for (int v = 0; v < 5; ++v)
        {
            views()[v]->setVisible (v == i);
            tab[v].setToggleState (v == i, juce::dontSendNotification);
        }
    }
    void defaults()
    {
        for (auto& v : song.vol) v = 0.7f;
        song.vol[4] = 0.15f; song.vol[5] = 0.0f;
        for (auto& a : song.autom) a = 0.5f;
        for (int s = 0; s < kSteps; s += 4) song.drum[0][0][s] = true;
        song.drum[0][1][4] = true; song.drum[0][1][12] = true;
        for (int s = 2; s < kSteps; s += 4) { song.drum[0][2][s] = true; song.note[0][23][s] = true; }
        for (int b = 0; b < 4; ++b) song.clip[0][b] = true;
    }
    void lowLatency()
    {
        deviceManager.setCurrentAudioDeviceType ("Windows Audio (Low Latency Mode)", true);
        if (auto* d = deviceManager.getCurrentAudioDevice())
        {
            auto setup = deviceManager.getAudioDeviceSetup();
            int best = d->getDefaultBufferSize();
            for (int n : d->getAvailableBufferSizes())
                if (n >= 128 && n < best) best = n;
            setup.bufferSize = best;
            deviceManager.setAudioDeviceSetup (setup, true);
        }
        else setAudioChannels (0, 2);
    }
    void audioDialog()
    {
        juce::DialogWindow::LaunchOptions o;
        auto* sel = new juce::AudioDeviceSelectorComponent (deviceManager, 0, 0, 2, 2, false, false, true, false);
        sel->setSize (500, 400);
        o.content.setOwned (sel);
        o.dialogTitle = "Audio";
        o.dialogBackgroundColour = ink::panel;
        o.launchAsync();
    }
    void timerCallback() override
    {
        const int s = playing ? engine.step.load() : -1;
        drums.head = roll.head = s < 0 ? -1 : s % kSteps;
        list.head = (s < 0 || ! songMode) ? -1 : s / kSteps;
        for (auto* v : views()) if (v->isVisible()) v->repaint();
        if (auto* d = deviceManager.getCurrentAudioDevice())
        {
            auto t = "Buffer " + juce::String (d->getCurrentBufferSizeSamples()) + " = "
                   + juce::String (1000.0 * d->getCurrentBufferSizeSamples() / d->getCurrentSampleRate(), 1) + " ms";
            if (t != latency) { latency = t; repaint(); }
        }
    }
    // Recorre todos los datos on/off en orden fijo
    void forFlags (std::function<void (std::atomic<bool>&)> f)
    {
        for (auto& p : song.drum) for (auto& r : p) for (auto& c : r) f (c);
        for (auto& p : song.note) for (auto& r : p) for (auto& c : r) f (c);
        for (auto& p : song.clip) for (auto& c : p) f (c);
    }
    juce::String bits()
    {
        juce::String out;
        forFlags ([&out] (std::atomic<bool>& b) { out << (b ? "1" : "0"); });
        return out;
    }
    void applyBits (const juce::String& text)
    {
        int n = 0;
        forFlags ([&] (std::atomic<bool>& b) { b = text[n++] == '1'; });
    }
    juce::String serialise()
    {
        juce::String out;
        out << song.bpm.load();
        for (auto& v : song.vol) out << " " << v.load();
        for (auto& a : song.autom) out << " " << a.load();
        out << " " << bits();
        for (auto& s : engine.samples) out << "\n" << s.path;
        out << "\n";
        for (auto* a : song.fx.all()) out << a->load() << " ";
        return out;
    }
    void load (const juce::String& text)
    {
        auto lines = juce::StringArray::fromLines (text);
        auto p = juce::StringArray::fromTokens (lines[0].trim(), " ", "");
        const int total = kPat * (kDrums * kSteps + kKeys * kSteps + kBars);
        const int nv = p.size() - 2 - kBars;
        if ((nv != 4 && nv != 6) || p[p.size() - 1].length() != total) { report (false); return; }
        song.bpm = p[0].getFloatValue();
        for (int i = 0; i < nv; ++i) song.vol[i] = p[1 + i].getFloatValue();
        for (int i = 0; i < kBars; ++i) song.autom[i] = p[1 + nv + i].getFloatValue();
        applyBits (p[p.size() - 1]);
        history.clear();
        for (int d = 0; d < kDrums; ++d)
        {
            if (juce::File::isAbsolutePath (lines[d + 1]) && loadSample (d, juce::File (lines[d + 1]))) continue;
            const juce::ScopedLock lock (deviceManager.getAudioCallbackLock());
            engine.samples[d] = {};
        }
        auto v = juce::StringArray::fromTokens (lines[4].trim(), " ", "");
        FxParams def;
        auto dst = song.fx.all(), src = def.all();
        for (size_t i = 0; i < dst.size(); ++i)
            *dst[i] = v.size() == (int) dst.size() ? v[(int) i].getFloatValue() : src[i]->load();
        refresh();
    }
    bool loadSample (int d, const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        if (r == nullptr || r->lengthInSamples < 2) return false;
        Engine::Sample s;
        s.rate = r->sampleRate;
        s.path = f.getFullPathName();
        s.data.setSize (1, (int) juce::jmin (r->lengthInSamples, (juce::int64) (s.rate * 10)));
        r->read (&s.data, 0, s.data.getNumSamples(), 0, true, false);
        const juce::ScopedLock lock (deviceManager.getAudioCallbackLock());
        std::swap (engine.samples[d], s);
        return true;
    }
    void refresh()
    {
        fxView.refresh();
        tempo.setValue (song.bpm, juce::dontSendNotification);
        for (int i = 0; i < 6; ++i) knob[i].setValue (song.vol[i], juce::dontSendNotification);
        repaint();
    }
    void choose (const juce::String& filter, bool saving, std::function<void (juce::File)> done)
    {
        chooser = std::make_unique<juce::FileChooser> ("RECORD STUDIO", juce::File(), filter);
        const int flags = juce::FileBrowserComponent::canSelectFiles
                        | (saving ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                                  : juce::FileBrowserComponent::openMode);
        chooser->launchAsync (flags, [filter, done] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f != juce::File()) done (f.withFileExtension (filter.substring (1)));
        });
    }
    void report (bool ok)
    {
        if (! ok) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "RECORD STUDIO", "No se pudo completar la operacion.");
    }
    bool render (const juce::File& file)
    {
        const double sr = 44100;
        Engine off;
        off.prepare (sr);
        for (int d = 0; d < kDrums; ++d) off.samples[d] = engine.samples[d];
        juce::AudioBuffer<float> buffer (2, (int) (sr * 240.0 / song.bpm * song.length()));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto v = off.process (song, true, 0);
            buffer.setSample (0, i, v.l);
            buffer.setSample (1, i, v.r);
        }
        file.deleteFile();
        auto stream = file.createOutputStream();
        if (stream == nullptr) return false;
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (stream.get(), sr, 2, 24, {}, 0));
        if (writer == nullptr) return false;
        stream.release();
        return writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    }

    Look look;
    Song song;
    Engine engine;
    std::atomic<bool> playing { false }, restart { false }, songMode { false };
    std::atomic<int> pattern { 0 };
    Grid drums, roll, list;
    Automation curve { song };
    FxView fxView { song.fx };
    juce::TextButton tab[5], play { "Play" }, mode { "Patron" }, save { "Guardar" }, open { "Abrir" }, wavOut { "Exportar WAV" }, audio { "Audio" };
    juce::ComboBox patBox;
    juce::Slider tempo, knob[6];
    juce::TextButton sampleBtn[kDrums], undo { "Deshacer" };
    std::vector<juce::String> history;
    juce::String latency;
    std::unique_ptr<juce::FileChooser> chooser;
};

struct Window : juce::DocumentWindow
{
    Window() : DocumentWindow ("RECORD STUDIO", ink::bg, allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Studio(), true);
        setResizable (true, false);
        setResizeLimits (1100, 620, 4000, 2400);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

struct App : juce::JUCEApplication
{
    const juce::String getApplicationName() override { return "RECORD STUDIO"; }
    const juce::String getApplicationVersion() override { return "0.2.0"; }
    void initialise (const juce::String&) override { window = std::make_unique<Window>(); }
    void shutdown() override { window = nullptr; }
    std::unique_ptr<Window> window;
};
START_JUCE_APPLICATION (App)
