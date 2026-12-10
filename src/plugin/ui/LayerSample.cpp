#include "plugin/ui/LayerSample.h"

#include <algorithm>
#include <cmath>

#include "plugin/PluginProcessor.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr int kLoadW = 70;
    constexpr int kRowGap = 6, kPicGap = 4;
    constexpr double kSpecT = 6.0, kSpecB = 76.0, kTopDb = 15.0, kBotDb = -39.0;   // the spectrum frame (FILTER's scale, 70 px high)
    constexpr double kOffsetDragK = 0.6;                                          // the wave moves slower than the mouse (mockup)
    constexpr double kEdgeOffPx = 12.0;                                           // a cut dragged this close to the edge = off
    constexpr double kHpMax = 5000.0, kLpMin = 200.0, kLpMaxOn = 19000.0;

    // ---- the texts (all lower case; units as they are) ----
    constexpr const char* kLoadText = "load";
    constexpr const char* kNoSample = "no sample";
    constexpr const char* kFollowDefault = "the pitch of the sample: as it is, or with the key you play";
    constexpr const char* kFixedBlurb = "the pitch of the sample does not change";
    constexpr const char* kFollowBlurb = "the sample follows the key you play";
    constexpr const char* kHint = "drag the wave = start later  \xc2\xb7  nodes = low cut, high cut";
    constexpr const char* kWaveEmpty = "press load, or drag a .wav from the logo  \xc2\xb7  64 MB at most";
    constexpr const char* kSpecEmpty = "the spectrum of the sample shows here";
    constexpr const char* kOffNote = "off in mix: tap the dot above to hear it";
    constexpr const char* kLowOff = "low cut off";
    constexpr const char* kHighOff = "high cut off";

    juce::Path svg (const char* d) { return juce::Drawable::parseSVGPath (d); }


    juce::Colour sampleColour() { return colourOf (Setting::layer); }
    juce::Colour cutColour() { return colourOf (Setting::filter); }

    void label (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 80.0f;
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f),
                    j == juce::Justification::right ? juce::Justification::centredRight
                    : j == juce::Justification::centred ? juce::Justification::centred
                                                        : juce::Justification::centredLeft,
                    false);
    }

    void vline (juce::Graphics& g, int x, float y0, float y1) { g.fillRect (static_cast<float> (x), y0, 1.0f, y1 - y0); }
    void hline (juce::Graphics& g, float x0, float x1, int y) { g.fillRect (x0, static_cast<float> (y), x1 - x0, 1.0f); }

    // The key of a baked glow: what the picture depends on.
    std::uint64_t mixKey (std::initializer_list<double> v)
    {
        std::uint64_t h = 1469598103934665603ull;
        for (double d : v)
        {
            const auto q = static_cast<std::uint64_t> (static_cast<std::int64_t> (std::llround (d * 1000.0)));
            h = (h ^ q) * 1099511628211ull;
        }
        return h;
    }

    constexpr GlowRecipe kRest { { { { 18.0f, 4.0f, 0.25f, 0.0f }, { 8.0f, 2.2f, 0.6f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.35f } } }, 3 };
    constexpr GlowRecipe kLive { { { { 8.0f, 2.2f, 0.6f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.35f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
}

// ---- the parts ------------------------------------------------------------------------------------------------------

// "load" with the arrow into a tray, like the import button of the page.
class LayerSample::LoadButton final : public juce::Component
{
public:
    std::function<void()> onClick;

    void paint (juce::Graphics& g) override
    {
        const auto c = hover_ ? grey::t1 : grey::t2;
        g.setColour (c);
        juce::Path p;
        p.startNewSubPath (7.0f, 1.0f);
        p.lineTo (7.0f, 8.0f);
        p.startNewSubPath (3.5f, 5.0f);
        p.lineTo (7.0f, 8.5f);
        p.lineTo (10.5f, 5.0f);
        p.startNewSubPath (2.0f, 11.5f);
        p.lineTo (12.0f, 11.5f);
        const float top = (static_cast<float> (getHeight()) - 13.0f) * 0.5f;
        g.strokePath (p, juce::PathStrokeType (1.3f), juce::AffineTransform::translation (0.0f, top));
        g.setFont (mono (11.0f));
        g.drawText (kLoadText, juce::Rectangle<int> (22, 0, getWidth() - 22, getHeight()), juce::Justification::centredLeft, false);
    }

    void mouseEnter (const juce::MouseEvent&) override { hover_ = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover_ = false; repaint(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isLeftButtonDown() || ! getLocalBounds().contains (e.getPosition()))
            return;
        if (onClick)
            onClick();
    }

private:
    bool hover_ = false;
};

// The sample as the pictures need it: its spectrum and its peak, made once per sample.
struct LayerSample::Cache
{
    std::shared_ptr<const bd::LayerSample> sample;
    std::array<float, kPoints> db {};
    float peak = 1.0f;
};

// ---- the maths ------------------------------------------------------------------------------------------------------

double LayerSample::xOfMs (double ms) { return ms / kAxisMs * kWidth; }
double LayerSample::msOfX (double x) { return x / kWidth * kAxisMs; }
double LayerSample::xOfHz (double hz) { return std::log (hz / 20.0) / std::log (1000.0) * kWidth; }
double LayerSample::hzOfX (double x) { return 20.0 * std::pow (1000.0, clampD (x / kWidth, 0.0, 1.0)); }
double LayerSample::yOfDb (double db) { return kSpecT + (kTopDb - db) / (kTopDb - kBotDb) * (kSpecB - kSpecT); }

double LayerSample::lowCutOfX (double x)
{
    return x < kEdgeOffPx ? 20.0 : jsRound (clampD (hzOfX (x), 21.0, kHpMax));
}

double LayerSample::highCutOfX (double x)
{
    return x > kWidth - kEdgeOffPx ? 20000.0 : jsRound (clampD (hzOfX (x), kLpMin, kLpMaxOn));
}

double LayerSample::cutDb (double hp, double lp, double f)
{
    // 2nd order Butterworth (RBJ Q 0.707): |H|^2 = r^4 / (1 + r^4) for the high pass, 1 / (1 + r^4) for the low pass.
    double p = 1.0;
    if (hp > 20.5)
    {
        const double r = f / hp, r4 = r * r * r * r;
        p *= r4 / (1.0 + r4);
    }
    if (lp < 19999.5)
    {
        const double r = f / lp, r4 = r * r * r * r;
        p *= 1.0 / (1.0 + r4);
    }
    return 10.0 * std::log10 (std::max (p, 1e-12));
}

std::array<float, LayerSample::kPoints> LayerSample::spectrumDb (const std::vector<float>& pcm)
{
    std::array<float, kPoints> out {};
    out.fill (-90.0f);
    const std::size_t n = std::min<std::size_t> (pcm.size(), 32768);
    if (n < 16)
        return out;

    // Hann window, then one Goertzel per point: a cheap spectrum on a log axis, made once per sample.
    std::vector<double> x (n);
    double wsum = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * static_cast<double> (i) / static_cast<double> (n - 1));
        x[i] = static_cast<double> (pcm[i]) * w;
        wsum += w;
    }
    constexpr double fs = 48000.0;
    std::array<double, kPoints> mag {};
    double mx = 0.0;
    for (int k = 0; k < kPoints; ++k)
    {
        const double f = 20.0 * std::pow (1000.0, static_cast<double> (k) / (kPoints - 1));
        const double c = 2.0 * std::cos (2.0 * juce::MathConstants<double>::pi * f / fs);
        double s1 = 0.0, s2 = 0.0;
        for (std::size_t i = 0; i < n; ++i)
        {
            const double s0 = x[i] + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double re = s1 - s2 * c * 0.5, im = s2 * std::sqrt (std::max (0.0, 1.0 - c * c * 0.25));
        mag[static_cast<std::size_t> (k)] = std::sqrt (re * re + im * im) / std::max (wsum, 1e-9);
        mx = std::max (mx, mag[static_cast<std::size_t> (k)]);
    }
    if (mx <= 1e-12)
        return out;
    // smooth over the neighbours (power mean of three), loudest = -3 dB
    std::array<double, kPoints> sm {};
    double smx = 0.0;
    for (int k = 0; k < kPoints; ++k)
    {
        const auto a = mag[static_cast<std::size_t> (std::max (0, k - 1))], b = mag[static_cast<std::size_t> (k)],
                   c2 = mag[static_cast<std::size_t> (std::min (kPoints - 1, k + 1))];
        sm[static_cast<std::size_t> (k)] = std::sqrt ((a * a + 2.0 * b * b + c2 * c2) * 0.25);
        smx = std::max (smx, sm[static_cast<std::size_t> (k)]);
    }
    for (int k = 0; k < kPoints; ++k)
        out[static_cast<std::size_t> (k)] = static_cast<float> (std::max (-90.0, -3.0 + 20.0 * std::log10 (std::max (sm[static_cast<std::size_t> (k)] / smx, 1e-9))));
    return out;
}

std::vector<juce::String> LayerSample::fixedTexts()
{
    return { kLoadText,   kNoSample,   kFollowDefault, kFixedBlurb, kFollowBlurb, "fixed",    "follows key",
             juce::String (juce::CharPointer_UTF8 (kHint)), juce::String (juce::CharPointer_UTF8 (kWaveEmpty)),
             kSpecEmpty,  kOffNote,    kLowOff,        kHighOff,    "low cut",    "high cut", "start",
             "sample",    "load a sample" };
}

// ---- the tab --------------------------------------------------------------------------------------------------------

int LayerSample::contentHeight() noexcept
{
    return kHeaderH + 4 + ModeRow::kHeight + kRowGap + kWaveH + kPicGap + kSpecH + kPicGap + kLineH;
}

LayerSample::LayerSample (UiContext& ctx)
    : ctx_ (ctx),
      loader_ (ctx.proc),
      followBind_ (ctx.proc, "hitFollow", [this] { onParam(); }),
      offsetBind_ (ctx.proc, "sampleOffset", [this] { onParam(); }),
      lowBind_ (ctx.proc, "sampleHp", [this] { onParam(); }),
      highBind_ (ctx.proc, "sampleLp", [this] { onParam(); }),
      onBind_ (ctx.proc, "mixSampleOn", [this] { onParam(); }),
      followRow_ (sampleColour()),
      wave_ (ctx, kWidth, kWaveH),
      spec_ (ctx, kWidth, kSpecH),
      cache_ (std::make_unique<Cache>())
{
    loader_.setEnables (SampleLoader::Enables::mixSample);
    loader_.onChanged = [this] { refresh(); };
    loader_.beginEdit = [this] { ctx_.begin(); };
    loader_.endEdit = [this] { ctx_.end(); };

    load_ = std::make_unique<LoadButton>();
    load_->onClick = [this] { chooseFile(); };
    load_->setTitle ("load a sample");
    addAndMakeVisible (*load_);

    followRow_.setOptions ({ { "fixed", svg ("M1 8H27M1 6V10M27 6V10"), kFixedBlurb },
                             { "follows key", svg ("M1 13H6V9H11V5H16V1H27"), kFollowBlurb } },
                           kFollowDefault);
    followRow_.onSelect = [this] (int i) { setFollow (i == 1); };
    addAndMakeVisible (followRow_);

    wave_.setTitle ("sample wave: drag it sideways to start the sample later");
    wave_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    wave_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintWave (g, c); };
    wave_.handles = [this] { return waveHandles(); };
    wave_.addMouseListener (this, false);   // a tap on the empty picture opens the chooser
    addAndMakeVisible (wave_);

    spec_.setTitle ("sample spectrum: the nodes are the low cut and the high cut");
    spec_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    spec_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintSpectrum (g, c); };
    spec_.handles = [this] { return specHandles(); };
    addAndMakeVisible (spec_);

    setSize (kWidth, contentHeight());
    refresh();
}

