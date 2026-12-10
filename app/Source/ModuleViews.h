#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <meterbar/Modules.hpp>
#include <meterbar/Fft.hpp>
#include <meterbar/ColorMap.hpp>
#include <BinaryData.h>
#include "Theme.h"
#include "TextPop.h"
// Data prepared once per frame by MainComponent, drawn by every module view.
struct AnalysisData {
    const meterbar::PresetState* st = nullptr;
    Theme theme; meterbar::ColorMap cmap;
    std::vector<float> spectrumDb;           // smoothed + tilted dB per bin
    const meterbar::SpectrogramHistory* spectrogram = nullptr;
    std::vector<float> waveCh1, waveCh2;     // scrolling peak columns 0..1
    std::vector<float> waveMin1, waveMax1, waveMin2, waveMax2; // v0.29.0: signed per-column extremes — the waveform draws the actual trace from these
    float pulseEnv = 0;                      // v0.29.0: the shared beat-pulse envelope (core PulseShaper output, intensity gain already applied) 0..1
    std::vector<float> latestL, latestR;     // recent samples (scope / stereo)
    double loudDb = -120, peakLin = 0; meterbar::StereoFrame stereo;
    double loudDbL = -120, loudDbR = -120;   // v0.15: per-channel display levels for the vertical loudness bars
    double loudPeakDbL = -120, loudPeakDbR = -120; // v0.15: per-channel peak holds (dBFS)
    double loudIntegrated = -120, loudShortTerm = -120, loudTruePeakDb = -120; // v0.16 loudness pack
    float beatGlow = 0;                      // v0.16: onset envelope 0..1 (Beat Pulse + mascot)
    // v0.26.0: auto-BPM grid (core BeatTracker, fed in AudioEngine,
    // copied here per frame by MainComponent). beatAges are the
    // recent grid beats, most recent first, ages ascending.
    // v0.26.1: the grid carries NO bar count — Jackson's field call:
    // the tracker cannot reliably know which beat is beat 1, so
    // the displays mark every beat alike and assert nothing about
    // beat 1. (The core still counts internally; nothing here
    // reads a count any more.)
    bool beatLocked = false; float beatBpm = 0; float beatConfidence = 0;
    int beatSig = 0; // beatSig: 0 = 4/4, 1 = 3/4, 2 = 6/8 (mirrors PresetState::beatTimeSignature)
    float beatPulseEnv = 0; // tracker envelope on ANY grid beat (scope dot)
    float beatPhase = 0;    // v0.27.0 (item 13): position inside the current grid pulse, 0..1 (0 = on the beat) — the scope's phase marker locks to this
    std::vector<float> beatAges;
    // v0.28.1: the counts cross into the frame again — but ONLY as
    // emphasis support for the core's evidence-proven downbeat
    // (BeatTracker::downbeatCount). beatDownbeat is 0 whenever the
    // accent evidence has not proven a phase, and in that case the
    // overlays draw every beat alike, exactly as v0.26.1 ruled.
    // When it is non-zero, beats whose count matches get the
    // emphasised marker; counts are NEVER drawn as numbers.
    std::vector<int> beatCounts;
    int beatDownbeat = 0;
    float waveSecPerColumn = 0;              // waveform overlay timebase (seconds per history column)
    float sgSecPerRow = 0;                   // spectrogram overlay timebase (seconds per history row)
    float sgResScale = 1.f;                  // v0.28.6: spectrogram cache resolution scale (Performance EffectiveLimits::sgScale, fed by MainComponent)
    std::vector<float> scopeBuf; float scopeFreq = 0;
    std::vector<float> scopeLow, scopeMid, scopeHigh; // v0.20.0: true 3-band split of scopeBuf (core splitScopeBands) for Multi
    double sampleRate = 48000;
};
class ModuleView : public juce::Component {
public:
    enum class Kind { Spectrum, Spectrogram, Waveform, Loudness, Stereometer, Oscilloscope };
    Kind kind; const AnalysisData* data = nullptr;
    int flexIndex = 0; // v0.15: index into PresetState::moduleFlex (display order)
    // v0.26.0: the Waveform view alone intercepts clicks — the
    // time-signature chip at its bottom-right is clickable (every
    // other view keeps the family's fall-through behaviour).
    // v0.27.0: the Spectrum view also intercepts now — for the
    // hover-frequency readout (item 14); it still lets clicks fall
    // through to children (none) the same way.
    explicit ModuleView(Kind k) : kind(k) { setInterceptsMouseClicks(k == Kind::Waveform || k == Kind::Spectrum, false); setOpaque(false); }
    std::function<void()> onSigCycle; // v0.26.0: MainComponent wires the chip click (cycle 4/4 -> 3/4 -> 6/8)
    void mouseDown(const juce::MouseEvent& e) override {
        if (kind == Kind::Waveform && onSigCycle) {
            auto plot = getLocalBounds().toFloat().reduced(4).withTrimmedTop(14);
            if (sigChipRect(plot).contains(e.position)) onSigCycle();
        }
    }
    // v0.27.0 (item 14): SPECTRUM HOVER — the exact frequency under
    // the cursor, through the same xToFreq mapping the axis is
    // drawn with (all three scales), shown by drawSpectrum.
    void mouseMove(const juce::MouseEvent& e) override {
        if (kind != Kind::Spectrum || !data || !data->st) return;
        auto plot = getLocalBounds().toFloat().reduced(4).withTrimmedTop(14);
        if (plot.contains(e.position)) {
            const double sr = data->sampleRate > 0 ? data->sampleRate : 48000.0;
            const double maxF = std::min(20000.0, sr * 0.5);
            const float frac = juce::jlimit(0.f, 1.f, (e.position.x - plot.getX()) / std::max(1.f, plot.getWidth()));
            hoverFreq_ = meterbar::SpectrumAnalyser::xToFreq(frac, 20.0, maxF, data->st->fftScale);
            hoverPos_ = e.position;
        } else hoverFreq_ = -1;
        repaint();
    }
    void mouseExit(const juce::MouseEvent&) override { hoverFreq_ = -1; repaint(); }
    double hoverFreq_ = -1; juce::Point<float> hoverPos_;
    double stereoHueRot_ = 0; // v0.28.1: Rainbow stereometer hue rotation, advanced per draw
    // The chip's rect inside a plot area — shared by the waveform's
    // paint and its click test so the two can never drift apart.
    static juce::Rectangle<float> sigChipRect(juce::Rectangle<float> plot) {
        return { plot.getRight() - 66.f, plot.getBottom() - 15.f, 62.f, 13.f };
    }
    // TEXT POP (v0.26.0; rebuilt v0.26.1): every text in the module
    // draws through textpop::draw (TextPop.h) — a hard offset
    // duplicate in the contrasting colour behind the letters, the
    // effect in Jackson's reference picture. v0.26.0's version (a
    // 1 px black copy at 85% alpha, armed only when
    // backgroundOpacity < 1) read as "not implemented" in his
    // field test; the shared helper fixes the offset, the alpha,
    // the colour and the coverage, and draws unconditionally.
    // The caller sets the font before calling, as with drawText.
    void drawPoppedText(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r,
                        juce::Justification j, juce::Colour colour) {
        textpop::draw(g, text, r, j, colour);
    }
    // v0.28.0: the meter-readout variant — BLACK back copy (Jackson,
    // 2026-11-02 21:54 PT: the white-back build "looks pretty bad"
    // on these labels). Used ONLY by the readout labels he named:
    // loudness L/R, the waveform chip, the stereometer bottom line,
    // the oscilloscope and spectrum bottom text.
    void drawBlackBackText(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r,
                           juce::Justification j, juce::Colour colour) {
        textpop::drawBlackBack(g, text, r, j, colour);
    }
    // v0.28.6: SINGLE draw — no pop at all (Jackson's feel-fixes
    // ask for the Loudness readout column: "remove the double text
    // for the number of lufs and the text below that").
    void drawSingleText(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r,
                        juce::Justification j, juce::Colour colour) {
        textpop::drawSingle(g, text, r, j, colour);
    }
    juce::Image sgCache; // spectrogram render cache (v0.11)
    // v0.20.2: what the cache was last rendered FROM — drawSpectrogram
    // skips its re-render while every input in this signature is
    // unchanged (see there). -1 / NaN sentinels force the first render.
    int sgRenderedHead = -1; int sgRenderedBins = -1; float sgRenderedFade = -1.f;
    meterbar::FreqScale sgRenderedScale = (meterbar::FreqScale)-1;
    bool sgRenderedVert = false; double sgRenderedSr = 0;
    int sgRenderedColorMap = -1;
    float sgRenderedResScale = -1.f; // v0.28.6: the res scale the cache was rendered at (a perf step-down re-renders even if the pixel size coincides)
    void paint(juce::Graphics& g) override {
        if (!data || !data->st) return;
        auto& st = *data->st; auto& th = data->theme; auto r = getLocalBounds().toFloat();
        // v0.13: the section background honours the Background Opacity
        // setting — below 1.0 the (non-opaque) window lets the desktop
        // show through the panel fill. Traces/text stay full alpha.
        const float bgOp = juce::jlimit(0.15f, 1.0f, st.backgroundOpacity);
        // v0.16: panels paint the selected Background Style (Flat keeps
        // the exact old th.panel fill).
        if (st.backgroundStyle == meterbar::BackgroundStyle::Flat) g.fillAll(th.panel.withAlpha(bgOp));
        else fillStyledBackground(g, r, st.backgroundStyle, th, bgOp);
        // v0.12: softer chrome — rounded border in the theme border colour,
        // and a header that wears the module's own accent: a colour dot +
        // the title in that accent (thin caps feel, bold 10pt).
        g.setColour(th.border); g.drawRoundedRectangle(r.reduced(0.5f), 6.f, 1.f);
        // v0.16 Beat Pulse, v0.29.0 STRENGTHENED (Jackson, 2026-12-10:
        // "more pulsations — for colors and visual impact"): the panel
        // now swells on the SHARED shaped envelope (data->pulseEnv —
        // BeatPulse strength x the Pulse intensity setting, re-timed
        // by the core PulseShaper: fast attack, ~200 ms settle,
        // frame-change clamped so it can never strobe). The accent
        // tint is ~3x the old whisper at full envelope and the border
        // flares brighter and thicker; the frame's theme colours were
        // already pulse-modulated by MainComponent, so the header,
        // accents and traces below breathe with the same envelope.
        // Readout TEXT is never modulated — numbers stay put.
        if (st.beatPulseEnabled && data->pulseEnv > 0.01f) {
            auto acc0 = th.moduleAccent((int)kind);
            g.setColour(acc0.withAlpha(0.16f * data->pulseEnv));
            g.fillRoundedRectangle(r.reduced(1.f), 6.f);
            g.setColour(acc0.brighter(0.5f).withAlpha(0.85f * data->pulseEnv));
            g.drawRoundedRectangle(r.reduced(0.5f), 6.f, 1.f + 1.6f * data->pulseEnv);
        }
        juce::String title = kind == Kind::Spectrum ? "Spectrum" : kind == Kind::Spectrogram ? "Spectrogram" :
            kind == Kind::Waveform ? "Waveform" : kind == Kind::Loudness ? "Loudness" :
            kind == Kind::Stereometer ? "Stereometer" : "Oscilloscope";
        auto acc = th.moduleAccent((int)kind);
        auto hdr = r.reduced(4).removeFromTop(13);
        g.setColour(acc); g.fillEllipse(hdr.getX() + 1, hdr.getCentreY() - 2.5f, 5.f, 5.f);
        g.setFont(juce::Font(10.f, juce::Font::bold));
        drawPoppedText(g, title.toUpperCase(), hdr.withTrimmedLeft(10), juce::Justification::topLeft, acc);
        // v0.27.0 (item 19): the BPM sections of the WAVEFORM and
        // OSCILLOSCOPE bump visually when the beat is believed to
        // be there — the plot swells by up to ~1.5 px and the
        // section border flares, both driven by the grid's
        // any-beat envelope (fast attack in the tracker, ~100 ms
        // decay), so the bump lands ON the beat and settles.
        const float beatBump = (kind == Kind::Waveform || kind == Kind::Oscilloscope) && data->beatLocked
            ? juce::jlimit(0.f, 1.f, data->beatPulseEnv) : 0.f;
        if (beatBump > 0.01f) {
            g.setColour(acc.withAlpha(0.30f * beatBump));
            g.drawRoundedRectangle(r.reduced(0.5f), 6.f, 1.f + 1.6f * beatBump);
        }
        auto plot = r.reduced(4).withTrimmedTop(14);
        if (beatBump > 0.01f) plot = plot.expanded(1.5f * beatBump, 1.0f * beatBump);
        switch (kind) {
        case Kind::Spectrum: drawSpectrum(g, plot, st); break;
        case Kind::Spectrogram: drawSpectrogram(g, plot, st); break;
        case Kind::Waveform: drawWaveform(g, plot, st); break;
        case Kind::Loudness: drawLoudness(g, plot, st); break;
        case Kind::Stereometer: drawStereo(g, plot, st); break;
        case Kind::Oscilloscope: drawScope(g, plot, st); break;
        }
    }
private:
    static float dbToY(float db, juce::Rectangle<float> p) { // -90..0 dB window
        return p.getBottom() - juce::jmap(juce::jlimit(-90.f, 0.f, db), -90.f, 0.f, 0.f, p.getHeight());
    }
    void drawSpectrum(juce::Graphics& g, juce::Rectangle<float> p, const meterbar::PresetState& st) {
        auto& th = data->theme; int nb = (int)data->spectrumDb.size(); if (nb < 2) return;
        // faint level grid (-30 / -60 dB) so the trace reads against something
        g.setColour(th.grid.withAlpha(0.35f));
        for (float gdb : { -30.f, -60.f }) { float gy = dbToY(gdb, p); g.drawLine(p.getX(), gy, p.getRight(), gy, 0.5f); }
        if (st.spectrumShowTarget) { // flat target line at the tilt-compensated 0 line
            g.setColour(th.warn.withAlpha(0.7f)); float y = dbToY(-18.f, p); g.drawLine(p.getX(), y, p.getRight(), y, 1.f);
        }
        // v0.12: exact pixel->bin mapping via the DSP core's tested freqToX
        // (the old ^2.2 power approximation ignored the Mel/Linear scales and
        // misplaced peaks vs the scale the analyser actually uses). freqToX
        // is monotonic in bin frequency, so one walking pass builds the LUT.
        const double sr = data->sampleRate > 0 ? data->sampleRate : 48000.0;
        const double maxF = std::min(20000.0, sr * 0.5);
        const int fftSz = (nb - 1) * 2, W = (int)p.getWidth();
        std::vector<int> binAt((size_t)std::max(1, W), 1);
        for (int px = 0, b = 1; px < W; ++px) {
            float fx = (float)px / (float)W;
            while (b < nb - 1 && meterbar::SpectrumAnalyser::freqToX(
                       meterbar::SpectrumAnalyser::binFreq(b + 1, fftSz, sr), 20.0, maxF, st.fftScale) <= fx) ++b;
            binAt[(size_t)px] = b;
        }
        auto style = st.spectrumStyle;
        juce::Path path; bool started = false;
        int bars = 48;
        // v0.13: per-bin colour from the DSP spectrumColor() — by LEVEL
        // (quiet = cool violet, loud = hot red; Jackson: "the higher it is
        // the redder it is"), by FREQUENCY (palette gradient across the
        // axis), or a BLEND of both. ColorMap mode keeps the classic
        // selected-ColorMap behaviour. The accent trace still strokes on top.
        // v0.14: the LEVEL fed to the heat ramp now comes from
        // spectrumLevelHeatT() (a 1.35 power curve over the dB window), not
        // the old linear map — programme bins live in the top of the -90..0
        // window, so linear mapping rendered a loud tone almost entirely
        // orange/red and the cool half never showed.
        // v0.17: ColorMap mode joins the same level language — DSP
        // spectrumMapColour feeds the selected map with spectrumLevelHeatT
        // instead of the old plain linear level, which bunched musical
        // bars into the map's middle (and, through the broken LUT index
        // fixed in this version, rendered one hue entirely). With Rainbow
        // selected a bar's colour now follows its own height through the
        // rainbow: quiet = cool end, loudest = red.
        auto specColour = [&](float db, int px, int bin) {
            if (st.spectrumColorMode == meterbar::SpectrumColorMode::ColorMap) {
                auto mc = meterbar::spectrumMapColour(data->cmap, db);
                return juce::Colour(mc.r, mc.g, mc.b);
            }
            if (st.spectrumColorMode == meterbar::SpectrumColorMode::Chroma) {
                // v0.16 Chroma: colour = pitch class of the bin's frequency
                auto c = meterbar::chromaRgb((float)meterbar::SpectrumAnalyser::binFreq(bin, fftSz, sr),
                                             meterbar::spectrumLevelHeatT(db));
                return juce::Colour(c.r, c.g, c.b);
            }
            auto c = meterbar::spectrumColor(st.spectrumColorMode, meterbar::spectrumLevelHeatT(db), W > 1 ? (float)px / (float)(W - 1) : 0.f);
            return juce::Colour(c.r, c.g, c.b);
        };
        // v0.16: optional 1/6-octave smoothing of the DRAWN curve (display-only).
        std::vector<float> smoothBuf; const std::vector<float>* drawSrc = &data->spectrumDb;
        if (st.spectrumSixthOctave) { smoothBuf = meterbar::smoothSixthOctave(data->spectrumDb, fftSz, sr); drawSrc = &smoothBuf; }
        // v0.15: DISPLAY tilt (Pro-Q style slope compensation) is applied
        // HERE, to the drawn values only — data->spectrumDb itself (which
        // the spectrogram also consumes) is never modified. Pivot 1 kHz.
        auto drawnDb = [&](int bin) {
            double f = meterbar::SpectrumAnalyser::binFreq(bin, fftSz, sr);
            return (*drawSrc)[(size_t)bin] + meterbar::spectrumDisplayTiltCompDb(f, st.spectrumDisplayTiltDb);
        };
        for (int px = 0; px < W; ++px) {
            int bin = binAt[(size_t)px];
            float db = drawnDb(bin);
            // v0.26.0 (Jackson: the subs "look like a block of
            // sound" even though songs have little below 40 Hz):
            // on the log axis the whole 20-40 Hz span covers ~10%
            // of the width but holds only bins 1-3, so the stepped
            // bin LUT painted those few values as one flat block.
            // Below 40 Hz the pixel now samples the spectrum at
            // its TRUE frequency — linear interpolation between
            // the neighbouring bins in log-frequency — so real
            // sub content shows its actual shape (a 30 Hz tone is
            // a hill, silence is the floor) while the rest of the
            // axis keeps the exact stepped look it always had.
            if (W > 0) {
                const float fx = (float)px / (float)W;
                const float freq = meterbar::SpectrumAnalyser::xToFreq(fx, 20.0, maxF, st.fftScale);
                if (freq < 40.f && nb > 3) {
                    const float fb = juce::jlimit(1.f, (float)nb - 1.001f, freq * (float)fftSz / (float)sr);
                    const int b0 = (int)std::floor(fb);
                    const float t = fb - (float)b0;
                    db = (*drawSrc)[(size_t)b0] * (1.f - t) + (*drawSrc)[(size_t)b0 + 1] * t
                         + meterbar::spectrumDisplayTiltCompDb(freq, st.spectrumDisplayTiltDb);
                    bin = b0;
                }
            }
            float y = dbToY(db, p); float x = p.getX() + px;
            if (style == meterbar::PresetState::SpectrumStyle::Bars || style == meterbar::PresetState::SpectrumStyle::Both) {
                int bw = std::max(1, (int)p.getWidth() / bars);
                if (px % bw == 0) { g.setColour(specColour(db, px, bin)); g.fillRect(x, y, (float)bw - 1, p.getBottom() - y); }
            }
            if (style == meterbar::PresetState::SpectrumStyle::Fft || style == meterbar::PresetState::SpectrumStyle::Both ||
                style == meterbar::PresetState::SpectrumStyle::Color) {
                g.setColour(specColour(db, px, bin)); g.fillRect(x, y, 1.f, 2.f);
                if (!started) { path.startNewSubPath(x, y); started = true; } else path.lineTo(x, y);
            }
        }
        if (style == meterbar::PresetState::SpectrumStyle::Fft || style == meterbar::PresetState::SpectrumStyle::Both) {
            // v0.27.0 (item 15): the FFT line is no longer stroked
            // in ONE accent colour — it is drawn as per-pixel
            // segments whose colour runs the rich multi-hue
            // frequency ramp (violet lows -> teal -> green ->
            // yellow -> orange -> red highs, the spectrumHeat
            // palette by frequency), so the line beneath the fills
            // is as colourful as the fills themselves.
            auto& pts = path; (void)pts;
            float prevX = 0, prevY = 0; bool havePrev = false;
            for (int px = 0; px < W; ++px) {
                const int bin = binAt[(size_t)px];
                const float y = dbToY(drawnDb(bin), p); const float x = p.getX() + px;
                if (havePrev) {
                    auto hc = meterbar::spectrumColor(meterbar::SpectrumColorMode::Frequency,
                                                      meterbar::spectrumLevelHeatT(drawnDb(bin)),
                                                      W > 1 ? (float)px / (float)(W - 1) : 0.f);
                    g.setColour(juce::Colour(hc.r, hc.g, hc.b));
                    g.drawLine(prevX, prevY, x, y, 1.4f);
                }
                prevX = x; prevY = y; havePrev = true;
            }
        }
        g.setFont(9.f);
        drawBlackBackText(g, "20", p.removeFromBottom(10), juce::Justification::bottomLeft, th.dim);
        drawBlackBackText(g, "20k", p, juce::Justification::bottomRight, th.dim);
        // v0.27.0 (item 14): hover readout — a hairline at the
        // cursor plus the EXACT frequency under it.
        if (hoverFreq_ > 0) {
            g.setColour(th.text.withAlpha(0.35f));
            g.drawLine(hoverPos_.x, p.getY(), hoverPos_.x, p.getBottom(), 0.75f);
            const juce::String ftxt = hoverFreq_ < 1000.0
                ? juce::String((int)std::lround(hoverFreq_)) + " Hz"
                : juce::String(hoverFreq_ / 1000.0, 2) + " kHz";
            g.setFont(juce::Font(10.f, juce::Font::bold));
            auto tr = juce::Rectangle<float>(juce::jmin(hoverPos_.x + 6.f, p.getRight() - 64.f), p.getY() + 2.f, 62.f, 13.f);
            drawPoppedText(g, ftxt, tr, juce::Justification::topLeft, th.text);
        }
    }
    // Level heat adapter (v0.14): the DSP spectrumHeat ramp — the full
    // palette (violet -> teal -> green -> yellow -> orange -> hot red) —
    // shared by the waveform and oscilloscope so every trace module speaks
    // the same colour language as the spectrum's Level mode.
    static juce::Colour levelHeat(float t) {
        auto c = meterbar::spectrumHeat(juce::jlimit(0.f, 1.f, t));
        return juce::Colour(c.r, c.g, c.b);
    }
    // Spectrogram heat: the SELECTED Color Map's LUT with the low end
    // pulled toward black so silence stays dark. v0.14 replaced the old
    // private maroon-red ramp with the fixed spectrumHeat palette — and
    // silently dropped the colour-map feed, so Menu -> Color Map stopped
    // changing anything on the default settings (Jackson's v0.15 bug
    // report). v0.15 restores the feed via DSP spectrogramMapColour; the
    // default map "Midnight Kids" IS the v0.14 palette as a LUT, so the
    // approved look is unchanged until a different map is picked.
    static juce::Colour heatColour(const meterbar::ColorMap& cm, float t) {
        auto c = meterbar::spectrogramMapColour(cm, t);
        return juce::Colour(c.r, c.g, c.b);
    }
    void drawSpectrogram(juce::Graphics& g, juce::Rectangle<float> p, const meterbar::PresetState& st) {
        auto* sg = data->spectrogram; if (!sg || sg->bins() == 0) return;
        bool vert = st.spectrogramOrientation == meterbar::Orientation::Vertical;
        // v0.11: render into a cached image, then one blit. The old
        // per-cell fillRect storm (thousands per frame) could starve mouse
        // events during window moves on the UI thread.
        // v0.27.0 (item 14): the cache is now FULL resolution (was
        // half) — the direct BitmapData writes below made the extra
        // cells cheap, and the spectrogram reads visibly finer.
        // v0.28.6: the cache size is the plot size scaled by the
        // Performance res scale (1.0 Full / 0.5 Low-End): under
        // Low-End the cache holds a quarter of the pixels and the
        // blit stretches it back — smooth, not blocky, because the
        // render below samples the history BILINEARLY (see there).
        const float resScale = juce::jlimit(0.25f, 1.0f, data->sgResScale);
        int iw = std::max(1, (int)((float)(int)p.getWidth() * resScale)), ih = std::max(1, (int)((float)(int)p.getHeight() * resScale));
        bool freshCache = false;
        if (!sgCache.isValid() || sgCache.getWidth() != iw || sgCache.getHeight() != ih) {
            sgCache = juce::Image(juce::Image::RGB, iw, ih, true);
            freshCache = true;
        }
        // v0.20.0 (item i): the frequency axis uses the DSP core's exact
        // binAtX mapping (the same walk the spectrum view's LUT uses) —
        // the old code indexed bins LINEARLY here, so the spectrogram's
        // frequency axis disagreed with the spectrum's under Log/Mel.
        const double srSg = data->sampleRate > 0 ? data->sampleRate : 48000.0;
        const double maxFSg = std::min(20000.0, srSg * 0.5);
        const int fftSg = (sg->bins() - 1) * 2;
        const int axisPx = vert ? iw : ih;
        // v0.28.6: the axis LUT now carries the FRACTIONAL bin
        // position (the exact inverse of the scale mapping:
        // xToFreq, then freq -> bin as a real number) instead of
        // binAtX's truncated integer bin — the render loop feeds
        // it to the core's bilinear sampler, so neighbouring
        // pixels blend neighbouring bins instead of repeating one
        // bin across a hard-edged block.
        std::vector<float> binPos((size_t)std::max(1, axisPx), 1.f);
        for (int a = 0; a < axisPx; ++a) {
            const float frac = vert ? (float)a / (float)axisPx
                                    : 1.f - (float)a / (float)axisPx; // y axis: top = highest freq
            binPos[(size_t)a] = (float)(meterbar::SpectrumAnalyser::xToFreq(frac, 20.0, maxFSg, st.fftScale) * (double)fftSg / srSg);
        }
        // v0.20.2 (freeze-audit suspect 3): two changes, same output.
        // (1) SKIP the re-render while every input the cache depends on
        // is unchanged — history head, fade, FFT scale, sample rate,
        // orientation, colour map, cache size. History rows advance at
        // the Linked Speed rate (at 60 fps and speed 1 a row lands only
        // every few frames), so most frames previously re-rendered an
        // IDENTICAL image cell by cell; now they just blit. (The age
        // mapping is a pure function of the head — when the head has
        // not moved, no cell's source row has changed.)
        // (2) When a re-render does happen, write pixels DIRECTLY via
        // BitmapData instead of setColour + fillRect(1x1) per cell,
        // which walked the whole Graphics state machine iw*ih times.
        // heatColour is fully opaque and the cache is RGB, so a direct
        // write stores exactly the bytes the fill produced.
        const int headNow = sg->head();
        // v0.27.0 (item 14): `fade` is no longer an input — the
        // spectrogram does not fade older rows at all any more.
        const bool inputsChanged = freshCache || headNow != sgRenderedHead
            || sg->bins() != sgRenderedBins
            || st.fftScale != sgRenderedScale
            || vert != sgRenderedVert || srSg != sgRenderedSr
            || (int)st.colorMap != sgRenderedColorMap
            || resScale != sgRenderedResScale;
        if (inputsChanged) {
            juce::Image::BitmapData bd(sgCache, juce::Image::BitmapData::writeOnly);
            for (int x = 0; x < iw; ++x) for (int y = 0; y < ih; ++y) {
                // v0.28.6: FRACTIONAL age + bin, bilinearly sampled
                // (core spectrogramSampleBilinear) — the blockiness
                // fix. Pixel centres map to the history grid at
                // (coord + 0.5)/size * cells - 0.5, so an integer
                // grid point still samples its own cell exactly.
                const float ageF = vert ? ((float)y + 0.5f) / (float)ih * (float)sg->rows() - 0.5f
                                        : ((float)x + 0.5f) / (float)iw * (float)sg->rows() - 0.5f;
                const float binF = vert ? binPos[(size_t)x] : binPos[(size_t)y];
                float db = meterbar::spectrogramSampleBilinear(*sg, ageF, binF);
                // v0.15: the spectrogram has its OWN sensitivity mapping
                // (DSP spectrogramLevelT) — at the trim where the other
                // modules peak properly, strong bins reach the RED band.
                // v0.17: the window is linear -70..-4 dB, so a cell's
                // level sweeps the FULL selected colour map (quiet =
                // cool end, loudest = red) — and the map lookup itself
                // was fixed (it returned the map's first colour at every
                // level below full scale; see ColorMap::at).
                // v0.27.0 (item 14): NO fade — a cell's colour is its
                // level, at every age (Jackson removed the fade-away
                // behaviour and its setting outright).
                float t = juce::jlimit(0.f, 1.f, meterbar::spectrogramLevelT(db));
                bd.setPixelColour(x, y, heatColour(data->cmap, t));
            }
            sgRenderedHead = headNow; sgRenderedBins = sg->bins();
            sgRenderedScale = st.fftScale;
            sgRenderedVert = vert; sgRenderedSr = srSg; sgRenderedColorMap = (int)st.colorMap;
            sgRenderedResScale = resScale;
        }
        g.drawImage(sgCache, p);
        // v0.26.0: the same beat grid over the spectrogram. Age in
        // the render maps x (horizontal) or y (vertical) linearly
        // across the plot — the overlay follows that exact mapping
        // (sgSecPerRow is MainComponent's estimate of the history's
        // row cadence), so a beat line tracks the spectrogram's own
        // scrolling. Drawn over the blit, live each paint — the
        // cached image and its skip logic are untouched.
        if (data->beatLocked && data->sgSecPerRow > 0.f && !data->beatAges.empty()) {
            const float confA = 0.30f + 0.70f * juce::jlimit(0.f, 1.f, data->beatConfidence);
            for (size_t i = 0; i < data->beatAges.size(); ++i) {
                const float rowsAgo = data->beatAges[i] / data->sgSecPerRow;
                if (rowsAgo > (float)sg->rows()) break;
                const float frac = rowsAgo / (float)sg->rows();
                // v0.26.1: every beat the same line — no beat is
                // singled out as beat 1 (see FrameData note).
                // v0.28.1: unless the core's accent evidence has
                // PROVEN the phase (beatDownbeat > 0) — then the
                // proven downbeat's line is brighter and thicker,
                // the same emphasis as the waveform's.
                const bool isDb = data->beatDownbeat > 0 && i < data->beatCounts.size()
                                  && data->beatCounts[i] == data->beatDownbeat;
                g.setColour(data->theme.dim.withAlpha((isDb ? 0.85f : 0.45f) * confA));
                if (vert) { const float y = p.getY() + frac * p.getHeight(); g.drawLine(p.getX(), y, p.getRight(), y, isDb ? 1.8f : 1.0f); }
                else { const float x = p.getX() + frac * p.getWidth(); g.drawLine(x, p.getY(), x, p.getBottom(), isDb ? 1.8f : 1.0f); }
            }
        }
    }
    void drawWaveform(juce::Graphics& g, juce::Rectangle<float> p, const meterbar::PresetState& st) {
        auto& th = data->theme; int n = (int)data->waveCh1.size(); if (n == 0) return;
        float midY = p.getCentreY();
        // v0.29.0 (Jackson, 2026-12-10: "can that be in an actual
        // waveform and not bars?"): the view now draws the ACTUAL
        // WAVEFORM — each column fills the span between the signal's
        // real signed min and max in that column (core
        // WaveformHistory min/max, mapped through the core's
        // sign-preserving sqrt display curve), so contiguous columns
        // form the continuous silhouette of the signal itself,
        // asymmetric above/below the centre line exactly like the
        // audio. The pre-v0.29.0 view filled a symmetric bar from
        // the unsigned peak alone — bars, not a waveform. Per-column
        // colour still follows the peak on the shared level-heat
        // palette (v0.14), and the whole trace brightens with the
        // shared beat pulse (v0.29.0). Cost is unchanged: one
        // fillRect per pixel column per channel, exactly the bars'
        // call count — the spans just have real tops and bottoms.
        g.setColour(th.dim.withAlpha(0.5f)); g.drawLine(p.getX(), midY, p.getRight(), midY, 0.5f); // centre line, the scope's convention
        const float halfH = p.getHeight() * 0.5f;
        const bool haveMinMax = (int)data->waveMin1.size() == n && (int)data->waveMax1.size() == n;
        const float pulseBright = 0.4f * data->pulseEnv;
        // Channel 2 first (behind): its own silhouette in the module
        // accent, replacing the old 2 px centre band.
        if (!data->waveCh2.empty() && (int)data->waveMin2.size() == n && (int)data->waveMax2.size() == n) {
            g.setColour(th.moduleAccent((int)Kind::Waveform).withAlpha(0.55f));
            for (int x = 0; x < (int)p.getWidth(); ++x) {
                int i = (int)((float)x / p.getWidth() * (n - 1));
                float yTop, yBot;
                meterbar::waveformColumnSpan(data->waveMin2[i], data->waveMax2[i], midY, halfH, yTop, yBot);
                g.fillRect(p.getX() + x, yTop, 1.f, juce::jmax(1.f, yBot - yTop));
            }
        }
        for (int x = 0; x < (int)p.getWidth(); ++x) {
            int i = (int)((float)x / p.getWidth() * (n - 1));
            float v = juce::jlimit(0.f, 1.f, data->waveCh1[i]);
            // Colour follows amplitude on the same sqrt curve as the height
            // (MiniMeters-style: wider/louder = hotter colour).
            // v0.14: per-column peak HEAT from the shared full palette
            // (spectrumHeat) instead of the palette gradient — a loud
            // column now climbs violet -> teal -> green -> yellow ->
            // orange -> red with its peak, like every other trace module.
            auto c = levelHeat(std::sqrt(v));
            if (pulseBright > 0.01f) c = c.brighter(pulseBright);
            g.setColour(c);
            float yTop, yBot;
            if (haveMinMax) {
                meterbar::waveformColumnSpan(data->waveMin1[i], data->waveMax1[i], midY, halfH, yTop, yBot);
            } else { // no extremes in the frame (cannot happen via MainComponent; keeps the view total)
                float h = juce::jmax(1.f, std::sqrt(v) * halfH);
                yTop = midY - h; yBot = midY + h;
            }
            g.fillRect(p.getX() + x, yTop, 1.f, juce::jmax(1.f, yBot - yTop));
        }
        // v0.26.0: the auto-BPM beat grid over the waveform (Jackson,
        // 2026-11-02). The history's timebase is columns advancing
        // per UI frame (waveSecPerColumn, computed by MainComponent
        // from the same cadence), the newest column is the right
        // edge, and the tracker hands over each recent beat's age —
        // so a beat line sits exactly over the kick that made it.
        // v0.26.1: every beat draws the SAME tick — no count numbers,
        // no full-height "downbeat". Jackson's field call: the
        // tracker cannot reliably tell which beat is beat 1, so the
        // grid marks beats in general and asserts nothing about 1.
        // Line alpha still rides the grid's confidence.
        if (data->beatLocked && data->waveSecPerColumn > 0.f && !data->beatAges.empty()) {
            const float cols = (float)n;
            const float confA = 0.30f + 0.70f * juce::jlimit(0.f, 1.f, data->beatConfidence);
            const float top = p.getY() + p.getHeight() * 0.12f;
            for (size_t i = 0; i < data->beatAges.size(); ++i) {
                const float colsAgo = data->beatAges[i] / data->waveSecPerColumn;
                if (colsAgo > cols) break; // ages ascend — the rest are off-screen
                const float x = p.getRight() - (colsAgo / cols) * p.getWidth();
                // v0.28.1: a PROVEN downbeat (core accent evidence,
                // AnalysisData::beatDownbeat) draws taller, brighter
                // and thicker; every other beat keeps the v0.26.1
                // uniform tick. Unproven phase (beatDownbeat == 0)
                // changes nothing at all.
                const bool isDb = data->beatDownbeat > 0 && i < data->beatCounts.size()
                                  && data->beatCounts[i] == data->beatDownbeat;
                if (isDb) {
                    g.setColour(th.accent.withAlpha(0.95f * confA));
                    g.drawLine(x, p.getY() + 2.f, x, p.getBottom(), 2.2f);
                } else {
                    g.setColour(th.accent.withAlpha(0.55f * confA));
                    g.drawLine(x, top, x, p.getBottom(), 1.1f);
                }
            }
        }
        // v0.26.0: the time-signature chip, bottom-right — shows
        // the meter and, once the grid locks, the detected BPM.
        // Clicking it cycles 4/4 -> 3/4 -> 6/8 (see mouseDown).
        {
            auto chip = sigChipRect(p);
            g.setColour(th.deepest.withAlpha(0.65f));
            g.fillRoundedRectangle(chip, 3.f);
            g.setColour(th.border.withAlpha(0.8f));
            g.drawRoundedRectangle(chip, 3.f, 0.75f);
            const char* sig = data->beatSig == 1 ? "3/4" : data->beatSig == 2 ? "6/8" : "4/4";
            juce::String label = sig;
            if (data->beatLocked && data->beatBpm > 0.f) label += " " + juce::String((int)std::lround(data->beatBpm));
            g.setFont(juce::Font(9.f, juce::Font::bold));
            drawBlackBackText(g, label, chip, juce::Justification::centred, th.text); // v0.28.0: meter readout -> black back copy
        }
        (void)st;
    }
    void drawLoudness(juce::Graphics& g, juce::Rectangle<float> p, const meterbar::PresetState& st) {
        // v0.15: VERTICAL meter (Jackson's ask) — L and R as up-down columns
        // like a real meter, and the live numeric readout sits immediately
        // to the RIGHT of the bars, moving with the level. Scale -60..0 dB,
        // fill = the shared palette level language, peak tick per channel.
        auto& th = data->theme; double v = data->loudDb;
        auto plot = p; plot.removeFromBottom(2);
        // v0.28.6: the loudness VISUAL scales with the cell
        // (Jackson's field test — resizing the cell must resize
        // the module's rendering, not just its box). Bars and the
        // readout type scale with the cell's width against a
        // 210 px reference, clamped so a sliver cell stays legible
        // and a very wide one stays sane.
        const float uiScale = juce::jlimit(0.8f, 1.6f, p.getWidth() / 210.f);
        const float barW = 20.f * uiScale, gap = 7.f * uiScale;
        auto barsArea = plot.removeFromLeft(barW * 2 + gap);
        auto chanBar = [&](juce::Rectangle<float> bar, double db, double peakDb) {
            g.setColour(th.deepest.withAlpha(juce::jlimit(0.15f, 1.0f, st.backgroundOpacity)));
            g.fillRect(bar); // track (background fill -> honours bg opacity)
            float frac = juce::jmap(juce::jlimit(-60.f, 0.f, (float)db), -60.f, 0.f, 0.f, 1.f);
            float fillH = bar.getHeight() * frac;
            // segmented fill: colour per height step, same level language
            // as every other module (quiet teal at the bottom -> hot up top)
            for (float y = bar.getBottom(); y > bar.getBottom() - fillH; y -= 3.f) {
                float lev = (bar.getBottom() - y) / std::max(1.f, bar.getHeight());
                g.setColour(paletteGrad(lev * 0.95f));
                g.fillRect(bar.getX(), y - 2.f, bar.getWidth(), 2.f);
            }
            if (peakDb > -119) {
                float pf = juce::jmap(juce::jlimit(-60.f, 0.f, (float)peakDb), -60.f, 0.f, 0.f, 1.f);
                float py = bar.getBottom() - bar.getHeight() * pf;
                g.setColour(peakDb > -1.0 ? th.bad : th.text);
                g.fillRect(bar.getX() - 1.f, py - 0.75f, bar.getWidth() + 2.f, 1.5f);
            }
        };
        auto barL = barsArea.removeFromLeft(barW); barsArea.removeFromLeft(gap);
        auto barR = barsArea.removeFromLeft(barW);
        // reserve a label strip under the bars by trimming the plot first
        auto plotTop = plot.getY();
        const float labelH = std::max(9.f, 10.f * uiScale); // v0.28.6: label strip scales with the cell too
        auto mkBar = [&](juce::Rectangle<float> b) { return b.withTop(plotTop).withBottom(b.getBottom() - (labelH + 1.f)); };
        chanBar(mkBar(barL), data->loudDbL, data->loudPeakDbL);
        chanBar(mkBar(barR), data->loudDbR, data->loudPeakDbR);
        g.setFont(9.f * uiScale);
        drawBlackBackText(g, "L", juce::Rectangle<float>(barL.getX(), barL.getBottom() - labelH, barW, labelH), juce::Justification::centred, th.dim);
        drawBlackBackText(g, "R", juce::Rectangle<float>(barR.getX(), barR.getBottom() - labelH, barW, labelH), juce::Justification::centred, th.dim);
        // numeric readout immediately right of the bars, level-live
        // v0.28.6 (Jackson's feel-fixes ask): the LUFS number and ALL
        // the text below it draw SINGLE — no text-pop in this column.
        // (The L/R channel labels above keep their v0.28.0 black-back
        // treatment; they were not part of this ask.)
        auto num = plot.withTrimmedLeft(6);
        g.setFont(juce::Font(22.f * uiScale, juce::Font::bold));
        drawSingleText(g, v <= -119 ? juce::String("--") : juce::String(v, 1), num.removeFromTop(28.f * uiScale), juce::Justification::centredLeft, th.text);
        g.setFont(10.f * uiScale);
        drawSingleText(g, juce::String(meterbar::loudnessModeName(st.loudnessMode)), num.removeFromTop(13.f * uiScale), juce::Justification::topLeft, th.dim);
        drawSingleText(g, "Peak " + (data->peakLin > 0 ? juce::String(20 * std::log10(data->peakLin), 1) + " dBFS" : juce::String("-inf")),
                       num.removeFromTop(13.f * uiScale), juce::Justification::topLeft, th.dim);
        // v0.16 loudness pack: Integrated + Short-Term LUFS, True Peak,
        // and the streaming-target read against the integrated value.
        num.removeFromTop(2);
        g.setFont(9.5f * uiScale);
        auto fmtDb = [](double x) { return x <= -119 ? juce::String("--") : juce::String(x, 1); };
        drawSingleText(g, "Integrated " + fmtDb(data->loudIntegrated) + " LUFS", num.removeFromTop(12.f * uiScale), juce::Justification::topLeft, th.text);
        drawSingleText(g, "Short-Term " + fmtDb(data->loudShortTerm) + " LUFS", num.removeFromTop(12.f * uiScale), juce::Justification::topLeft, th.text);
        drawSingleText(g, "True Peak " + fmtDb(data->loudTruePeakDb) + " dBTP", num.removeFromTop(12.f * uiScale), juce::Justification::topLeft, th.text);
        // v0.17: the two streaming-target lines are a SECTION, off in the
        // Default recipe (Settings -> Loudness -> "Streaming target
        // lines"). The Integrated/Short-Term/True Peak lines above always
        // show; only these comparisons hide.
        if (data->loudIntegrated > -119 && st.loudnessShowTargets) {
            auto vs = [](double integ, double target) {
                double d = integ - target;
                if (std::abs(d) <= 0.5) return juce::String("at target");
                return d > 0 ? "over by " + juce::String(d, 1) : "under by " + juce::String(-d, 1);
            };
            drawSingleText(g, "Spotify/YT -14: " + vs(data->loudIntegrated, -14.0), num.removeFromTop(12.f * uiScale), juce::Justification::topLeft, th.dim);
            drawSingleText(g, "Apple Music -16: " + vs(data->loudIntegrated, -16.0), num.removeFromTop(12.f * uiScale), juce::Justification::topLeft, th.dim);
        }
    }
    void drawStereo(juce::Graphics& g, juce::Rectangle<float> p, const meterbar::PresetState& st) {
        // v0.15: conventional STEREO VECTORSCOPE (Jackson's ask) — a
        // Lissajous plot of L vs R, Ozone-Imager style. The old mode
        // projections (Scaled/Linear, unipolar/bipolar) read like a
        // surround/all-around display on stereo music; they are retired
        // from the view (the DSP correlation/balance computation is
        // unchanged and still shown below the plot). x = R, y = L: mono
        // draws the main diagonal, width spreads points off it.
        auto& th = data->theme; auto& f = data->stereo;
        // v0.13: the plot is a background fill -> honours bg opacity.
        // v0.28.6: the plot is the FULL cell rect, no longer the
        // centred min(w,h) square (Jackson's field test: resizing
        // the Stereometer cell must resize the VISUAL with it —
        // under the square, widening the cell past its height only
        // grew the empty margins). The axes scale independently
        // (the point mapping below already works per-axis from
        // sq's width/height); a wide cell draws a wide scope.
        g.setColour(th.deepest.withAlpha(juce::jlimit(0.15f, 1.0f, st.backgroundOpacity))); auto sq = p;
        g.fillRect(sq); g.setColour(th.grid.withAlpha(0.6f)); g.drawRect(sq, 0.5f);
        g.drawLine(sq.getX(), sq.getCentreY(), sq.getRight(), sq.getCentreY(), 0.5f);
        g.drawLine(sq.getCentreX(), sq.getY(), sq.getCentreX(), sq.getBottom(), 0.5f);
        // diagonal guides: main diagonal = mono (L = R); anti-diagonal = anti-phase
        g.setColour(th.grid.withAlpha(0.45f));
        g.drawLine(sq.getX(), sq.getBottom(), sq.getRight(), sq.getY(), 0.75f);
        g.setColour(th.grid.withAlpha(0.22f));
        g.drawLine(sq.getX(), sq.getY(), sq.getRight(), sq.getBottom(), 0.5f);
        float ps = st.stereoPointAuto ? 1.5f : juce::jlimit(1.f, 20.f, st.stereoPointSize);
        size_t n = std::min(f.xs.size(), f.ys.size());
        auto lowC = paletteGrad(0.1f), midC = paletteGrad(0.55f), highC = paletteGrad(0.95f);
        // v0.28.1: colour modes beyond the purple Single (Jackson's
        // ask). Rainbow is the dynamic one — hue cycles by point
        // order and the whole wheel slowly rotates per draw.
        // Sunset / Ice are fixed ramps across the point order
        // (oldest -> newest). Values appended to the core enum so
        // stored presets keep their meaning.
        stereoHueRot_ += 0.004; if (stereoHueRot_ >= 1.0) stereoHueRot_ -= 1.0;
        auto ramp = [](const juce::Colour* stops, int nStops, float t) {
            t = juce::jlimit(0.f, 1.f, t) * (float)(nStops - 1);
            const int k = std::min(nStops - 2, (int)t);
            return stops[k].interpolatedWith(stops[k + 1], t - (float)k);
        };
        static const juce::Colour sunsetStops[] = {
            juce::Colour(0xff3b1d5e), juce::Colour(0xffb52a6e), juce::Colour(0xfff0563a),
            juce::Colour(0xfff59e42), juce::Colour(0xfff7d774) };
        static const juce::Colour iceStops[] = {
            juce::Colour(0xff123a6e), juce::Colour(0xff1d7fb8), juce::Colour(0xff39c2d7),
            juce::Colour(0xffa8e6f0), juce::Colour(0xffffffff) };
        for (size_t i = 0; i < n; ++i) {
            auto pt = meterbar::StereometerEngine::lissajousPoint(f.ys[i], f.xs[i]); // {x = R, y = L}
            float x = sq.getCentreX() + juce::jlimit(-1.f, 1.f, pt.first) * sq.getWidth() * 0.5f;
            float y = sq.getCentreY() - juce::jlimit(-1.f, 1.f, pt.second) * sq.getHeight() * 0.5f;
            juce::Colour c = th.moduleAccent((int)Kind::Stereometer);
            if (st.stereoColor == meterbar::StereoColor::Rgb) c = (i % 3 == 0 ? juce::Colours::red : i % 3 == 1 ? juce::Colours::limegreen : juce::Colours::blue);
            else if (st.stereoColor == meterbar::StereoColor::MultiBand) c = (i < n / 3 ? lowC : i < 2 * n / 3 ? midC : highC);
            else if (st.stereoColor == meterbar::StereoColor::Rainbow)
                c = juce::Colour::fromHSV((float)std::fmod((double)i * 0.013 + stereoHueRot_, 1.0), 0.85f, 1.0f, 1.0f);
            else if (st.stereoColor == meterbar::StereoColor::Sunset)
                c = ramp(sunsetStops, 5, n > 1 ? (float)i / (float)(n - 1) : 0.f);
            else if (st.stereoColor == meterbar::StereoColor::Ice)
                c = ramp(iceStops, 5, n > 1 ? (float)i / (float)(n - 1) : 0.f);
            g.setColour(c.withAlpha(0.7f)); g.fillRect(x, y, ps, ps);
        }
        g.setFont(9.f);
        // v0.27.0 (item 18): the CONVENTIONAL vectorscope label
        // layout — L and R sit symmetric on the SAME baseline at
        // the BOTTOM of the plot square (L bottom-left, R
        // bottom-right), the way Ozone Imager / every standard
        // goniometer marks its axes' channels. (Pre-fix, L sat
        // top-left and R centred-right — two different baselines,
        // which is what Jackson flagged.)
        drawPoppedText(g, "L", juce::Rectangle<float>(sq.getX() + 3.f, sq.getBottom() - 11.f, 12.f, 10.f), juce::Justification::bottomLeft, th.dim);
        drawPoppedText(g, "R", juce::Rectangle<float>(sq.getRight() - 15.f, sq.getBottom() - 11.f, 12.f, 10.f), juce::Justification::bottomRight, th.dim);
        g.setFont(10.f);
        // v0.16: width % joins the correlation readout under the vectorscope
        // (correlation itself landed in v0.15; both update live per frame).
        // v0.28.0: FITTED draw with a black back copy — the plain draw
        // ellipsised the balance figure ("bal -0.0...") at narrow
        // module widths (Jackson, 2026-11-02 21:54 PT); minScale 0.6
        // lets the whole line fit instead of truncating.
        textpop::drawFittedBlackBack(g, "corr " + juce::String(f.correlation, 2) + "   width " + juce::String((int)std::lround(f.widthPct)) + "%   bal " + juce::String(f.balance, 2),
                       getLocalBounds().removeFromBottom(12).withTrimmedLeft(4), juce::Justification::bottomLeft, 1, 0.6f, th.text);
    }
    // v0.26.0: the beat grid's readout for the scope. Its window
    // (10..200 ms) is shorter than one beat, so grid LINES cannot
    // live here the way they do on the waveform/spectrogram; what
    // fits honestly is the detected tempo, plus a dot that pulses
    // on each beat. v0.26.1: the v0.26.0 "count/bpb" text and the
    // beat-1 dot are gone — the tracker cannot reliably tell which
    // beat is beat 1 (Jackson's field call), so the dot is a plain
    // beat dot and the readout is the tempo alone.
    void drawScopeBeatReadout(juce::Graphics& g, juce::Rectangle<float> p, const Theme& th) {
        if (!data->beatLocked || data->beatBpm <= 0.f) return;
        auto row = p.removeFromBottom(11.f);
        if (data->beatPulseEnv > 0.35f) {
            g.setColour(th.accent);
            g.fillEllipse(row.getX() + 1.f, row.getCentreY() - 2.5f, 5.f, 5.f);
        }
        g.setFont(9.f);
        drawBlackBackText(g, juce::String((int)std::lround(data->beatBpm)) + " BPM",
                       row.withTrimmedLeft(9), juce::Justification::bottomLeft, th.dim);
        // v0.27.0 (item 13): the scope is MATCHED to the BPM — a
        // phase track runs along the readout row and its marker
        // sweeps left->right in lockstep with the tracker grid's
        // own beatPhase(), snapping back to the left edge exactly
        // on each grid beat (where the dot above also fires). The
        // scope window itself (10–200 ms) is shorter than a beat,
        // so phase — not grid lines — is the honest lock display.
        {
            auto track = juce::Rectangle<float>(row.getX() + 52.f, row.getCentreY() - 1.f,
                                                std::max(10.f, row.getWidth() - 56.f), 2.f);
            g.setColour(th.grid.withAlpha(0.5f));
            g.fillRect(track);
            const float mx = track.getX() + juce::jlimit(0.f, 1.f, data->beatPhase) * track.getWidth();
            g.setColour(th.accent.brighter(0.3f));
            g.fillEllipse(mx - 2.5f, row.getCentreY() - 2.5f, 5.f, 5.f);
        }
    }
    void drawScope(juce::Graphics& g, juce::Rectangle<float> p, const meterbar::PresetState& st) {
        auto& th = data->theme; int n = (int)data->scopeBuf.size(); if (n == 0) return;
        // v0.20.0 (item i): Multi = a TRUE 3-band split — three stacked
        // lanes (LOW <250 Hz / MID 250 Hz–4 kHz / HIGH >4 kHz) from the
        // core's splitScopeBands. The old "multi" redrew the same left
        // channel faintly over the main trace: one signal twice.
        if (st.scopeDisplay == meterbar::ScopeDisplay::Multi && !data->scopeLow.empty()) {
            const std::vector<float>* bands[3] = { &data->scopeLow, &data->scopeMid, &data->scopeHigh };
            const char* names[3] = { "LOW", "MID", "HIGH" };
            const juce::Colour cols[3] = { th.moduleAccent((int)Kind::Oscilloscope), th.accent2, th.accent };
            const float laneH = p.getHeight() / 3.f;
            for (int li = 0; li < 3; ++li) {
                auto lane = p.withTop(p.getY() + laneH * li).withHeight(laneH);
                float midY = lane.getCentreY();
                g.setColour(th.dim.withAlpha(0.4f)); g.drawLine(lane.getX(), midY, lane.getRight(), midY, 0.5f);
                auto& buf = *bands[li]; int m = (int)buf.size(); if (m < 2) continue;
                juce::Path path;
                for (int x = 0; x < (int)lane.getWidth(); ++x) {
                    int i = (int)((float)x / lane.getWidth() * (m - 1));
                    float y = midY - buf[i] * lane.getHeight() * 0.46f;
                    if (x == 0) path.startNewSubPath(lane.getX(), y); else path.lineTo(lane.getX() + x, y);
                }
                g.setColour(cols[li]); g.strokePath(path, juce::PathStrokeType(1.1f));
                g.setFont(8.5f);
                drawPoppedText(g, names[li], lane.reduced(3.f, 1.f), juce::Justification::topLeft, th.dim);
            }
            drawScopeBeatReadout(g, p, th);
            if (data->scopeFreq > 0) { g.setFont(9.f);
                drawBlackBackText(g, juce::String(data->scopeFreq, 1) + " Hz", p, juce::Justification::bottomRight, th.dim); }
            return;
        }
        float midY = p.getCentreY(); g.setColour(th.dim.withAlpha(0.5f)); g.drawLine(p.getX(), midY, p.getRight(), midY, 0.5f);
        // Main trace: multicolour segments, colour = amplitude at that point
        // (palette gradient teal -> yellow -> orange), per Jackson 2026-10-13.
        // v0.14: segments now take the shared level HEAT (spectrumHeat) with
        // a mild 0.8 power lift, so a loud passage visibly reddens through
        // the full palette instead of topping out at the gradient's pink.
        {
            auto& buf = data->scopeBuf; int m = (int)buf.size();
            if (m > 1) {
                auto yAt = [&](int idx){ return midY - buf[idx] * p.getHeight() * 0.48f; };
                int prevI = 0; float prevY = yAt(0);
                for (int x = 1; x < (int)p.getWidth(); ++x) {
                    int i = (int)((float)x / p.getWidth() * (m - 1));
                    float amp = std::max(std::abs(buf[prevI]), std::abs(buf[i]));
                    g.setColour(levelHeat(std::pow(juce::jlimit(0.f, 1.f, amp), 0.8f)));
                    g.drawLine(p.getX() + x - 1, prevY, p.getX() + x, yAt(i), 1.2f);
                    prevI = i; prevY = yAt(i);
                }
            }
        }
        drawScopeBeatReadout(g, p, th);
        if (data->scopeFreq > 0) { g.setFont(9.f);
            drawBlackBackText(g, juce::String(data->scopeFreq, 1) + " Hz", p, juce::Justification::bottomRight, th.dim); }
    }
};

