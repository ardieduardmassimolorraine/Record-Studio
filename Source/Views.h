#pragma once
#include <JuceHeader.h>
#include "Engine.h"

namespace rs {
using G = juce::Graphics;
using Rect = juce::Rectangle<int>;

// Todo el aspecto (colores) vive aqui para poder cambiar el skin sin tocar el audio
namespace ink
{
    const juce::Colour bg (0xff0e0f13), panel (0xff181a20), card (0xff1e2027), line (0xff2c2f39),
                       text (0xffe8e9ee), muted (0xff9a9ea9), red (0xffff4d5e), green (0xff45c995);
}

inline void pill (G& g, Rect r, const juce::String& s, bool on)
{
    g.setColour (on ? ink::red : ink::line);
    g.fillRoundedRectangle (r.toFloat(), 7.0f);
    g.setColour (ink::text);
    g.setFont (11.0f);
    g.drawText (s, r, juce::Justification::centred);
}

// Ventana flotante: mover, redimensionar, maximizar y cerrar
struct Frame : juce::Component
{
    juce::String title;
    juce::Component& body;
    juce::TextButton max { "[ ]" }, close { "X" };
    juce::ComponentBoundsConstrainer limits;
    juce::ResizableCornerComponent corner { this, &limits };
    juce::ComponentDragger dragger;
    Rect old;
    bool dragging = false;

    Frame (const juce::String& t, juce::Component& b) : title (t), body (b)
    {
        limits.setMinimumSize (420, 220);
        limits.setMinimumOnscreenAmounts (10000, 100, 30, 100);
        for (juce::Component* c : { (juce::Component*) &body, (juce::Component*) &max, (juce::Component*) &close, (juce::Component*) &corner })
            addAndMakeVisible (c);
        close.onClick = [this] { setVisible (false); };
        max.onClick = [this] { toggleMax(); };
        setBroughtToFrontOnMouseClick (true);
    }
    void toggleMax()
    {
        auto full = getParentComponent()->getLocalBounds();
        if (getBounds() == full) setBounds (old);
        else { old = getBounds(); setBounds (full); }
    }
    void paint (G& g) override
    {
        g.setColour (ink::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
        g.setColour (ink::line);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 10.0f, 1.0f);
        g.setColour (ink::text);
        g.setFont (13.0f);
        g.drawText (title, 14, 0, getWidth() - 100, 30, juce::Justification::centredLeft);
    }
    void resized() override
    {
        body.setBounds (getLocalBounds().reduced (6).withTrimmedTop (26));
        close.setBounds (getWidth() - 34, 4, 28, 22);
        max.setBounds (getWidth() - 66, 4, 28, 22);
        corner.setBounds (getWidth() - 16, getHeight() - 16, 16, 16);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = e.y < 30;
        if (dragging) dragger.startDraggingComponent (this, e);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (dragging) dragger.dragComponent (this, e, &limits); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (e.y < 30) toggleMax(); }
};

struct Playlist : juce::Component, juce::FileDragAndDropTarget
{
    static constexpr int head = 170, ruler = 24;
    Engine& e;
    int& selected;
    std::function<void (int)> pick;
    int dragTrack = -1, dragClip = -1, grab = 0;
    bool resizing = false;

    Playlist (Engine& en, int& sel) : e (en), selected (sel) {}
    float barW() const { return (float) (getWidth() - head) / kBars; }
    float rowH() const { return (float) (getHeight() - ruler) / kTracks; }
    int rowAt (int y) const { return juce::jlimit (0, kTracks - 1, (int) ((y - ruler) / rowH())); }
    int barAt (int x) const { return juce::jlimit (0, kBars - 1, (int) ((x - head) / barW())); }

