// W3-B: the sample layer on the host side. The 18 layer params reach currentSpec, the processor holds the user sample
// (loadLayerSample, setLayerSample, clearLayerSample), a state without a sample clears it.
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/sample.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "PluginTestSupport.h"

using namespace bd::test::plugin_support;

namespace
{
    void put16 (std::vector<std::uint8_t>& b, unsigned v) { b.push_back (v & 255); b.push_back ((v >> 8) & 255); }
    void put32 (std::vector<std::uint8_t>& b, std::uint32_t v) { put16 (b, v & 0xffff); put16 (b, v >> 16); }
    void tag (std::vector<std::uint8_t>& b, const char* t) { for (int i = 0; i < 4; ++i) b.push_back (static_cast<std::uint8_t> (t[i])); }

    // A mono 16 bit PCM WAV of a sine.
    std::vector<std::uint8_t> sineWav (int sr, std::size_t frames)
    {
        std::vector<std::uint8_t> b;
        tag (b, "RIFF"); put32 (b, static_cast<std::uint32_t> (36 + frames * 2)); tag (b, "WAVE");
        tag (b, "fmt "); put32 (b, 16); put16 (b, 1); put16 (b, 1); put32 (b, static_cast<std::uint32_t> (sr));
        put32 (b, static_cast<std::uint32_t> (sr * 2)); put16 (b, 2); put16 (b, 16);
        tag (b, "data"); put32 (b, static_cast<std::uint32_t> (frames * 2));
        for (std::size_t i = 0; i < frames; ++i)
            put16 (b, static_cast<unsigned> (static_cast<std::int16_t> (std::lround (12000.0 * std::sin (0.05 * static_cast<double> (i))))) & 0xffff);
        return b;
    }

    // A temp file that is deleted at the end of the scope.
    struct TempFile
    {
        juce::File file = juce::File::createTempFile (".wav");
        explicit TempFile (const std::vector<std::uint8_t>& bytes) { REQUIRE (file.replaceWithData (bytes.data(), bytes.size())); }
        ~TempFile() { file.deleteFile(); }
    };

