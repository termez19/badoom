// Dirt parameters: SCHEMA dirt.js:69-78, the CHARACTERS table dirt.js:45-66, normalize dirt.js:86-92.
// Namespace bd::dirt (the DSP of W3-B lives here too).
#pragma once

#include <string_view>

#include "core/json.h"

namespace bd::dirt {

enum class Character { Ember, Fist, Torn, Snarl, Disrespect, Damn };
inline constexpr int kCharacterCount = 6;

// The shaper curve of a character (dirt.js:31-35, 64): which function dirt_shaper.h evaluates, curveK = the k of clipK.
enum class CurveKind { Soft, ClipK, Fold, Damn };

// The five fine controls (what the host exposes as "fine").
struct Fine {
    double tone = 0, bite = 0, bias = 0, breakup = 0, sub = 0;
    bool operator==(const Fine&) const = default;
};

// One row of dirt.js CHARACTERS. A field a JS row leaves out is 0 (heat), false (usesDrive).
struct CharacterDef {
    const char* id;    // "torn"
    const char* name;  // "TORN"
    double drive;      // dB of pre-gain at amount 1
    double bend;
    double droop;
    double lp;     // Hz
    double shelf;  // dB
    double heat;
    double dc;
    double skew;
    double rect;
    CurveKind curve;
    double curveK;     // clipK(u, k) for CurveKind::ClipK, else 0
    bool usesDrive;    // the curve takes the drive gain G (damn)
    Fine def;          // fine-control defaults of the character
};

const CharacterDef& characterDef(Character c) noexcept;
const char* characterId(Character c) noexcept;  // "ember" .. "damn"
// dirt.js BY_ID lookup. False when the id is not one of the six (out unchanged).
bool parseCharacter(std::string_view id, Character& out) noexcept;

// The normalized settings (dirt.js:86-92).
struct DirtParams {
    double amount = 0;  // 0..1, 0 = bypass
    Character character = Character::Torn;
    double tone = 0, bite = 0.7, bias = 0.3, breakup = 0.55, sub = 0.45;  // the defaults of torn
    int seed = 7;                                                          // 1..9999
};

// dirt.js:82-85: amount 0, the character, its fine defaults, seed 7.
DirtParams defaults(Character c = Character::Torn);

// dirt.js:86-92. raw: any JSON (not an object = defaults of torn). Unknown or missing character = torn; a missing or
// non-number fine control takes the character's default; clamps as in the JS.
DirtParams normalize(const json::Value& raw);

// {"amount","character","tone","bite","bias","breakup","sub","seed"} in the JS key order.
json::Value toJson(const DirtParams& p);

}  // namespace bd::dirt