    void paint (G& g) override
    {
        g.fillAll (ink::bg);
        g.setFont (11.0f);
        for (int b = 0; b < kBars; ++b)
        {
            const int x = head + (int) (b * barW());
            g.setColour (ink::line);
            g.drawVerticalLine (x, 0.0f, (float) getHeight());
            g.setColour (ink::muted);
            g.drawText (juce::String (b + 1), x + 3, 0, 24, ruler, juce::Justification::centredLeft);
        }
        for (int i = 0; i < kTracks; ++i)
        {
            auto& t = e.tracks[(size_t) i];
            const int y = ruler + (int) (i * rowH()), h = (int) rowH();
            g.setColour (i == selected ? ink::line : ink::card);
            g.fillRect (0, y, head - 2, h - 1);
            g.setColour (t.colour);
            g.fillRect (0, y, 4, h - 1);
            g.setColour (ink::text);
            g.setFont (12.0f);
            g.drawText (t.name, 12, y, 100, h, juce::Justification::centredLeft, true);
            pill (g, { 118, y + h / 2 - 9, 22, 18 }, "M", t.mute);
            pill (g, { 144, y + h / 2 - 9, 22, 18 }, "S", t.solo);
            g.setColour (ink::line);
            g.drawHorizontalLine (y + h - 1, 0.0f, (float) getWidth());
            for (auto& c : t.clips)
            {
                juce::Rectangle<float> r (head + c.start * barW() + 1, (float) y + 2, c.len * barW() - 2, (float) h - 5);
                g.setColour (t.colour.withAlpha (0.28f));
                g.fillRoundedRectangle (r, 5.0f);
                g.setColour (t.colour);
                g.drawRoundedRectangle (r, 5.0f, 1.0f);
                wave (g, t, c, r.reduced (2));
            }
        }
        const double step = e.stepSamples (e.sampleRate);
        g.setColour (juce::Colours::white);
        g.fillRect ((float) (head + e.cursor.pos / (step * kSteps) * barW()), 0.0f, 2.0f, (float) getHeight());
    }
    void wave (G& g, const Track& t, const Clip& c, juce::Rectangle<float> r)
    {
        const int n = t.audio.getNumSamples();
        if (n < 2) return;
        const double barSec = 240.0 / e.bpm;
        const float mid = r.getCentreY(), half = r.getHeight() / 2;
        for (float x = r.getX(); x < r.getRight(); x += 2)
        {
            double sec = (x - r.getX()) / barW() * barSec;
            if (! t.isLong())
            {
                const double stepSec = barSec / kSteps;
                const int s = (int) (sec / stepSec);
                if (! t.steps[s % kSteps]) continue;
                sec -= s * stepSec;
            }
            const int a = (int) (sec * t.rate);
            if (a >= n) continue;
            const int len = juce::jmin (n - a, juce::jmax (1, (int) (2.0 / barW() * barSec * t.rate)));
            const float peak = juce::jmin (1.0f, t.audio.getMagnitude (0, a, len));
            g.drawVerticalLine ((int) x, mid - peak * half, mid + peak * half + 1);
        }
    }
    void mouseDown (const juce::MouseEvent& m) override
    {
        dragTrack = dragClip = -1;
        if (m.y < ruler) { if (m.x >= head) seek (m.x); return; }
        const int i = rowAt (m.y);
        auto& t = e.tracks[(size_t) i];
        selected = i;
        if (m.x < head)
        {
            const juce::ScopedLock sl (e.lock);
            if (m.x >= 118 && m.x < 142) t.mute = ! t.mute;
            else if (m.x >= 144) t.solo = ! t.solo;
            else if (m.getNumberOfClicks() == 2 && pick) pick (i);
            repaint();
            return;
        }
        const int bar = barAt (m.x);
        const juce::ScopedLock sl (e.lock);
        const int k = t.clipAt (bar);
        if (m.mods.isPopupMenu()) { if (k >= 0) t.clips.erase (t.clips.begin() + k); repaint(); return; }
        dragTrack = i;
        if (k >= 0)
        {
            const auto& c = t.clips[(size_t) k];
            dragClip = k;
            resizing = m.x > head + (c.start + c.len) * barW() - 8;
            grab = bar - c.start;
        }
        else
        {
            t.clips.push_back ({ bar, juce::jmin (kBars - bar, e.barsFor (t)) });
            dragClip = (int) t.clips.size() - 1;
            resizing = false;
            grab = 0;
        }
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& m) override
    {
        if (dragTrack < 0) { if (m.getMouseDownY() < ruler && m.x >= head) seek (m.x); return; }
        const juce::ScopedLock sl (e.lock);
        auto& c = e.tracks[(size_t) dragTrack].clips[(size_t) dragClip];
        if (resizing) c.len = juce::jlimit (1, kBars - c.start, barAt (m.x) - c.start + 1);
        else c.start = juce::jlimit (0, kBars - c.len, barAt (m.x) - grab);
        repaint();
    }
    void seek (int x)
    {
        const juce::ScopedLock sl (e.lock);
        e.cursor.rewind();
        e.cursor.pos = barAt (x) * kSteps * e.stepSamples (e.sampleRate);
        repaint();
    }
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        const int i = rowAt (y);
        if (files.isEmpty() || ! e.load (i, juce::File (files[0]))) return;
        selected = i;
        const juce::ScopedLock sl (e.lock);
        auto& t = e.tracks[(size_t) i];
        const int bar = barAt (x);
        if (x >= head && t.clipAt (bar) < 0) t.clips.push_back ({ bar, juce::jmin (kBars - bar, e.barsFor (t)) });
        repaint();
    }
};

