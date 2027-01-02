#include "LiberaFxGodotRandom.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <random>

namespace liberafx::godot_adapter {

void LiberaFxRandom::initialize()
{
    godot::ClassDB::register_class<LiberaFxRandom>();
    singleton_ = memnew(LiberaFxRandom);
    godot::Engine::get_singleton()->register_singleton("LiberaFxRandom", singleton_);
}

void LiberaFxRandom::uninitialize()
{
    if (!singleton_) return;
    godot::Engine::get_singleton()->unregister_singleton("LiberaFxRandom");
    memdelete(singleton_);
    singleton_ = nullptr;
}

int LiberaFxRandom::set_game_seed(std::int64_t seed)
{
    auto state = godot::PackedInt64Array{};
    state.push_back(seed);
    state.push_back(0);
    state.push_back(0);
    return set_state(state);
}

godot::PackedInt64Array LiberaFxRandom::get_state() const
{
    auto state = godot::PackedInt64Array{};
    for (const auto value : {source_.seed, source_.counter, source_.repeatedCounter}) state.push_back(value);
    return state;
}

int LiberaFxRandom::set_state(const godot::PackedInt64Array& state)
{
    if (state.size() != 3) return static_cast<int>(Result::InvalidArgument);
    for (auto index = 0; index < 3; ++index)
        if (state[index] < 0 || state[index] > 0xffffffffll) return static_cast<int>(Result::InvalidArgument);
    source_.seed = static_cast<std::uint32_t>(state[0]);
    source_.counter = static_cast<std::uint32_t>(state[1]);
    source_.repeatedCounter = static_cast<std::uint32_t>(state[2]);
    return static_cast<int>(Result::Ok);
}

void LiberaFxRandom::set_repeat_everything(bool on) { repeatEverything_ = on; }

void LiberaFxRandom::set_source(const godot::Callable& source)
{
    generator_ = source;
    toldGenerator_ = false;
}

void LiberaFxRandom::clear_source() { generator_.reset(); }

std::uint32_t LiberaFxRandom::nextShared()
{
    if (generator_) {
        const auto ask = *generator_; // the call may set another one
        asking_ = true;
        const auto given = ask.is_valid() ? ask.call() : godot::Variant{};
        asking_ = false;
        if (given.get_type() == godot::Variant::INT) {
            const auto seed = static_cast<std::int64_t>(given);
            if (seed >= 0 && seed <= 0xffffffffll) return static_cast<std::uint32_t>(seed);
        }
        if (!toldGenerator_)
            godot::UtilityFunctions::push_warning("LIBERA FX: the generator given to LiberaFxRandom.set_source gave no seed (0 to 4294967295). The shared source gives the seeds that it does not.");
        toldGenerator_ = true;
    }
    return source_.next();
}

std::uint32_t LiberaFxRandom::nextTrulyRandom()
{
    if (!repeatEverything_ && !started_) {
        started_ = true;
        source_.trulyRandomStart = std::random_device{}();
        godot::UtilityFunctions::print("LIBERA FX: Truly Random starts from ", static_cast<std::int64_t>(source_.trulyRandomStart), ".");
    }
    return source_.nextTrulyRandom(repeatEverything_);
}

void LiberaFxRandom::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_game_seed", "seed"), &LiberaFxRandom::set_game_seed);
    ClassDB::bind_method(D_METHOD("get_state"), &LiberaFxRandom::get_state);
    ClassDB::bind_method(D_METHOD("set_state", "state"), &LiberaFxRandom::set_state);
    ClassDB::bind_method(D_METHOD("set_source", "source"), &LiberaFxRandom::set_source);
    ClassDB::bind_method(D_METHOD("clear_source"), &LiberaFxRandom::clear_source);
    ClassDB::bind_method(D_METHOD("set_repeat_everything", "on"), &LiberaFxRandom::set_repeat_everything);
    ClassDB::bind_method(D_METHOD("get_repeat_everything"), &LiberaFxRandom::get_repeat_everything);
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::BOOL, "repeat_everything", godot::PROPERTY_HINT_NONE, "", godot::PROPERTY_USAGE_NONE),
        "set_repeat_everything", "get_repeat_everything");
}

} // namespace liberafx::godot_adapter
