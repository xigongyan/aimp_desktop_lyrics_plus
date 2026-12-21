#include "effect_draw_script.h"
#include "effect_plugins.h"

#include <iostream>

int wmain(int argc, wchar_t** argv) {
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
    EffectPack particles;
    const std::wstring emitter =
        L"AIMP-LYRIC-EFFECTS-1\n"
        L"display particles \"Embers\" - 560 single smooth -11 -17 0.97 4 9 1.02 2 0.5 0.46 0.86 0.65 "
        L"script1 \"t\" embers1 26 490 1.6 -45 -82 FFB877 652C32\n"
        L"reveal glyph-embers \"Ember Seep\" - radial 1 0 0.10 0 1.18 0.60 embers1 5 180 1.2 24 -72 FFCC8E 8F3A35\n";
    if (!EffectPack::Parse(emitter, particles) || !EffectPack::Parse(particles.Encode(), decoded) ||
        decoded.displays.front().embers || decoded.displays.front().script.Empty() ||
        decoded.reveals.front().embers || decoded.reveals.front().mask != RevealMask::Radial) return 15;
    auto invalid_emitter = emitter;
    invalid_emitter.replace(invalid_emitter.find(L"embers1 26"), 10, L"embers1 99");
    if (EffectPack::Parse(invalid_emitter, decoded)) return 16;
    const std::wstring script_particles =
        L"AIMP-LYRIC-EFFECTS-1\n"
        L"reveal scripted-particles \"Scripted\" - radial 1 0 0.10 0 1.18 0.60 "
        L"particles1 3 180 1.2 0 0 FFCC8E 8F3A35 "
        L"script1 \"t i * -80 *\" script1 \"r -20 *\" script1 \"1 t -\" script1 \"1 t -\" script1 \"t\"\n";
    if (!EffectPack::Parse(script_particles, particles) ||
        !EffectPack::Parse(particles.Encode(), decoded) ||
        !decoded.reveals.front().embers->program) return 17;
    const auto& program = *decoded.reveals.front().embers->program;
    if (program.x.EvaluateParticle(0.5f, 0.5f, 0.0f, 0.0f) != -20 ||
        program.y.EvaluateParticle(0.5f, 0.5f, 0.5f, 0.0f) != -10 ||
        program.opacity.EvaluateParticle(0.5f, 0.0f, 0.0f, 0.0f) != 0.5f) return 18;
    std::vector<EffectDrawCommand> commands;
    if (!RunEffectDrawScript(L"for i=1,4 do ellipse(0xFFFFFF,t,i,0,2,2) end; ring(10,1,0,0,2,2,1)",
            {0.4f, 100, 30, 1}, commands) || commands.size() != 5 ||
        commands.front().opacity != 0.4f || commands.back().shape != EffectDrawCommand::Shape::Ring)
        return 19;
    if (RunEffectDrawScript(L"while true do end", {}, commands) ||
        RunEffectDrawScript(L"os.execute('echo unexpected')", {}, commands) ||
        RunEffectDrawScript(L"local a={} for i=1,100000 do a[i]={} end", {}, commands) ||
        RunEffectDrawScript(L"for i=1,257 do ellipse(10,1,0,0,2,2) end", {}, commands) ||
        commands.size() != 5) return 20;
    const std::wstring lua_effect = L"AIMP-LYRIC-EFFECTS-1\n"
        L"display lua.demo \"Lua\" - 300 single linear 0 0 1 0 0 1 0 0 0.46 0.86 0.65 "
        L"draw1 \"ellipse(0xAABBCC,t,0,0,4,4)\"\n";
    if (!EffectPack::Parse(lua_effect, particles) ||
        !EffectPack::Parse(particles.Encode(), decoded) ||
        decoded.displays.front().draw_script != L"ellipse(0xAABBCC,t,0,0,4,4)") return 21;
    EffectRegistry batch_registry;
    std::vector<std::wstring> conflicts;
    if (!batch_registry.Add(pack) || !batch_registry.Add(pack, nullptr, &conflicts) ||
        !conflicts.empty()) return 22;
    auto conflicting = pack;
    conflicting.displays.front().duration_ms = 600;
    conflicting.reveals.front().info.id = L"example.batch";
    if (!batch_registry.Add(conflicting, nullptr, &conflicts) ||
        conflicts != std::vector<std::wstring>{L"example.slow"} ||
        batch_registry.Display(L"example.slow").duration_ms != 420 ||
        batch_registry.Reveal(L"example.batch").info.id != L"example.batch") return 23;
    const auto reverse_script = L"ellipse(1,1,0,style_reversed and -3 or 3,1,1)";
    if (!RunEffectDrawScript(reverse_script, {}, commands) || commands.front().coordinates[1] != 3 ||
        !RunEffectDrawScript(reverse_script, {0.5f, 20.0f, 20.0f, 0, true}, commands) ||
        commands.front().coordinates[1] != -3) return 24;
    const std::wstring preview_header = L"AIMP-LYRIC-EFFECTS-1\n"
        L"reveal preview \"Preview\" - ";
    const std::wstring preview_parameters = L" 1 0 0.10 0 0.975 0.74 ";
    const std::wstring preview_scripts = L"script1 \"t\" ahead1 3 script1 \"t 0.5 *\"\n";
    for (const auto* mask : {L"fade", L"radial"}) {
        if (!EffectPack::Parse(preview_header + mask + preview_parameters + preview_scripts, particles) ||
            !EffectPack::Parse(particles.Encode(), decoded) ||
            decoded.reveals.front().mask != (std::wstring(mask) == L"fade" ? RevealMask::Fade : RevealMask::Radial) ||
            decoded.reveals.front().preview_distance != 3 ||
            decoded.reveals.front().preview_script.Evaluate(0.5f, 0.0f) != 0.25f)
            return 25;
    }
    if (EffectPack::Parse(preview_header + L"linear" + preview_parameters + preview_scripts, decoded) ||
        EffectPack::Parse(preview_header + L"radial" + preview_parameters + L"ahead1 3 script1 \"t\"\n", decoded) ||
        EffectPack::Parse(preview_header + L"radial" + preview_parameters +
                          L"script1 \"t\" ahead1 9 script1 \"t\"\n", decoded))
        return 26;
    const std::wstring split_header = L"AIMP-LYRIC-EFFECTS-1\n"
        L"display split.demo \"Split\" - 330 single smooth 0 0 1 0 0 1 0 0 0.46 0.86 0.65 ";
    const std::wstring split_record = L"split1 0.5 35 75 200 280 64 -18 -5 -64 18 5";
    const std::wstring slash = L"line(0xFFFFFF,t,ink_left,cut_y,ink_right,cut_y,1)";
    if (!EffectPack::Parse(split_header + split_record + L" draw1 \"" + slash + L"\"\n", particles) ||
        !EffectPack::Parse(particles.Encode(), decoded) || decoded.displays.size() != 1 ||
        !decoded.displays.front().split || decoded.displays.front().split->fade_end_ms != 280 ||
        decoded.displays.front().split->upper_rotation != -5 ||
        decoded.displays.front().draw_script != slash) return 27;
    const auto fails = [&](const std::wstring& effect) { return !EffectPack::Parse(effect, decoded); };
    if (!fails(split_header + L"split1 0.5 75 35 200 280 64 -18 -5 -64 18 5\n") ||
        !fails(split_header + L"split1 0.5 35 75 200 330 64 -18 -5 -64 18 5\n") ||
        !fails(split_header + split_record + L" script1 \"t\"\n")) return 28;
    const std::wstring angled_record = L"split3 0.5 35 75 200 280 24 -56 4 -24 56 -4 -8 1 200 1\n";
    if (!EffectPack::Parse(split_header + angled_record, particles) ||
        !EffectPack::Parse(particles.Encode(), decoded) ||
        !decoded.displays.front().split || decoded.displays.front().split->angle != -8 ||
        !decoded.displays.front().split->fit_angle || !decoded.displays.front().split->full_opacity ||
        decoded.displays.front().split->incoming_ms != 200) return 32;
    auto relay_split = split_header + split_record + L"\n";
    relay_split.replace(relay_split.find(L"single"), 6, L"relay");
    if (!fails(relay_split)) return 29;
    if (!RunEffectDrawScript(slash, {0.5f, 128, 48, 1, false, true, -4, -65, 63}, commands) ||
        commands.size() != 1 || commands.front().coordinates[0] != -65 ||
        commands.front().coordinates[1] != -4 || commands.front().coordinates[2] != 63)
        return 30;
    if (argc > 1) {
        std::wstring error;
        EffectPack example;
        if (!ReadEffectPackFile(argv[1], example, error) || example.displays.size() != 1 ||
            !example.displays.front().split || example.reveals.size() != 1 ||
            example.reveals.front().draw_script.empty()) return 31;
    }
    std::cout << "Built-in effects, legacy IDs, horizontal split, plugin round trip and validation passed.\n";
}
