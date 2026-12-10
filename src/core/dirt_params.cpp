#include "core/dirt_params.h"

#include <cstring>

#include "core/jsmath.h"
#include "core/jsval.h"

namespace bd::dirt {

namespace {

// dirt.js:45-66, in the order ember fist torn snarl disrespect damn.
constexpr CharacterDef kTable[kCharacterCount] = {
    {"ember", "EMBER", 14, 1.2, 0, 6500, 0, 0, 0.45, 0.1, 0, CurveKind::Soft, 0, false, {0, 0.5, 0.25, 0, 0.3}},
    {"fist", "FIST", 30, 1.6, 0, 12000, 0, 0, 0.2, 0.3, 0, CurveKind::ClipK, 0.07, false, {0, 0.55, 0, 0, 0.3}},
    {"torn", "TORN", 27, 1.4, 0.4, 5200, 2, 3, 0.3, 0.3, 0, CurveKind::ClipK, 0.14, false, {0, 0.7, 0.3, 0.55, 0.45}},
    {"snarl", "SNARL", 10.5, 1, 0, 9000, 0, 0, 0.3, 0.15, 0, CurveKind::Fold, 0, false, {0, 0.75, 0.1, 0, 0.6}},
    {"disrespect", "DISRESPECT", 24, 1.3, 0.2, 8000, 1, 0, 0.1, 0.62, 0.45, CurveKind::ClipK, 0.1, false,
     {0, 0.65, 0.75, 0.15, 0.6}},
    {"damn", "DAMN", 26, 1.3, 0.15, 14000, 2, 4, 0.2, 0.45, 0, CurveKind::Damn, 0, true, {0.15, 0.85, 0.5, 0.35, 0.5}},
};

}  // namespace

const CharacterDef& characterDef(Character c) noexcept { return kTable[static_cast<int>(c)]; }
const char* characterId(Character c) noexcept { return kTable[static_cast<int>(c)].id; }

bool parseCharacter(std::string_view id, Character& out) noexcept {
    for (int i = 0; i < kCharacterCount; ++i)
        if (id == kTable[i].id) {
            out = static_cast<Character>(i);
            return true;
        }
    return false;
}

DirtParams defaults(Character c) {
    const Fine& f = characterDef(c).def;
    DirtParams p;
    p.amount = 0;
    p.character = c;
    p.tone = f.tone;
    p.bite = f.bite;
    p.bias = f.bias;
    p.breakup = f.breakup;
    p.sub = f.sub;
    p.seed = 7;
    return p;
}

// dirt.js:86-92
DirtParams normalize(const json::Value& s) {
    using jsval::clamp;
    using jsval::num;
    const json::Value* raw = s.isObject() ? &s : nullptr;
    auto get = [&](std::string_view k) { return raw != nullptr ? raw->find(k) : nullptr; };

    Character ch = Character::Torn;
    if (const std::string* id = jsval::strOf(get("character"))) parseCharacter(*id, ch);
    const Fine& d = characterDef(ch).def;

    DirtParams o;
    o.amount = clamp(num(get("amount"), 0), 0, 1);
    o.character = ch;
    o.tone = clamp(num(get("tone"), d.tone), -1, 1);
    o.bite = clamp(num(get("bite"), d.bite), 0, 1);
    o.bias = clamp(num(get("bias"), d.bias), 0, 1);
    o.breakup = clamp(num(get("breakup"), d.breakup), 0, 1);
    o.sub = clamp(num(get("sub"), d.sub), 0, 1);
    o.seed = static_cast<int>(jsRound(clamp(num(get("seed"), 7), 1, 9999)));
    return o;
}

json::Value toJson(const DirtParams& p) {
    json::Value o = json::Value::object();
    o.set("amount", p.amount);
    o.set("character", characterId(p.character));
    o.set("tone", p.tone);
    o.set("bite", p.bite);
    o.set("bias", p.bias);
    o.set("breakup", p.breakup);
    o.set("sub", p.sub);
    o.set("seed", p.seed);
    return o;
}

}  // namespace bd::dirt