    std::shared_ptr<const bd::LayerSample> makeSmall()
    {
        std::string err;
        const auto wav = sineWav (48000, 4800);
        auto s = bd::importWav (wav.data(), wav.size(), "small", bd::kMaxSampleFrames, &err);
        REQUIRE (s != nullptr);
        return s;
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_load_wav_sets_the_sample_and_changes_no_param")
{
    auto p = makeProcessor();
    REQUIRE (p->layerSample() == nullptr);
    const auto gen0 = p->takeStore().generation();

    TempFile tmp (sineWav (48000, 4800));
    juce::String err = "stale";
    REQUIRE (p->loadLayerSample (tmp.file, err));
    CHECK (err.isEmpty());
    const auto s = p->layerSample();
    REQUIRE (s != nullptr);
    CHECK (s->pcm.size() == 4800);
    CHECK (s->name == tmp.file.getFileNameWithoutExtension().toStdString());

    // No parameter moved (the hit source stays off).
    for (const auto& d : bd::plugin::paramDefs())
    {
        INFO (d.id);
        CHECK (getPlain (*p, d.id) == Catch::Approx (d.def).margin (1e-5));
    }
    p->pollParams();
    CHECK (p->takeStore().generation() > gen0);   // the new sample re-renders
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_bad_file_returns_false_with_err_and_changes_nothing")
{
    auto p = makeProcessor();
    const auto kept = makeSmall();
    p->setLayerSample (kept);
    p->pollParams();
    const auto gen = p->takeStore().generation();

    const auto expectFail = [&] (const juce::File& f) {
        juce::String err;
        CHECK_FALSE (p->loadLayerSample (f, err));
        CHECK (err.isNotEmpty());
        CHECK (p->layerSample() == kept);
        p->pollParams();
        CHECK (p->takeStore().generation() == gen);
    };

    expectFail (juce::File::createTempFile (".wav"));   // does not exist
    {
        const std::vector<std::uint8_t> junk (100, 0x41);
        TempFile tmp (junk);
        expectFail (tmp.file);
    }
    {
        auto wav = sineWav (48000, 4800);
        wav.resize (30);   // cut in the fmt/data headers
        TempFile tmp (wav);
        expectFail (tmp.file);
    }
    {
        TempFile tmp ({});   // empty file
        expectFail (tmp.file);
    }
    expectFail (juce::File::getSpecialLocation (juce::File::tempDirectory));   // a directory
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_thirty_seconds_wav_is_cut_to_three")
{
    auto p = makeProcessor();
    TempFile tmp (sineWav (48000, 48000 * 30));
    juce::String err;
    REQUIRE (p->loadLayerSample (tmp.file, err));
    const auto s = p->layerSample();
    REQUIRE (s != nullptr);
    CHECK (s->pcm.size() == 144000);
    CHECK (s->pcm.size() == bd::kMaxSampleFrames);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_other_sample_rate_is_resampled_to_48k")
{
    auto p = makeProcessor();
    TempFile tmp (sineWav (24000, 2400));
    juce::String err;
    REQUIRE (p->loadLayerSample (tmp.file, err));
    REQUIRE (p->layerSample() != nullptr);
    CHECK (p->layerSample()->pcm.size() == 4800);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_current_spec_carries_params_and_the_sample_pointer")
{
    auto p = makeProcessor();

    // Defaults: the layer is off, the spec has the defaults of the SoundSpec.
    {
        const auto s = p->currentSpec();
        const bd::SoundSpec ref;
        CHECK (s.layer.noise.level == ref.layer.noise.level);
        CHECK (s.layer.noise.type == ref.layer.noise.type);
        CHECK (s.layer.noise.freq == ref.layer.noise.freq);
        CHECK (s.layer.noise.freqEnd == ref.layer.noise.freqEnd);
        CHECK (s.layer.noise.sweep == ref.layer.noise.sweep);
        CHECK (s.layer.noise.q == ref.layer.noise.q);
        CHECK (s.layer.noise.attack == ref.layer.noise.attack);
        CHECK (s.layer.noise.hold == ref.layer.noise.hold);
        CHECK (s.layer.noise.decay == ref.layer.noise.decay);
        CHECK (s.layer.hit.source == ref.layer.hit.source);
        CHECK (s.layer.hit.level == ref.layer.hit.level);
        CHECK (s.layer.hit.offset == ref.layer.hit.offset);
        CHECK (s.layer.hit.hp == ref.layer.hit.hp);
        CHECK (s.layer.hit.click.noise == ref.layer.hit.click.noise);
        CHECK (s.layer.hit.click.blip == ref.layer.hit.click.blip);
        CHECK (s.layer.hit.click.decay == ref.layer.hit.click.decay);
        CHECK (s.layer.hit.click.tone == ref.layer.hit.click.tone);
        CHECK (s.layer.hit.click.pitch == ref.layer.hit.click.pitch);
        CHECK (s.layer.hit.sample == nullptr);
    }

    // PLAN v3.1 C5 (W3-A): the level and the switch of the noise and the sample are the mix lanes now; noiseLevel, hitSource
    // and hitLevel are legacy rows (the spec keeps the values of the curves for them, the sound does not read them).
    setPlain (*p, "noiseLevel", 1.25);
    setPlain (*p, "mixNoiseOn", 1);
    setPlain (*p, "mixNoiseDb", 2);
    setPlain (*p, "mixSampleOn", 1);
    setPlain (*p, "mixSampleDb", -3.5);
    setPlain (*p, "noiseType", 2);
    setPlain (*p, "noiseFreq", 800);
    setPlain (*p, "noiseFreqEnd", 5000);
    setPlain (*p, "noiseSweep", 120);
    setPlain (*p, "noiseQ", 4);
    setPlain (*p, "noiseAttack", 12.5);
    setPlain (*p, "noiseHold", 55);
    setPlain (*p, "noiseDecay", 300);
    setPlain (*p, "hitSource", 2);
    setPlain (*p, "hitLevel", 1.1);
    setPlain (*p, "hitOffset", 7.5);
    setPlain (*p, "hitHp", 250);
    setPlain (*p, "clickNoise", 0.25);
    setPlain (*p, "clickBlip", 0.75);
    setPlain (*p, "clickDecay", 12);
    setPlain (*p, "clickTone", 9000);
    setPlain (*p, "clickPitch", 2500);

    const auto smp = makeSmall();
    p->setLayerSample (smp);

    const auto curves = p->curves();
    const auto s = p->currentSpec();
    CHECK (s.layer.noise.level == curves.layer.noise.level);
    CHECK (s.mix.noise == bd::SoundSpec::Mix::Lane { 2, true });
    CHECK (s.mix.sample.on);
    CHECK (s.mix.sample.db == Catch::Approx (-3.5));
    CHECK (s.layer.noise.type == bd::NoiseType::Hp);
    CHECK (s.layer.noise.freq == Catch::Approx (800));
    CHECK (s.layer.noise.freqEnd == Catch::Approx (5000));
    CHECK (s.layer.noise.sweep == Catch::Approx (120));
    CHECK (s.layer.noise.q == Catch::Approx (4).margin (0.006));
    CHECK (s.layer.noise.attack == Catch::Approx (12.5));
    CHECK (s.layer.noise.hold == Catch::Approx (55));
    CHECK (s.layer.noise.decay == Catch::Approx (300));
    CHECK (s.layer.hit.source == curves.layer.hit.source);
    CHECK (s.layer.hit.level == curves.layer.hit.level);
    CHECK (s.layer.hit.offset == Catch::Approx (7.5));
    CHECK (s.layer.hit.hp == Catch::Approx (250));
    CHECK (s.layer.hit.click.noise == Catch::Approx (0.25));
    CHECK (s.layer.hit.click.blip == Catch::Approx (0.75));
    CHECK (s.layer.hit.click.decay == Catch::Approx (12));
    CHECK (s.layer.hit.click.tone == Catch::Approx (9000));
    CHECK (s.layer.hit.click.pitch == Catch::Approx (2500));
    CHECK (s.layer.hit.sample == smp);   // the same object, shared and never copied

    // The layer params are render params: a change reaches the store.
    p->pollParams();
    const auto gen = p->takeStore().generation();
    setPlain (*p, "mixNoiseDb", 6.0);
    p->pollParams();
    CHECK (p->takeStore().generation() > gen);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_clear_gives_null_and_re_renders")
{
    auto p = makeProcessor();
    p->setLayerSample (makeSmall());
    REQUIRE (p->layerSample() != nullptr);
    p->pollParams();
    const auto gen = p->takeStore().generation();

    p->clearLayerSample();
    CHECK (p->layerSample() == nullptr);
    CHECK (p->currentSpec().layer.hit.sample == nullptr);
    p->pollParams();
    CHECK (p->takeStore().generation() > gen);

    // Clearing again is no change.
    const auto gen2 = p->takeStore().generation();
    p->clearLayerSample();
    p->pollParams();
    CHECK (p->takeStore().generation() == gen2);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_set_state_of_v2_clears_the_sample")
{
    auto donor = makeProcessor();
    std::string v2 = stateBytes (*donor);
    const auto at = v2.find ("version=\"");
    REQUIRE (at != std::string::npos);
    v2.replace (at, std::string ("version=\"3\"").size(), "version=\"2\"");   // no sample in a v2 text, whatever the codec writes
    REQUIRE (v2.rfind ("<Badoom version=\"2\">", 0) == 0);

    auto p = makeProcessor();
    p->setLayerSample (makeSmall());
    REQUIRE (p->layerSample() != nullptr);
    p->pollParams();
    const auto gen = p->takeStore().generation();

    loadBytes (*p, v2);
    CHECK (p->layerSample() == nullptr);
    CHECK (p->currentSpec().layer.hit.sample == nullptr);
    CHECK (p->takeStore().generation() > gen);   // setStateInformation polls: the clear reached the store
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_layer_bad_state_keeps_the_sample")
{
    auto p = makeProcessor();
    const auto kept = makeSmall();
    p->setLayerSample (kept);
    const std::string junk = "not a state";
    loadBytes (*p, junk);
    CHECK (p->layerSample() == kept);
}