LayerSample::~LayerSample()
{
    wave_.removeMouseListener (this);
}

juce::Component& LayerSample::loadButton() noexcept { return *load_; }

// ---- state ----------------------------------------------------------------------------------------------------------

bool LayerSample::hasSample() const { return proc().layerSample() != nullptr; }
bool LayerSample::trackOn() const { return onBind_.plain() >= 0.5; }
bool LayerSample::followsKey() const { return followBind_.plain() >= 0.5; }
double LayerSample::offsetMs() const { return offsetBind_.plain(); }
double LayerSample::lowCutHz() const { return lowBind_.plain(); }
double LayerSample::highCutHz() const { return highBind_.plain(); }
bool LayerSample::lowCutOn() const { return lowCutHz() > 20.5; }
bool LayerSample::highCutOn() const { return highCutHz() < 19999.5; }

juce::String LayerSample::sampleLabel() const
{
    if (auto s = proc().layerSample())
        if (! s->name.empty())
            return juce::String (s->name);
    return hasSample() ? juce::String ("sample") : juce::String (kNoSample);
}

juce::String LayerSample::lengthText() const
{
    if (auto s = proc().layerSample())
        return juce::String (static_cast<double> (s->pcm.size()) / 48000.0, 2) + " s";
    return {};
}

juce::String LayerSample::statusLine() const
{
    return loader_.message().isNotEmpty() ? loader_.message() : juce::String (juce::CharPointer_UTF8 (kHint));
}