// Anime Mode mascot (v0.16 item 7): the transparent-cutout character,
// drawn directly on the window background in her own resizable cell at
// the END of the module strip (she is NOT a ModuleView — no meter data
// lives under her, and she is hidden entirely outside the Anime theme).
// MainComponent drives the two public fields each frame: excited swaps
// the frame; bobPx is the vertical bounce offset from BeatPulse onsets.
class MascotView : public juce::Component {
public:
    bool excited = false;
    float bobPx = 0.f; // <= 0 (up) during a hop
    MascotView() { setInterceptsMouseClicks(false, false); setOpaque(false); }
    void paint(juce::Graphics& g) override {
        ensureLoaded();
        auto& img = excited ? imgExcited : imgCalm;
        if (!img.isValid()) return;
        auto b = getLocalBounds().toFloat();
        float scale = std::min(b.getWidth() / (float)img.getWidth(), b.getHeight() / (float)img.getHeight());
        float w = img.getWidth() * scale, h = img.getHeight() * scale;
        float x = b.getCentreX() - w * 0.5f;
        float y = b.getBottom() - h + bobPx;
        // soft ground shadow so the cutout sits on the background
        g.setColour(juce::Colour(0x28000000));
        g.fillEllipse(b.getCentreX() - w * 0.30f, b.getBottom() - 6.f, w * 0.60f, 5.f);
        g.drawImage(img, x, y, w, h, 0, 0, img.getWidth(), img.getHeight());
    }
private:
    juce::Image imgCalm, imgExcited; bool loaded = false;
    void ensureLoaded() {
        if (loaded) return; loaded = true;
        imgCalm = juce::ImageFileFormat::loadFrom(BinaryData::animemascotcalmclear_png,
                                                  (size_t)BinaryData::animemascotcalmclear_pngSize);
        imgExcited = juce::ImageFileFormat::loadFrom(BinaryData::animemascotexcitedclear_png,
                                                     (size_t)BinaryData::animemascotexcitedclear_pngSize);
    }
};
