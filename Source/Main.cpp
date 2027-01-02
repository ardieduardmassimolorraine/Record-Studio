#include <JuceHeader.h>
#include "Engine.h"
#include "Views.h"
#include "Recorder.h"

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
        audioB.onClick = [this] { stop(); audioDialog(); };
        startB.onClick = [this] { stop(); };
        playB.onClick = [this] { togglePlay(); };
        recB.onClick = [this] { toggleRecord(); };
        loopB.setClickingTogglesState (true);
        loopB.setToggleState (true, juce::dontSendNotification);
        loopB.onClick = [this] { engine.loop = loopB.getToggleState(); };
        metroB.setClickingTogglesState (true);
        metroB.setToggleState (true, juce::dontSendNotification);
        metroB.onClick = [this] { metronome = metroB.getToggleState(); };
        monitorB.setClickingTogglesState (true);
        monitorB.onClick = [this] { monitor = monitorB.getToggleState(); };
        inputB.onClick = [this] { inputChannel = 1 - inputChannel.load(); inputB.setButtonText (inputChannel == 0 ? "Entrada 1" : "Entrada 2"); };
        folderB.onClick = [this] { pickFolder(); };
        for (int i = 0; i < 3; ++i) toggles()[i]->onClick = [this, i] { toggleWindow (i); };

        tempo.setSliderStyle (juce::Slider::IncDecButtons);
        tempo.setRange (40, 300, 1);
        tempo.setTextValueSuffix (" BPM");
        tempo.setValue (engine.bpm, juce::dontSendNotification);
        tempo.onValueChange = [this] { stop(); const juce::ScopedLock sl (engine.lock); engine.bpm = tempo.getValue(); };
        addAndMakeVisible (tempo);

        addAndMakeVisible (tree);
        tree.addListener (this);
        dir.setDirectory (juce::File::getSpecialLocation (juce::File::userMusicDirectory), true, true);
        thread.startThread();

        addAndMakeVisible (desk);
        for (auto* f : frames()) desk.addAndMakeVisible (f);

        scratch.setSize (1, 16384);
        setSize (1280, 760);
        openAudio();
        startTimerHz (30);
    }
    ~Studio() override
    {
        stop();
        if (auto xml = deviceManager.createStateXml())
        {
            settingsFile().getParentDirectory().createDirectory();
            xml->writeTo (settingsFile());
        }
        shutdownAudio();
        tree.removeListener (this);
        setLookAndFeel (nullptr);
    }

    void prepareToPlay (int block, double sr) override
    {
        const juce::ScopedLock sl (engine.lock);
        scratch.setSize (1, juce::jmax (16384, block));
        engine.sampleRate = sr;
        engine.cursor.rewind();
        countLeft = 0;
    }
    void releaseResources() override {}
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        juce::ScopedNoDenormals noDenormals;
        const juce::ScopedLock sl (engine.lock);
        auto& buffer = *info.buffer;
        const int n = juce::jmin (info.numSamples, scratch.getNumSamples());
        // la entrada llega en el mismo buffer: copiarla antes de borrarlo
        scratch.copyFrom (0, 0, buffer, juce::jmin (inputChannel.load(), buffer.getNumChannels() - 1), info.startSample, n);
        inputPeak = scratch.getMagnitude (0, 0, n);
        recorder.push (scratch.getReadPointer (0), n);
        info.clearActiveBufferRegion();
        auto* left = buffer.getWritePointer (0, info.startSample);
        auto* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, info.startSample) : left;

        if (engine.playing)
        {
            const double beat = engine.stepSamples (engine.sampleRate) * 4;
            const int head = juce::jmin (countLeft, n);
            click (left, right, head, countIn - countLeft, beat);
            countLeft -= head;
            if (head < n)
            {
                const double from = engine.cursor.pos;
                if (! engine.render (engine.cursor, left + head, right + head, n - head, engine.sampleRate, ! recorder.isActive()))
                {
                    if (recorder.isActive()) engine.cursor.pos += n - head;
                    else engine.playing = false;
                }
                if (metronome) click (left + head, right + head, n - head, from, beat);
            }
            if (! wasPlaying) buffer.applyGainRamp (info.startSample, juce::jmin (n, 96), 0.0f, 1.0f);
            wasPlaying = true;
            lastL = left[n - 1];
            lastR = right[n - 1];
        }
        else
        {
            // apagado suave para que no haya clic al parar
            wasPlaying = false;
            countLeft = 0;
            for (int i = 0; i < n; ++i)
            {
                lastL *= 0.97f;
                lastR *= 0.97f;
                left[i] = lastL;
                right[i] = lastR;
            }
        }
        if (monitor)
        {
            juce::FloatVectorOperations::add (left, scratch.getReadPointer (0), n);
            if (right != left) juce::FloatVectorOperations::add (right, scratch.getReadPointer (0), n);
        }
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

        meter (g, "Master", 52, engine.playing ? engine.masterLevel.load() : 0.0f);
        meter (g, "Entrada", 68, inputPeak.load());

        g.setColour (ink::muted);
        g.setFont (11.0f);
        if (auto* d = deviceManager.getCurrentAudioDevice())
        {
            const double ms = 1000.0 / d->getCurrentSampleRate();
            g.drawText (d->getTypeName() + "  |  " + d->getName() + "  |  buffer " + juce::String (d->getCurrentBufferSizeSamples())
                            + "  |  latencia ida y vuelta " + juce::String (ms * (d->getInputLatencyInSamples() + d->getOutputLatencyInSamples()), 1) + " ms"
                            + (recorder.lostAudio() ? "  |  AVISO: el disco no alcanzo, revisa la toma" : ""),
                        10, getHeight() - 20, getWidth() - 20, 18, juce::Justification::centredLeft);
        }
    }
    void resized() override
    {
        auto a = getLocalBounds();
        a.removeFromBottom (22);
        auto menu = a.removeFromTop (40).reduced (0, 7);
        menu.removeFromLeft (180);
        for (auto* b : { &newB, &openB, &saveB, &exportB, &audioB }) b->setBounds (menu.removeFromLeft (80).reduced (2, 0));
        menu.removeFromLeft (20);
        for (auto* b : { &metroB, &monitorB, &inputB }) b->setBounds (menu.removeFromLeft (100).reduced (2, 0));
        auto bar = a.removeFromTop (46).reduced (8, 6);
        for (auto* b : { &startB, &playB, &recB, &loopB }) b->setBounds (bar.removeFromLeft (70).reduced (2, 0));
        timeBox = bar.removeFromLeft (150).reduced (6, 0);
        tempo.setBounds (bar.removeFromLeft (150));
        bar.removeFromLeft (10);
        for (auto* b : toggles()) b->setBounds (bar.removeFromLeft (100).reduced (2, 0));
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
        if (k == juce::KeyPress::spaceKey) { togglePlay(); return true; }
        if (k == 'R') { toggleRecord(); return true; }
        if (k == juce::KeyPress::F5Key) { toggleWindow (0); return true; }
        if (k == juce::KeyPress::F6Key) { toggleWindow (1); return true; }
        if (k == juce::KeyPress::F9Key) { toggleWindow (2); return true; }
        return false;
    }