void LayerSample::onParam()
{
    refresh();
}

void LayerSample::refresh()
{
    followRow_.setSelected (followsKey() ? 1 : 0);
    setTitle ("sample: " + sampleLabel());
    repaint();
    wave_.repaint();
    spec_.repaint();
}

const LayerSample::Cache& LayerSample::cache()
{
    auto s = proc().layerSample();
    if (cache_->sample != s)
    {
        cache_->sample = s;
        cache_->peak = 1.0f;
        if (s != nullptr)
        {
            float pk = 1e-9f;
            for (float v : s->pcm)
                pk = std::max (pk, std::abs (v));
            cache_->peak = pk;
            cache_->db = spectrumDb (s->pcm);
        }
        else
            cache_->db.fill (-90.0f);
    }
    return *cache_;
}

// ---- gestures -------------------------------------------------------------------------------------------------------

void LayerSample::putOne (ParamBinding& b, double value)
{
    ctx_.begin();
    b.begin();
    b.set (value);
    b.end();
    ctx_.end();
}

void LayerSample::setFollow (bool on)
{
    putOne (followBind_, on ? 1.0 : 0.0);
}

void LayerSample::setOffsetMs (double ms)
{
    putOne (offsetBind_, clampD (jsRound (ms * 10.0) / 10.0, 0.0, kMaxOffsetMs));
}

