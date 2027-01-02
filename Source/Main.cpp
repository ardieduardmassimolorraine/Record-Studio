#include <JuceHeader.h>
#include "Engine.h"
#include "Views.h"

namespace rs {

struct Look : juce::LookAndFeel_V4
{
    Look()
    {
        setColour (juce::TextButton::buttonColourId, ink::line);
        setColour (juce::TextButton::buttonOnColourId, ink::red);
        setColour (juce::TextButton::textColourOffId, ink::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::DirectoryContentsDisplayComponent::textColourId, ink::text);
        setColour (juce::DirectoryContentsDisplayComponent::highlightColourId, ink::line);
    }
    void drawButtonBackground (G& g, juce::Button& b, const juce::Colour& c, bool over, bool down) override
    {
        g.setColour (down ? c.darker() : over ? c.brighter (0.15f) : c);
        g.fillRoundedRectangle (b.getLocalBounds().toFloat().reduced (1), 7.0f);
    }
};

class Studio : public juce::AudioAppComponent, private juce::Timer, private juce::FileBrowserListener
{
public:
    Studio()
    {
        setLookAndFeel (&look);
        setWantsKeyboardFocus (true);
        playlist.pick = rack.pick = [this] (int i) { pickSound (i); };

        for (auto* b : buttons()) { addAndMakeVisible (b); b->setMouseClickGrabsKeyboardFocus (false); }
        newB.onClick = [this] { confirmNew(); };
        openB.onClick = [this] { openProject(); };
        saveB.onClick = [this] { choose ("*.record", true, [this] (juce::File f) { report (engine.toXml()->writeTo (f), "No se pudo guardar."); }); };
        exportB.onClick = [this] { choose ("*.wav", true, [this] (juce::File f) { report (exportWav (f), "No se pudo exportar."); }); };
        audioB.onClick = [this] { audioDialog(); };
        startB.onClick = [this] { stop(); };
        playB.onClick = [this] { engine.playing = ! engine.playing.load(); };
        loopB.setClickingTogglesState (true);
        loopB.setToggleState (true, juce::dontSendNotification);
        loopB.onClick = [this] { engine.loop = loopB.getToggleState(); };
        folderB.onClick = [this] { pickFolder(); };
        for (int i = 0; i < 3; ++i) toggles()[i]->onClick = [this, i] { toggleWindow (i); };

        tempo.setSliderStyle (juce::Slider::IncDecButtons);
        tempo.setRange (40, 300, 1);
        tempo.setTextValueSuffix (" BPM");
        tempo.setValue (engine.bpm, juce::dontSendNotification);
        tempo.onValueChange = [this] { const juce::ScopedLock sl (engine.lock); engine.bpm = tempo.getValue(); engine.cursor.rewind(); };
        addAndMakeVisible (tempo);

        addAndMakeVisible (tree);
        tree.addListener (this);
        dir.setDirectory (juce::File::getSpecialLocation (juce::File::userMusicDirectory), true, true);
        thread.startThread();

        addAndMakeVisible (desk);
        for (auto* f : frames()) desk.addAndMakeVisible (f);

        setSize (1280, 760);
        setAudioChannels (0, 2);
        lowLatency();
        startTimerHz (30);
    }
    ~Studio() override
    {
        shutdownAudio();
        tree.removeListener (this);
        setLookAndFeel (nullptr);
    }

    void prepareToPlay (int, double sr) override { const juce::ScopedLock sl (engine.lock); engine.sampleRate = sr; engine.cursor.rewind(); }
    void releaseResources() override {}
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        juce::ScopedNoDenormals noDenormals;
        info.clearActiveBufferRegion();
        if (! engine.playing) return;
        const juce::ScopedLock sl (engine.lock);
        auto* left = info.buffer->getWritePointer (0, info.startSample);
        auto* right = info.buffer->getNumChannels() > 1 ? info.buffer->getWritePointer (1, info.startSample) : left;
        if (! engine.render (engine.cursor, left, right, info.numSamples, engine.sampleRate, true)) engine.playing = false;
    }