private:
    std::array<juce::TextButton*, 16> buttons() { return { &newB, &openB, &saveB, &exportB, &audioB, &startB, &playB, &recB, &loopB, &folderB, &listB, &rackB, &mixB, &metroB, &monitorB, &inputB }; }
    std::array<juce::TextButton*, 3> toggles() { return { &listB, &rackB, &mixB }; }
    std::array<Frame*, 3> frames() { return { &listWin, &rackWin, &mixWin }; }

    void toggleWindow (int i)
    {
        auto* f = frames()[(size_t) i];
        f->setVisible (! f->isVisible());
        if (f->isVisible()) f->toFront (false);
    }
    void togglePlay()
    {
        if (recorder.isActive()) stop();
        else engine.playing = ! engine.playing.load();
    }
    void stop()
    {
        engine.playing = false;
        if (recorder.isActive()) finishTake();
        const juce::ScopedLock sl (engine.lock);
        engine.cursor.rewind();
    }
    void toggleRecord()
    {
        if (recorder.isActive()) { stop(); return; }
        auto* d = deviceManager.getCurrentAudioDevice();
        if (d == nullptr || d->getActiveInputChannels().countNumberOfSetBits() == 0)
        {
            report (false, "No hay entrada de audio. Abre el boton Audio y activa la entrada de tu interfaz.");
            return;
        }
        // graba en la pista de audio elegida o en la primera vacia
        recTrack = selected >= 4 ? selected : 7;
        if (engine.tracks[(size_t) recTrack].audio.getNumSamples() > 0)
            for (int i = 4; i < kTracks; ++i)
                if (engine.tracks[(size_t) i].audio.getNumSamples() == 0) { recTrack = i; break; }

        engine.playing = false;
        const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("RECORD STUDIO").getChildFile ("Grabaciones");
        const int latency = d->getInputLatencyInSamples() + d->getOutputLatencyInSamples();
        if (! recorder.prepare (folder, engine.sampleRate)) { report (false, "No se pudo crear el archivo de grabacion."); return; }

        const juce::ScopedLock sl (engine.lock);
        const double barLength = engine.stepSamples (engine.sampleRate) * kSteps;
        recBar = juce::jlimit (0, kBars - 1, (int) (engine.cursor.pos / barLength));
        engine.cursor.rewind();
        engine.cursor.pos = recBar * barLength;
        countIn = countLeft = (int) barLength;   // un compas de cuenta previa
        recorder.go (countIn + latency);
        engine.playing = true;
    }
    void finishTake()
    {
        const auto file = recorder.stop();
        if (file == juce::File()) return;
        if (! engine.load (recTrack, file)) { report (false, "La toma quedo guardada, pero no se pudo cargar."); return; }
        const juce::ScopedLock sl (engine.lock);
        auto& t = engine.tracks[(size_t) recTrack];
        if (! t.isLong()) { for (auto& s : t.steps) s = false; t.steps[0] = true; }
        t.clips.clear();
        t.clips.push_back ({ recBar, juce::jmin (kBars - recBar, engine.barsFor (t)) });
    }
    void click (float* left, float* right, int n, double pos, double beat)
    {
        const double length = engine.sampleRate * 0.03;
        for (int i = 0; i < n; ++i)
        {
            const double x = std::fmod (pos + i, beat);
            if (x >= length) continue;
            const double hz = std::fmod (pos + i, beat * 4) < beat ? 1600.0 : 1000.0;
            const float v = (float) (0.25 * std::sin (juce::MathConstants<double>::twoPi * hz * x / engine.sampleRate) * (1.0 - x / length));
            left[i] += v;
            if (right != left) right[i] += v;
        }
    }
    void meter (G& g, const juce::String& name, int y, float level)
    {
        const int x = getWidth() - 150;
        const float db = juce::Decibels::gainToDecibels (level, -60.0f);
        g.setColour (ink::muted);
        g.setFont (10.0f);
        g.drawText (name, x - 48, y - 2, 44, 12, juce::Justification::centredRight);
        g.setColour (ink::line);
        g.fillRect (x, y, 136, 8);
        g.setColour (level >= 0.99f ? ink::red : ink::green);
        g.fillRect (x, y, (int) (136 * juce::jlimit (0.0f, 1.0f, (db + 60) / 60)), 8);
    }
    void timerCallback() override
    {
        playB.setButtonText (engine.playing ? "Pausa" : "Play");
        recB.setButtonText (recorder.isActive() ? "Parar" : "Grabar");
        recB.setToggleState (recorder.isActive(), juce::dontSendNotification);
        if (recorder.isActive() && engine.cursor.pos >= kBars * kSteps * engine.stepSamples (engine.sampleRate)) stop();
        if (! engine.playing)
        {
            for (auto& t : engine.tracks) t.level = 0;
            engine.masterLevel = 0;
        }
        for (auto* f : frames()) f->body.repaint();
        repaint (0, 0, getWidth(), 86);
        repaint (0, getHeight() - 22, getWidth(), 22);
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
    static juce::File settingsFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("RECORD STUDIO").getChildFile ("audio.xml");
    }
    // usa lo ultimo que elegiste; la primera vez prueba ASIO y luego Windows de baja latencia
    void openAudio()
    {
        auto saved = juce::parseXML (settingsFile());
        setAudioChannels (2, 2, saved.get());
        if (saved != nullptr && deviceManager.getCurrentAudioDevice() != nullptr) return;
        deviceManager.setCurrentAudioDeviceType ("ASIO", true);
        auto* d = deviceManager.getCurrentAudioDevice();
        if (d != nullptr && d->getTypeName() == "ASIO") return;
        deviceManager.setCurrentAudioDeviceType ("Windows Audio (Low Latency Mode)", true);
        if ((d = deviceManager.getCurrentAudioDevice()) == nullptr)
        {
            deviceManager.initialiseWithDefaultDevices (2, 2);
            return;
        }
        auto setup = deviceManager.getAudioDeviceSetup();
        int best = d->getDefaultBufferSize();
        for (int n : d->getAvailableBufferSizes())
            if (n >= 128 && n < best) best = n;
        setup.bufferSize = best;
        deviceManager.setAudioDeviceSetup (setup, true);
    }
    void audioDialog()
    {
        juce::DialogWindow::LaunchOptions o;
        auto* selector = new juce::AudioDeviceSelectorComponent (deviceManager, 1, 2, 2, 2, false, false, true, false);
        selector->setSize (500, 450);
        o.content.setOwned (selector);
        o.dialogTitle = "Audio";
        o.dialogBackgroundColour = ink::panel;
        o.launchAsync();
    }

    Look look;
    Engine engine;
    Recorder recorder;
    juce::AudioBuffer<float> scratch;
    std::atomic<bool> metronome { true }, monitor { false };
    std::atomic<int> inputChannel { 0 };
    std::atomic<float> inputPeak { 0 };
    int countIn = 0, countLeft = 0, recTrack = 4, recBar = 0;
    float lastL = 0, lastR = 0;
    bool wasPlaying = false;
    int selected = 4;
    bool placed = false;
    Rect timeBox;
    juce::TextButton newB { "Nuevo" }, openB { "Abrir" }, saveB { "Guardar" }, exportB { "Exportar" }, audioB { "Audio" },
                     startB { "Inicio" }, playB { "Play" }, recB { "Grabar" }, loopB { "Loop" }, folderB { "Carpeta de sonidos" },
                     listB { "Playlist  F5" }, rackB { "Rack  F6" }, mixB { "Mezclador  F9" },
                     metroB { "Metronomo" }, monitorB { "Monitor" }, inputB { "Entrada 1" };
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
    const juce::String getApplicationVersion() override { return "0.4.0"; }
    void initialise (const juce::String&) override { window = std::make_unique<Window>(); }
    void shutdown() override { window = nullptr; }
    std::unique_ptr<Window> window;
};
}
START_JUCE_APPLICATION (rs::App)
