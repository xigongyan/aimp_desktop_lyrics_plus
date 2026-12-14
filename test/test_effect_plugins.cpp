#include "effect_plugins.h"

#include <iostream>

int main() {
    EffectRegistry registry;
    if (registry.Builtin().displays.size() != 6 || registry.Builtin().reveals.size() != 7) return 1;
    if (registry.Display(LegacyDisplayEffectId(4)).duration_ms != 280 ||
        !registry.Display(LegacyDisplayEffectId(4)).relay ||
        registry.Reveal(LegacyRevealEffectId(4)).mask != RevealMask::Radial) return 2;
    if (registry.Display(L"missing").info.id != kDefaultDisplayEffect ||
        registry.Reveal(L"missing").info.id != kDefaultRevealEffect) return 3;

    EffectPack pack;
    const std::wstring extension =
        L"AIMP-LYRIC-EFFECTS-1\r\n"
        L"display example.slow \"Slow Crossfade\" - 420 single linear 0 0 1 0 0 1 0 0 0.46 0.86 0.65\r\n"
        L"reveal example.down \"Downward\" - linear 0 1 0.18 0 0.975 0.74\r\n";
    if (!EffectPack::Parse(extension, pack) || !registry.Add(pack)) return 4;
    if (registry.Display(L"example.slow").duration_ms != 420 ||
        registry.Reveal(L"example.down").dy != 1.0f || !registry.Add(pack)) return 5;
    EffectPack decoded;
    if (!EffectPack::Parse(registry.Imported().Encode(), decoded) ||
        decoded.Encode() != registry.Imported().Encode()) return 6;
    if (EffectPack::Parse(extension + L"reveal invalid \"Bad\" - linear 0 0 0 0 1 0.7\n", decoded) ||
        decoded.Encode() != registry.Imported().Encode()) return 7;
    if (!registry.Add(registry.Builtin()) || registry.Imported().Encode() != decoded.Encode()) return 8;
    EffectPack mixed;
    if (!EffectPack::Parse(extension +
            L"reveal example.down \"Duplicate\" - linear 0 -1 0.18 0 0.975 0.74\n"
            L"reveal example.new \"New\" - fade 1 0 0.18 0 0.975 0.74\n", mixed)) return 9;
    if (mixed.reveals.size() != 2 || !registry.Add(mixed) ||
        registry.Reveal(L"example.down").dy != 1.0f ||
        registry.Reveal(L"example.new").mask != RevealMask::Fade) return 10;
    EffectPack scripted;
    if (!EffectPack::Parse(extension +
            L"reveal scripted \"Pop\" - fade 1 0 0.1 0 0.975 0.74 script1 \"t 0.12 >\"\n", scripted))
        return 11;
    if (!EffectPack::Parse(scripted.Encode(), decoded) ||
        decoded.reveals.back().script.Evaluate(0.1f, 0.5f) != 0 ||
        decoded.reveals.back().script.Evaluate(0.2f, 0.5f) != 1) return 12;
    if (EffectPack::Parse(extension +
            L"reveal invalid \"Bad\" - fade 1 0 0.1 0 0.975 0.74 script1 \"t +\"\n", decoded))
        return 13;
    if (registry.Remove(registry.Builtin()) != 0 || registry.Remove(pack) != 2 ||
        registry.Remove(pack) != 0 || registry.Display(L"example.slow").info.id != kDefaultDisplayEffect ||
        registry.Reveal(L"example.new").mask != RevealMask::Fade) return 14;
    std::cout << "Built-in effects, legacy IDs, plugin round trip and validation passed.\n";
}