struct Rack : juce::Component
{
    Engine& e;
    bool value = true;
    std::function<void (int)> pick;
    Rack (Engine& en) : e (en) {}
    void paint (G& g) override
    {
        const float w = (getWidth() - 110) / (float) kSteps, h = getHeight() / (float) kTracks;
        for (int i = 0; i < kTracks; ++i)
        {
            auto& t = e.tracks[(size_t) i];
            g.setColour (ink::text);
            g.setFont (12.0f);
            g.drawText (t.name, 4, (int) (i * h), 100, (int) h, juce::Justification::centredLeft, true);
            for (int s = 0; s < kSteps; ++s)
            {
                g.setColour (t.steps[s] ? t.colour : (s / 4 % 2 ? ink::card : ink::line));
                g.fillRoundedRectangle (110 + s * w + 2, i * h + 2, w - 4, h - 4, 4.0f);
            }
        }
    }
    void mouseDown (const juce::MouseEvent& m) override { apply (m, true); }
    void mouseDrag (const juce::MouseEvent& m) override { apply (m, false); }
    void apply (const juce::MouseEvent& m, bool first)
    {
        const int i = (int) std::floor (m.y * kTracks / (float) juce::jmax (1, getHeight()));
        if (i < 0 || i >= kTracks) return;
        if (m.x < 110) { if (first && m.getNumberOfClicks() == 2 && pick) pick (i); return; }
        const int s = (int) ((m.x - 110) * kSteps / (float) juce::jmax (1, getWidth() - 110));
        if (s < 0 || s >= kSteps) return;
        const juce::ScopedLock sl (e.lock);
        auto& t = e.tracks[(size_t) i];
        if (first) value = ! t.steps[s];
        t.steps[s] = value;
        repaint();
    }
};

struct Mixer : juce::Component
{
    Engine& e;
    int strip = -1, zone = 0;
    Mixer (Engine& en) : e (en) {}
    float stripW() const { return getWidth() / (float) (kTracks + 1); }
    int faderTop() const { return 56; }
    int faderH() const { return juce::jmax (20, getHeight() - 56 - 56); }

