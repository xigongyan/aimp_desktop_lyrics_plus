#define NOMINMAX
#include <windows.h>

#include "effect_draw_script.h"

extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

#include <cmath>
#include <cstdlib>

namespace {
constexpr size_t kMemoryLimit = 512 * 1024;
constexpr unsigned kCommandLimit = 256;
constexpr int kInstructionLimit = 20000;

struct Context {
    size_t memory = 0;
    unsigned count = 0;
    const EffectDrawFrame& frame;
    std::array<EffectDrawCommand, kCommandLimit> commands;
};

Context& GetContext(lua_State* state) {
    void* data = nullptr;
    lua_getallocf(state, &data);
    return *static_cast<Context*>(data);
}

void* Allocate(void* data, void* ptr, size_t old_size, size_t size) {
    auto& context = *static_cast<Context*>(data);
    const size_t used = context.memory - (ptr ? old_size : 0);
    if (!size) {
        std::free(ptr);
        context.memory = used;
        return nullptr;
    }
    if (size > kMemoryLimit - used) return nullptr;
    if (void* result = std::realloc(ptr, size)) {
        context.memory = used + size;
        return result;
    }
    return nullptr;
}

float Number(lua_State* state, int index, double lower, double upper) {
    const auto value = luaL_checknumber(state, index);
    if (!std::isfinite(value) || value < lower || value > upper)
        luaL_argerror(state, index, "value outside drawing range");
    return static_cast<float>(value);
}

int Draw(lua_State* state) {
    auto& context = GetContext(state);
    if (context.count >= kCommandLimit) return luaL_error(state, "drawing command limit");
    auto& command = context.commands[context.count];
    command.shape = static_cast<EffectDrawCommand::Shape>(lua_tointeger(state, lua_upvalueindex(1)));
    const auto rgb = luaL_checkinteger(state, 1);
    if (rgb < 0 || rgb > 0xffffff) return luaL_argerror(state, 1, "expected RGB");
    command.rgb = static_cast<uint32_t>(rgb);
    command.opacity = Number(state, 2, 0, 1);
    const int args = lua_gettop(state);
    if (command.shape == EffectDrawCommand::Shape::Polygon) {
        const int coordinates = args - 2;
        if (coordinates < 6 || coordinates > 24 || coordinates % 2)
            return luaL_error(state, "polygon requires 3 to 12 coordinate pairs");
        command.points = static_cast<unsigned>(coordinates / 2);
        for (int i = 0; i < coordinates; ++i)
            command.coordinates[i] = Number(state, i + 3, -2048, 2048);
    } else {
        const bool ellipse = command.shape != EffectDrawCommand::Shape::Line;
        const bool outline = command.shape != EffectDrawCommand::Shape::Ellipse;
        if (args != (outline ? 7 : 6)) return luaL_error(state, "incorrect drawing argument count");
        for (int i = 0; i < 4; ++i)
            command.coordinates[i] = Number(state, i + 3, ellipse && i >= 2 ? 0 : -2048, 2048);
        if (outline) command.stroke = Number(state, 7, 0.1, 64);
    }
    ++context.count;
    return 0;
}

int Sine(lua_State* state) {
    lua_pushnumber(state, std::sin(luaL_checknumber(state, 1)));
    return 1;
}
int Cosine(lua_State* state) {
    lua_pushnumber(state, std::cos(luaL_checknumber(state, 1)));
    return 1;
}

int Execute(lua_State* state) {
    const auto& frame = GetContext(state).frame;
    lua_pushnumber(state, frame.progress); lua_setglobal(state, "t");
    lua_pushnumber(state, frame.width); lua_setglobal(state, "width");
    lua_pushnumber(state, frame.height); lua_setglobal(state, "height");
    lua_pushinteger(state, frame.seed); lua_setglobal(state, "seed");
    lua_pushboolean(state, frame.style_reversed); lua_setglobal(state, "style_reversed");
    lua_pushboolean(state, frame.split_enabled); lua_setglobal(state, "split_enabled");
    lua_pushnumber(state, frame.cut_y); lua_setglobal(state, "cut_y");
    lua_pushnumber(state, frame.split_enabled ? frame.ink_left : -frame.width * 0.5f);
    lua_setglobal(state, "ink_left");
    lua_pushnumber(state, frame.split_enabled ? frame.ink_right : frame.width * 0.5f);
    lua_setglobal(state, "ink_right");
    lua_pushnumber(state, frame.cut_x); lua_setglobal(state, "cut_x");
    lua_pushnumber(state, frame.cut_angle); lua_setglobal(state, "cut_angle");
    lua_pushnumber(state, frame.cut_reach); lua_setglobal(state, "cut_reach");
    lua_pushnumber(state, frame.glyph_ms); lua_setglobal(state, "glyph_ms");
    lua_pushcfunction(state, Sine); lua_setglobal(state, "sin");
    lua_pushcfunction(state, Cosine); lua_setglobal(state, "cos");
    const char* names[] = {"ellipse", "ring", "line", "polygon"};
    for (int i = 0; i < 4; ++i) {
        lua_pushinteger(state, i);
        lua_pushcclosure(state, Draw, 1);
        lua_setglobal(state, names[i]);
    }
    lua_sethook(state, [](lua_State* vm, lua_Debug*) {
        luaL_error(vm, "script instruction limit");
    }, LUA_MASKCOUNT, kInstructionLimit);
    lua_call(state, 0, 0);
    return 0;
}
}

bool RunEffectDrawScript(const std::wstring& source, const EffectDrawFrame& frame,
                         std::vector<EffectDrawCommand>& commands) {
    if (source.empty() || source.size() > 16384) return false;
    const auto count = static_cast<int>(source.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source.data(), count,
                                          nullptr, 0, nullptr, nullptr);
    if (!bytes) return false;
    std::string code(bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source.data(), count,
                             code.data(), bytes, nullptr, nullptr)) return false;
    Context context{0, 0, frame, {}};
    lua_State* state = lua_newstate(Allocate, &context);
    if (!state) return false;
    lua_pushcfunction(state, Execute);
    const bool complete = luaL_loadbufferx(state, code.data(), code.size(), "effect", "t") == LUA_OK &&
                          lua_pcall(state, 1, 0, 0) == LUA_OK;
    lua_close(state);
    if (complete) commands.assign(context.commands.begin(), context.commands.begin() + context.count);
    return complete;
}