void LayerSample::loadFile (const juce::File& f)
{
    loader_.load (f);
}

void LayerSample::chooseFile()
{
    chooser_ = std::make_unique<juce::FileChooser> ("load a sample", juce::File(), "*.wav");
    juce::Component::SafePointer<LayerSample> safe (this);
    chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                           [safe] (const juce::FileChooser& fc)
                           {
                               if (safe == nullptr)
                                   return;
                               const auto f = fc.getResult();
                               if (f != juce::File())
                                   safe->loadFile (f);
                           });
}

std::vector<PicHandle> LayerSample::waveHandles()
{
    PicHandle h;
    h.id = kOffsetId;
    h.kind = PicHandle::Kind::node;
    h.main = true;
    h.hidden = ! hasSample();
    h.x = static_cast<float> (xOfMs (offsetMs()));
    h.y = kWaveH * 0.5f;
    h.radius = 4.5f;
    h.off = ! trackOn();
    h.colour = sampleColour();
    h.axis = HandleArt::Axis::x;
    h.start = [this] {
        dragX_ = xOfMs (offsetMs());
        startValue_ = offsetBind_.plain();
    };
    h.drag = [this] (const DragInfo& d) {
        if (d.first)
            offsetBind_.begin();
        dragX_ = clampD (dragX_ + d.dx * kOffsetDragK, 0.0, xOfMs (kMaxOffsetMs));
        offsetBind_.set (jsRound (msOfX (dragX_) * 10.0) / 10.0);
    };
    h.end = [this] (bool cancel) {
        if (cancel)
            offsetBind_.set (startValue_);
        offsetBind_.end();
    };
    h.dbl = [this] { offsetBind_.reset(); };
    h.key = [this] (int lr, int, bool shift) {   // PicCanvas opens the history step around a key: only the host gesture here
        if (lr == 0)
            return;
        offsetBind_.begin();
        offsetBind_.set (clampD (jsRound ((offsetMs() + lr * (shift ? 0.1 : 0.5)) * 10.0) / 10.0, 0.0, kMaxOffsetMs));
        offsetBind_.end();
    };
    h.hint = [this] { return "start " + juce::String (offsetMs(), 1) + " ms"; };
    return { h };
}