    void paint (G& g) override
    {
        g.fillAll (ink::bg);
        g.setColour (ink::red);
        g.fillEllipse (14.0f, 15.0f, 11.0f, 11.0f);
        g.setColour (ink::text);
        g.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
        g.drawText ("RECORD STUDIO", 32, 6, 150, 28, juce::Justification::centredLeft);

        const double beats = engine.cursor.pos / (engine.stepSamples (engine.sampleRate) * 4);
        const int b = (int) beats;
        g.setColour (juce::Colour (0xff08090b));
        g.fillRoundedRectangle (timeBox.toFloat(), 7.0f);
        g.setColour (ink::text);
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 19.0f, juce::Font::plain)));
        g.drawText (juce::String (b / 4 + 1).paddedLeft ('0', 3) + "." + juce::String (b % 4 + 1) + "." + juce::String ((int) (beats * 4) % 4 + 1),
                    timeBox, juce::Justification::centred);

        const float level = engine.playing ? engine.masterLevel.load() : 0.0f;
        const float db = juce::Decibels::gainToDecibels (level, -60.0f);
        g.setColour (ink::line);
        g.fillRect (getWidth() - 190, 58, 176, 8);
        g.setColour (level >= 1.0f ? ink::red : ink::green);
        g.fillRect (getWidth() - 190, 58, (int) (176 * juce::jlimit (0.0f, 1.0f, (db + 60) / 60)), 8);

        g.setColour (ink::muted);
        g.setFont (11.0f);
        if (auto* d = deviceManager.getCurrentAudioDevice())
            g.drawText (d->getTypeName() + "  |  buffer " + juce::String (d->getCurrentBufferSizeSamples()) + " = "
                            + juce::String (1000.0 * d->getCurrentBufferSizeSamples() / d->getCurrentSampleRate(), 1) + " ms",
                        getWidth() - 520, 10, 506, 20, juce::Justification::centredRight);
    }
    void resized() override
    {
        auto a = getLocalBounds();
        auto menu = a.removeFromTop (40).reduced (0, 7);
        menu.removeFromLeft (180);
        for (auto* b : { &newB, &openB, &saveB, &exportB, &audioB }) b->setBounds (menu.removeFromLeft (80).reduced (2, 0));
        auto bar = a.removeFromTop (46).reduced (8, 6);
        for (auto* b : { &startB, &playB, &loopB }) b->setBounds (bar.removeFromLeft (70).reduced (2, 0));
        timeBox = bar.removeFromLeft (150).reduced (6, 0);
        tempo.setBounds (bar.removeFromLeft (150));
        bar.removeFromLeft (20);
        for (auto* b : toggles()) b->setBounds (bar.removeFromLeft (110).reduced (2, 0));
        auto side = a.removeFromLeft (190).reduced (6);
        folderB.setBounds (side.removeFromTop (28));
        tree.setBounds (side.withTrimmedTop (6));
        desk.setBounds (a);
        if (! placed)
        {
            const int w = desk.getWidth(), h = desk.getHeight(), top = h * 55 / 100;
            listWin.setBounds (0, 0, w, top);
            mixWin.setBounds (0, top, w, h - top);
            rackWin.setBounds (w / 8, h / 8, 620, 340);
            rackWin.setVisible (false);
            placed = true;
        }
        // las ventanas no pueden quedar fuera del escritorio al achicar
        for (auto* f : frames())
            f->setTopLeftPosition (juce::jlimit (0, juce::jmax (0, desk.getWidth() - 100), f->getX()),
                                   juce::jlimit (0, juce::jmax (0, desk.getHeight() - 30), f->getY()));
    }
    bool keyPressed (const juce::KeyPress& key) override
    {
        const int k = key.getKeyCode();
        if (k == juce::KeyPress::spaceKey) { engine.playing = ! engine.playing.load(); return true; }
        if (k == juce::KeyPress::F5Key) { toggleWindow (0); return true; }
        if (k == juce::KeyPress::F6Key) { toggleWindow (1); return true; }
        if (k == juce::KeyPress::F9Key) { toggleWindow (2); return true; }
        return false;
    }

