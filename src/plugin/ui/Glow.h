// Neon glow of the page for every UI part (ref-page/synth-fine.html, "S:NNN" = its line): a baked image per
// (key, physical scale, size, colour, recipe), never a blur per frame. Message thread only.
//
// The page strokes the curve three times with a canvas shadow (shadowBlur B = Gaussian with sigma B / 2) and the
// 'lighter' blend: wide soft halo, tighter glow, hot core. A layer here is the stroke itself plus its blurred copy,
// both with the layer alpha; the layers are added into one premultiplied ARGB image. The blur is our own separable
// 3-pass box blur on a one byte per pixel mask (juce_graphics has only ImageConvolutionKernel, a full 2D kernel).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <juce_graphics/juce_graphics.h>

namespace bd::plugin::ui
{

// One layer of a glow. blur = the page's shadowBlur (logical px), strokeW = line width (logical px), alpha = globalAlpha,
// white = mixWhite amount of the layer colour (0 = the colour as is).
struct GlowLayer
{
    float blur, strokeW, alpha, white;
};

// Up to three layers, painted in order (halo first, core last).
struct GlowRecipe
{
    std::array<GlowLayer, 3> l;
    int n;
};

// The curve of an icon (S:1672-1673): halo, glow, core.
inline constexpr GlowRecipe kIconRecipe { { { { 18.0f, 4.0f, 0.2f, 0.0f }, { 8.0f, 2.2f, 0.55f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.25f } } }, 3 };
// The same while a hand drags (S:1672: no halo).
inline constexpr GlowRecipe kIconLiveRecipe { { { { 8.0f, 2.2f, 0.55f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.25f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
// The wave on the stage (S:701-703); coreK is a constant 0.1 on the page (S:619).
inline constexpr GlowRecipe kWaveRecipe { { { { 28.0f, 6.0f, 0.18f, 0.0f }, { 12.0f, 2.6f, 0.55f, 0.0f }, { 4.0f, 1.4f, 1.0f, 0.1f } } }, 3 };

// Named recipes shared by several parts (one definition each; the values are the page's).
namespace recipe
{
    // The curve of a big panel picture at rest (S:1645): halo .25, glow .6, core mixWhite .35. Replaces kRest of
    // PanelFilter.cpp and LayerSample.cpp.
    inline constexpr GlowRecipe panelRest { { { { 18.0f, 4.0f, 0.25f, 0.0f }, { 8.0f, 2.2f, 0.6f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.35f } } }, 3 };
    // The same under a hand: no halo. Replaces kLive of PanelFilter.cpp and LayerSample.cpp.
    inline constexpr GlowRecipe panelLive { { { { 8.0f, 2.2f, 0.6f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.35f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
    // The glyph strokes of a cell or a mode button (S:188: drop-shadow 0 0 3px C and 0 0 8px C at 70 %). Replaces
    // kModeGlow of ModeRow.cpp and kCellGlow of PanelDirt.cpp.
    inline constexpr GlowRecipe cell { { { { 8.0f, 1.3f, 0.7f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };
}

// Bytes held by the pixel caches of the UI (message thread). Every cache of the UI keeps a CacheBytesToken per image.
std::size_t cacheBytes() noexcept;

// RAII claim on cacheBytes(): adds in the constructor, takes back in the destructor. Movable, not copyable.
class CacheBytesToken
{
public:
    CacheBytesToken() noexcept = default;
    explicit CacheBytesToken (std::size_t bytes) noexcept;
    CacheBytesToken (CacheBytesToken&& o) noexcept;
    CacheBytesToken& operator= (CacheBytesToken&& o) noexcept;
    CacheBytesToken (const CacheBytesToken&) = delete;
    CacheBytesToken& operator= (const CacheBytesToken&) = delete;
    ~CacheBytesToken();

    void set (std::size_t bytes) noexcept;   // changes the claim
    std::size_t bytes() const noexcept { return held; }

private:
    std::size_t held = 0;
};

// An image of a glow and where it goes: origin = the physical pixel (path coordinates times scale) of its top-left
// corner, so it is drawn at origin / scale in the logical space of the Graphics.
struct GlowImage
{
    juce::Image image;       // premultiplied ARGB, scale x the logical size
    juce::Point<int> origin;
    float scale = 1.0f;

    std::size_t bytes() const noexcept;
};

class GlowCache
{
public:
    static constexpr std::size_t kMaxEntries = 128;

    explicit GlowCache (std::size_t maxEntries = kMaxEntries);
    ~GlowCache();
    GlowCache (const GlowCache&) = delete;
    GlowCache& operator= (const GlowCache&) = delete;

    // Draws the glow of `path` in colour c. key = what the caller changes with the shape (a data generation).
    // opacity multiplies the whole glow (the icon `amount`). Scale = g.getInternalContext().getPhysicalPixelScaleFactor().
    void draw (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, float opacity = 1.0f);
    // The same at an explicit physical scale (tests, off-screen).
    void drawAt (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, float scale, float opacity = 1.0f);

    void clear();                                                  // frees every image
    std::size_t size() const noexcept { return entries.size(); }
    std::size_t bytes() const noexcept { return held; }
    int bakes() const noexcept { return bakeCount; }               // for tests

    // Bakes without a cache, for parts with their own (WaveLayer, Logo). The path must not be empty.
    static GlowImage bake (const juce::Path& path, juce::Colour c, const GlowRecipe& r, float scale);

private:
    struct Entry
    {
        std::uint64_t key = 0, recipe = 0;
        std::uint32_t argb = 0;
        int scaleMilli = 0, w = 0, h = 0;
        std::uint64_t stamp = 0;
        GlowImage img;
        CacheBytesToken token;
    };

    std::size_t maxCount;
    std::size_t held = 0;
    std::uint64_t clock = 0;
    int bakeCount = 0;
    std::vector<Entry> entries;
};

// One baked glow image of a curve that changes (the panel's picture): re-baked only when the key, the colour, the
// recipe or the physical scale changes, claimed in cacheBytes(), freed with the owner. Used by every panel with a live curve (PanelFilter, PanelWide, PanelLayer, LayerSample, LayerNoise).
// Lived in PanelFilter.h before; moved here so the panels do not include the filter panel for it.
class GlowSlot
{
public:
    // key = what the caller changes with the shape (the values), recipeId = which recipe is passed (rest or live).
    void draw (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, int recipeId);
    std::size_t bytes() const noexcept { return token_.bytes(); }
    int bakes() const noexcept { return bakes_; }

private:
    GlowImage img_;
    std::uint64_t key_ = 0;
    std::uint32_t argb_ = 0;
    int scaleMilli_ = 0, recipeId_ = -1, bakes_ = 0;
    bool valid_ = false;
    CacheBytesToken token_;
};

// The neon curve of an icon (S:1670-1673), the wrapper of GlowCache::draw that every panel copied: off = a plain grey
// 1 px line (S:1670), else the icon recipe from the cache, without the halo while a hand drags (live). alpha = the
// `amount` of the icon. Replaces drawNeonCurve (PanelDirt.cpp, same body) and the like in PanelClip.cpp / PanelWave.cpp.
void drawNeon (juce::Graphics& g, GlowCache& cache, const juce::Path& path, juce::Colour c, bool live, bool off, float alpha,
               std::uint64_t key);

// Exposed for tests: the box sizes of the 3-pass approximation of a Gaussian of `sigma` pixels, and the blur itself
// on a w x h one byte mask (zero outside), in place.
std::array<int, 3> glowBoxRadii (float sigma) noexcept;
void glowBlur (std::uint8_t* mask, int w, int h, int stride, float sigma);

} // namespace bd::plugin::ui