PicHandle LayerSample::cutHandle (int id)
{
    const bool low = id == kLowCutId;
    const bool on = low ? lowCutOn() : highCutOn();
    ParamBinding& b = low ? lowBind_ : highBind_;

    PicHandle h;
    h.id = id;
    h.kind = PicHandle::Kind::node;
    h.hidden = ! hasSample();
    h.x = on ? static_cast<float> (xOfHz (low ? lowCutHz() : highCutHz())) : (low ? 5.0f : kWidth - 5.0f);
    h.y = static_cast<float> (yOfDb (on ? -3.0 : 0.0));
    h.off = ! on || ! trackOn();
    h.colour = cutColour();
    h.radius = 3.5f;
    h.axis = HandleArt::Axis::x;
    h.start = [this, low, &b] {
        dragX_ = (low ? lowCutOn() : highCutOn()) ? xOfHz (low ? lowCutHz() : highCutHz()) : (low ? 5.0 : kWidth - 5.0);
        startValue_ = b.plain();
    };
    h.drag = [this, low, &b] (const DragInfo& d) {
        if (d.first)
            b.begin();
        dragX_ = low ? clampD (dragX_ + d.dx, 0.0, xOfHz (kHpMax)) : clampD (dragX_ + d.dx, xOfHz (kLpMin), static_cast<double> (kWidth));
        b.set (low ? lowCutOfX (dragX_) : highCutOfX (dragX_));
    };
    h.end = [&b, this] (bool cancel) {
        if (cancel)
            b.set (startValue_);
        b.end();
    };
    h.dbl = [this, low, on, &b] {
        b.begin();
        b.set (low ? (on ? 20.0 : 120.0) : (on ? 20000.0 : 8000.0));
        b.end();
    };
    h.key = [this, low, on, &b] (int lr, int, bool shift) {
        if (lr == 0)
            return;
        const double x0 = on ? xOfHz (low ? lowCutHz() : highCutHz()) : (low ? 5.0 : kWidth - 5.0);
        const double x = low ? clampD (x0 + lr * (shift ? 1.6 : 8.0), 0.0, xOfHz (kHpMax))
                             : clampD (x0 + lr * (shift ? 1.6 : 8.0), xOfHz (kLpMin), static_cast<double> (kWidth));
        b.begin();
        b.set (low ? lowCutOfX (x) : highCutOfX (x));
        b.end();
    };
    h.hint = [this, low] {
        if (low)
            return lowCutOn() ? "low cut " + PanelFilter::fmtHz (lowCutHz()) : juce::String (kLowOff);
        return highCutOn() ? "high cut " + PanelFilter::fmtHz (highCutHz()) : juce::String (kHighOff);
    };
    return h;
}