private:
    std::array<juce::TextButton*, 12> buttons() { return { &newB, &openB, &saveB, &exportB, &audioB, &startB, &playB, &loopB, &folderB, &listB, &rackB, &mixB }; }
    std::array<juce::TextButton*, 3> toggles() { return { &listB, &rackB, &mixB }; }
    std::array<Frame*, 3> frames() { return { &listWin, &rackWin, &mixWin }; }

    void toggleWindow (int i)
    {
        auto* f = frames()[(size_t) i];
        f->setVisible (! f->isVisible());
        if (f->isVisible()) f->toFront (false);
    }
    void stop()
    {
        engine.playing = false;
        const juce::ScopedLock sl (engine.lock);
        engine.cursor.rewind();
    }
    void timerCallback() override
    {
        playB.setButtonText (engine.playing ? "Pausa" : "Play");
        if (! engine.playing)
        {
            for (auto& t : engine.tracks) t.level = 0;
            engine.masterLevel = 0;
        }
        for (auto* f : frames())
        {
            f->body.repaint();
        }
        repaint (0, 0, getWidth(), 86);
    }

    void selectionChanged() override {}
    void fileClicked (const juce::File&, const juce::MouseEvent&) override {}
    void browserRootChanged (const juce::File&) override {}
    // doble clic en el explorador: carga el sonido en la pista seleccionada
    void fileDoubleClicked (const juce::File& f) override
    {
        if (! f.isDirectory()) report (engine.load (selected, f), "No se pudo cargar ese sonido.");
    }

    void pickSound (int i)
    {
        choose ("*.wav;*.mp3;*.aif;*.aiff;*.flac", false, [this, i] (juce::File f) { report (engine.load (i, f), "No se pudo cargar ese sonido."); });
    }
    void pickFolder()
    {
        chooser = std::make_unique<juce::FileChooser> ("Carpeta de sonidos", dir.getDirectory());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult().isDirectory()) dir.setDirectory (fc.getResult(), true, true);
                              });
    }
    void choose (const juce::String& filter, bool saving, std::function<void (juce::File)> done)
    {
        chooser = std::make_unique<juce::FileChooser> ("RECORD STUDIO", juce::File(), filter);
        const int flags = juce::FileBrowserComponent::canSelectFiles
                        | (saving ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                                  : juce::FileBrowserComponent::openMode);
        chooser->launchAsync (flags, [filter, saving, done] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == juce::File()) return;
            done (saving ? f.withFileExtension (filter.substring (1)) : f);
        });
    }
    void report (bool ok, const juce::String& message)
    {
        if (! ok) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "RECORD STUDIO", message);
    }
    void confirmNew()
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Proyecto nuevo",
            "Se perdera lo que no hayas guardado. Continuar?", "Si", "Cancelar", this,
            juce::ModalCallbackFunction::create ([this] (int ok)
            {
                if (ok == 0) return;
                stop();
                engine.reset();
                tempo.setValue (engine.bpm, juce::dontSendNotification);
            }));
    }
    void openProject()
    {
        choose ("*.record", false, [this] (juce::File f)
        {
            auto xml = juce::parseXML (f);
            if (xml == nullptr || ! xml->hasTagName ("recordstudio")) { report (false, "Ese archivo no es un proyecto valido."); return; }
            stop();
            const juce::String missing = engine.fromXml (*xml);
            tempo.setValue (engine.bpm, juce::dontSendNotification);
            const juce::String warning = juce::String ("No se encontraron estos sonidos:\n") + missing;
            report (missing.isEmpty(), warning);
        });
    }
    bool exportWav (const juce::File& file)
    {
        stop();
        const double sr = 48000;
        const int total = (int) (engine.lengthBars() * kSteps * engine.stepSamples (sr));
        juce::AudioBuffer<float> buffer (2, total);
        {
            const juce::ScopedLock sl (engine.lock);
            Cursor c;
            engine.render (c, buffer.getWritePointer (0), buffer.getWritePointer (1), total, sr, false);
        }
        if (file.existsAsFile() && ! file.deleteFile()) return false;
        auto stream = file.createOutputStream();
        if (stream == nullptr) return false;
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (stream.get(), sr, 2, 24, {}, 0));
        if (writer == nullptr) return false;
        stream.release();
        return writer->writeFromAudioSampleBuffer (buffer, 0, total);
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
        auto* selector = new juce::AudioDeviceSelectorComponent (deviceManager, 0, 0, 2, 2, false, false, true, false);
        selector->setSize (500, 400);
        o.content.setOwned (selector);
        o.dialogTitle = "Audio";
        o.dialogBackgroundColour = ink::panel;
        o.launchAsync();
    }

    Look look;
    Engine engine;
    int selected = 4;
    bool placed = false;
    Rect timeBox;
    juce::TextButton newB { "Nuevo" }, openB { "Abrir" }, saveB { "Guardar" }, exportB { "Exportar" }, audioB { "Audio" },
                     startB { "Inicio" }, playB { "Play" }, loopB { "Loop" }, folderB { "Carpeta de sonidos" },
                     listB { "Playlist  F5" }, rackB { "Rack  F6" }, mixB { "Mezclador  F9" };
    juce::Slider tempo;
    juce::TimeSliceThread thread { "explorador" };
    juce::WildcardFileFilter filter { "*.wav;*.mp3;*.aif;*.aiff;*.flac", "*", "Audio" };
    juce::DirectoryContentsList dir { &filter, thread };
    juce::FileTreeComponent tree { dir };
    juce::Component desk;
    Playlist playlist { engine, selected };
    Rack rack { engine };
    Mixer mixer { engine };
    Frame listWin { "Playlist", playlist }, rackWin { "Rack de canales", rack }, mixWin { "Mezclador", mixer };
    std::unique_ptr<juce::FileChooser> chooser;
};

struct Window : juce::DocumentWindow
{
    Window() : DocumentWindow ("RECORD STUDIO", ink::bg, allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Studio(), true);
        setResizable (true, false);
        setResizeLimits (1100, 640, 8000, 5000);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        setFullScreen (true);
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

struct App : juce::JUCEApplication
{
    const juce::String getApplicationName() override { return "RECORD STUDIO"; }
    const juce::String getApplicationVersion() override { return "0.3.0"; }
    void initialise (const juce::String&) override { window = std::make_unique<Window>(); }
    void shutdown() override { window = nullptr; }
    std::unique_ptr<Window> window;
};
}
START_JUCE_APPLICATION (rs::App)