    void paint (G& g) override
    {
        for (int i = 0; i <= kTracks; ++i)
        {
            const bool master = i == kTracks;
            Track* t = master ? nullptr : &e.tracks[(size_t) i];
            const auto colour = master ? ink::red : t->colour;
            const float vol = master ? e.master : t->vol;
            const float level = master ? e.masterLevel.load() : t->level.load();
            const int x = (int) (i * stripW()), w = (int) stripW();
            g.setColour (ink::card);
            g.fillRoundedRectangle ((float) x + 3, 0.0f, (float) w - 6, (float) getHeight(), 10.0f);
            g.setColour (colour);
            g.fillEllipse ((float) x + 10, 9.0f, 8.0f, 8.0f);
            g.setColour (ink::text);
            g.setFont (11.0f);
            g.drawText (master ? juce::String ("Master") : t->name, x + 22, 4, w - 28, 18, juce::Justification::centredLeft, true);
            if (! master)
            {
                const int mid = x + w / 2, half = w / 2 - 14;
                g.setColour (ink::bg);
                g.fillRoundedRectangle ((float) (mid - half), 36.0f, (float) (half * 2), 4.0f, 2.0f);
                g.setColour (ink::text);
                g.fillEllipse (mid + t->pan * half - 5, 33.0f, 10.0f, 10.0f);
            }
            const int top = faderTop(), h = faderH(), cx = x + w / 2 - 6;
            g.setColour (ink::bg);
            g.fillRoundedRectangle ((float) cx - 16, (float) top, 32.0f, (float) h, 9.0f);
            g.setColour (colour.withAlpha (0.35f));
            g.fillRoundedRectangle ((float) cx - 12, top + h * (1 - vol), 24.0f, h * vol, 6.0f);
            g.setColour (juce::Colours::white);
            g.fillRoundedRectangle ((float) cx - 20, top + h * (1 - vol) - 2, 40.0f, 5.0f, 2.0f);
            const float db = juce::Decibels::gainToDecibels (level, -60.0f);
            const float lh = h * juce::jlimit (0.0f, 1.0f, (db + 60) / 60);
            g.setColour (level >= 1.0f ? ink::red : ink::green);
            g.fillRect ((float) cx + 24, top + h - lh, 5.0f, lh);
            g.setColour (ink::text);
            g.drawText (vol > 0 ? juce::String (40 * std::log10 (vol / 0.75f), 1) + " dB" : juce::String ("-inf"), x, top + h + 6, w, 18, juce::Justification::centred);
            if (! master)
            {
                pill (g, { x + w / 2 - 28, getHeight() - 28, 26, 20 }, "M", t->mute);
                pill (g, { x + w / 2 + 2, getHeight() - 28, 26, 20 }, "S", t->solo);
            }
        }
    }
    void mouseDown (const juce::MouseEvent& m) override
    {
        strip = juce::jlimit (0, kTracks, (int) (m.x / stripW()));
        zone = m.y >= getHeight() - 30 ? 3 : m.y < 48 ? 1 : 2;
        if (zone == 3 && strip < kTracks)
        {
            const juce::ScopedLock sl (e.lock);
            auto& t = e.tracks[(size_t) strip];
            if (m.x - strip * stripW() < stripW() / 2) t.mute = ! t.mute; else t.solo = ! t.solo;
            repaint();
        }
        else mouseDrag (m);
    }
    void mouseDrag (const juce::MouseEvent& m) override
    {
        if (strip < 0 || zone == 3) return;
        const juce::ScopedLock sl (e.lock);
        if (zone == 1)
        {
            if (strip < kTracks) e.tracks[(size_t) strip].pan = juce::jlimit (-1.0f, 1.0f, (m.x - (strip + 0.5f) * stripW()) / (stripW() / 2 - 14));
        }
        else
        {
            const float v = juce::jlimit (0.0f, 1.0f, 1.0f - (m.y - faderTop()) / (float) faderH());
            (strip == kTracks ? e.master : e.tracks[(size_t) strip].vol) = v;
        }
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& m) override
    {
        const juce::ScopedLock sl (e.lock);
        if (m.y < 48) { if (strip >= 0 && strip < kTracks) e.tracks[(size_t) strip].pan = 0; }
        else if (strip >= 0 && m.y < getHeight() - 30) (strip == kTracks ? e.master : e.tracks[(size_t) strip].vol) = 0.75f;
        repaint();
    }
};
}