std::vector<PicHandle> LayerSample::specHandles()
{
    return { cutHandle (kLowCutId), cutHandle (kHighCutId) };
}

// A tap on the empty wave opens the chooser (the mockup's "tap to load"); registered with wave_.addMouseListener (this, false).
void LayerSample::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent == &wave_ && ! hasSample() && ! e.mouseWasDraggedSinceMouseDown() && wave_.contains (e.getPosition()))
        chooseFile();
}

// ---- layout and pictures --------------------------------------------------------------------------------------------

void LayerSample::resized()
{
    int y = 0;
    load_->setBounds (0, 0, kLoadW, kHeaderH);
    y += kHeaderH + 4;
    followRow_.setBounds (0, y, kWidth, ModeRow::kHeight);
    y += ModeRow::kHeight + kRowGap;
    wave_.setBounds (0, y, kWidth, kWaveH);
    y += kWaveH + kPicGap;
    spec_.setBounds (0, y, kWidth, kSpecH);
}

void LayerSample::paint (juce::Graphics& g)
{
    const float base = kHeaderH * 0.5f + 4.0f;
    const bool has = hasSample();
    const auto len = lengthText();
    const int lenW = len.isEmpty() ? 0 : 60;
    g.setFont (mono (11.0f, has ? 600 : 400));
    g.setColour (has ? grey::t1 : grey::t3);
    g.drawText (sampleLabel(), juce::Rectangle<float> (kLoadW + 10.0f, base - 11.0f, kWidth - kLoadW - 10.0f - lenW, 14.0f),
                juce::Justification::centredLeft, true);
    if (lenW > 0)
    {
        g.setFont (mono (11.0f));
        g.setColour (grey::t2);
        g.drawText (len, juce::Rectangle<float> (static_cast<float> (kWidth - lenW), base - 11.0f, static_cast<float> (lenW), 14.0f),
                    juce::Justification::centredRight, false);
    }

    g.setFont (mono (10.0f));
    g.setColour (loader_.messageIsError() ? grey::t2 : grey::t3);
    g.drawText (statusLine(), juce::Rectangle<int> (0, contentHeight() - kLineH, kWidth, kLineH), juce::Justification::centredLeft, true);
}

void LayerSample::paintWave (juce::Graphics& g, PicCanvas&)
{
    const float w = static_cast<float> (kWidth), h = static_cast<float> (kWaveH), mid = h * 0.5f, amp = h * 0.5f - 8.0f;
    const bool off = ! trackOn();

    g.setFont (mono (9.0f));
    for (int t = 0; t <= 80; t += 20)
    {
        const int x = static_cast<int> (jsRound (xOfMs (t)));
        g.setColour (grey::line3);
        vline (g, x, 6.0f, h - 12.0f);
        g.setColour (juce::Colour (0xff444444));
        label (g, t == 80 ? juce::String ("80 ms") : juce::String (t), t == 0 ? 0.0f : t == 80 ? w : static_cast<float> (x), h - 3.0f,
               t == 0 ? juce::Justification::left : t == 80 ? juce::Justification::right : juce::Justification::centred);
    }
    g.setColour (grey::line2);
    hline (g, 0.0f, w, static_cast<int> (mid));

    const auto& c = cache();
    if (c.sample == nullptr)
    {
        g.setColour (grey::dis);
        const auto r = juce::Rectangle<float> (6.5f, 6.5f, w - 13.0f, h - 24.0f);
        for (float x = r.getX(); x < r.getRight(); x += 8.0f)
        {
            g.fillRect (x, r.getY(), 4.0f, 1.0f);
            g.fillRect (x, r.getBottom(), 4.0f, 1.0f);
        }
        for (float y = r.getY(); y < r.getBottom(); y += 8.0f)
        {
            g.fillRect (r.getX(), y, 1.0f, 4.0f);
            g.fillRect (r.getRight(), y, 1.0f, 4.0f);
        }
        g.setFont (mono (10.0f));
        g.setColour (grey::t2);
        g.drawText (juce::String (juce::CharPointer_UTF8 (kWaveEmpty)), juce::Rectangle<float> (0.0f, mid - 10.0f, w, 12.0f), juce::Justification::centred, false);
        return;
    }

    const auto& pcm = c.sample->pcm;
    const double n = static_cast<double> (pcm.size()), off0 = offsetMs();
    g.setColour (sampleColour().withAlpha (off ? 0.5f : 0.95f));
    for (int x = 0; x < kWidth; ++x)
    {
        const auto i0 = static_cast<long long> (std::floor ((msOfX (x) - off0) * 48.0));
        const auto i1 = std::max (i0 + 1, static_cast<long long> (std::floor ((msOfX (x + 1) - off0) * 48.0)));
        float mx = 0.0f, mn = 0.0f;
        bool any = false;
        for (long long i = std::max (0ll, i0); i < std::min (static_cast<long long> (n), i1); ++i)
        {
            any = true;
            mx = std::max (mx, pcm[static_cast<std::size_t> (i)]);
            mn = std::min (mn, pcm[static_cast<std::size_t> (i)]);
        }
        if (any)
            g.fillRect (static_cast<float> (x), mid - mx / c.peak * amp, 1.0f, std::max (1.0f, (mx - mn) / c.peak * amp));
    }
    if (n > (kAxisMs - off0) * 48.0)   // the sample goes on past the right edge: it fades out there
    {
        juce::ColourGradient fade (juce::Colours::black.withAlpha (0.0f), w - 60.0f, 0.0f, juce::Colours::black.withAlpha (0.9f), w, 0.0f, false);
        g.setGradientFill (fade);
        g.fillRect (w - 60.0f, 0.0f, 60.0f, h - 14.0f);
    }
    if (off)
    {
        g.setFont (mono (9.0f));
        g.setColour (grey::t2);
        g.drawText (kOffNote, juce::Rectangle<float> (6.0f, 6.0f, w - 12.0f, 12.0f), juce::Justification::centredLeft, false);
    }
}

void LayerSample::paintSpectrum (juce::Graphics& g, PicCanvas& canvas)
{
    const float w = static_cast<float> (kWidth), top = static_cast<float> (kSpecT), bot = static_cast<float> (kSpecB);
    const bool off = ! trackOn();

    for (double dec = 10.0; dec <= 10000.0; dec *= 10.0)
        for (int m = 1; m <= 9; ++m)
        {
            const double f = dec * m;
            if (f < 20.0 || f > 20000.0)
                continue;
            g.setColour (m == 1 ? grey::line2 : grey::line4);
            vline (g, static_cast<int> (jsRound (xOfHz (f))), top, bot);
        }
    g.setFont (mono (9.0f));
    g.setColour (juce::Colour (0xff555555));
    constexpr double kLabelHz[] = { 100.0, 1000.0, 10000.0 };
    constexpr const char* kLabelTxt[] = { "100", "1k", "10k" };
    for (int i = 0; i < 3; ++i)
        label (g, kLabelTxt[i], static_cast<float> (jsRound (xOfHz (kLabelHz[i]))), bot + 12.0f, juce::Justification::centred);
    label (g, "20", 0.0f, bot + 12.0f, juce::Justification::left);
    label (g, "20k", w, bot + 12.0f, juce::Justification::right);
    for (int db : { 12, 0, -12, -24, -36 })
    {
        const int y = static_cast<int> (jsRound (yOfDb (db)));
        g.setColour (db == 0 ? grey::dim : grey::line3);
        hline (g, 0.0f, w, y);
        if (db == 12 && bot - top < 100.0f)
            continue;
        g.setColour (juce::Colour (0xff444444));
        label (g, juce::String (db > 0 ? "+" : "") + juce::String (db), w - 3.0f, static_cast<float> (db == 12 ? y + 7 : y - 7), juce::Justification::right);
    }
    g.setColour (grey::line2);
    hline (g, 0.0f, w, static_cast<int> (bot));

    const auto& c = cache();
    if (c.sample == nullptr)
    {
        g.setFont (mono (10.0f));
        g.setColour (juce::Colour (0xff444444));
        g.drawText (kSpecEmpty, juce::Rectangle<float> (0.0f, 0.0f, w, bot), juce::Justification::centred, false);
        return;
    }

    const double hp = lowCutHz(), lp = highCutHz();
    const auto C = sampleColour();
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (0, 0, kWidth, static_cast<int> (bot) + 1);
        auto X = [w] (int i) { return static_cast<float> (i) / 160.0f * w; };
        auto Y = [&] (int i, bool cut) {
            const double f = 20.0 * std::pow (1000.0, i / 160.0);
            return std::min (bot, static_cast<float> (yOfDb (static_cast<double> (c.db[static_cast<std::size_t> (i)]) + (cut ? cutDb (hp, lp, f) : 0.0))));
        };
        auto area = [&] (bool cut, juce::Colour col, float alpha) {
            juce::Path p;
            p.startNewSubPath (0.0f, bot);
            for (int i = 0; i < kPoints; ++i)
                p.lineTo (X (i), Y (i, cut));
            p.lineTo (w, bot);
            p.closeSubPath();
            g.setColour (col.withAlpha (alpha));
            g.fillPath (p);
        };
        area (false, juce::Colours::white, 0.07f);
        area (true, C, off ? 0.14f : 0.26f);

        juce::Path curve;
        for (int i = 0; i < kPoints; ++i)
        {
            if (i == 0)
                curve.startNewSubPath (X (0), Y (0, true));
            else
                curve.lineTo (X (i), Y (i, true));
        }
        if (off)
        {
            g.setColour (C.withAlpha (0.5f));
            g.strokePath (curve, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else
        {
            const bool live = canvas.live();
            glow_.draw (g, curve, C, live ? kLive : kRest, mixKey ({ hp, lp, static_cast<double> (c.sample->hash & 0xffffffu), live ? 1.0 : 0.0 }), live ? 1 : 0);
        }

        // the cut curve itself: the filter colour when a cut is on, else a quiet line at 0 dB
        juce::Path cutPath;
        for (int i = 0; i < kPoints; ++i)
        {
            const double f = 20.0 * std::pow (1000.0, i / 160.0);
            const float y = std::min (bot + 6.0f, static_cast<float> (yOfDb (cutDb (hp, lp, f))));
            if (i == 0)
                cutPath.startNewSubPath (X (0), y);
            else
                cutPath.lineTo (X (i), y);
        }
        if (lowCutOn() || highCutOn())
            g.setColour (cutColour().withAlpha (off ? 0.4f : 0.9f));
        else
            g.setColour (juce::Colour (0xff3a3a3a));
        g.strokePath (cutPath, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // the line from a node down to the axis
    g.setColour (cutColour().withAlpha (0.3f));
    if (lowCutOn())
        vline (g, static_cast<int> (jsRound (xOfHz (hp))), static_cast<float> (yOfDb (-3.0)), bot);
    if (highCutOn())
        vline (g, static_cast<int> (jsRound (xOfHz (lp))), static_cast<float> (yOfDb (-3.0)), bot);

    if (off)
    {
        g.setFont (mono (9.0f));
        g.setColour (grey::t2);
        g.drawText (kOffNote, juce::Rectangle<float> (6.0f, 6.0f, w - 12.0f, 12.0f), juce::Justification::centredLeft, false);
    }
}

} // namespace bd::plugin::ui
