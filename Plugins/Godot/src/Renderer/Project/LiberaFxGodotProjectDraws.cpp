#include "LiberaFxGodotProjectDraws.h"
#include "../LiberaFxGodotRenderDetail.h"
#include "../LiberaFxGodotRender.h"
#include "../LiberaFxGodotHostView.h"
#include "../LiberaFxGodotLodViews.h"
#include "../../Player/LiberaFxGodotPlayer.h"
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <deque>
#include <utility>

namespace liberafx::godot_adapter {

namespace project_renderers {
namespace {
auto waiting() -> std::deque<std::shared_ptr<Card>>&
{
    static auto cards = std::deque<std::shared_ptr<Card>>{};
    return cards;
}
auto node(std::uint64_t id) -> godot::Node3D* { return godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(id)); }
} // namespace

auto Card::frame(Result& result) -> draw::RendererFrame*
{
    result = Result::Ok;
    if (calling_) return nullptr; // the code steps its own effect: it still reads the last frame
    const auto draws = version_ == version() ? entry_ : find(*draw_->project);
    if (!draws || draws->failed)
    {
        if (code_.is_valid()) // to end it
        {
            if (!std::exchange(queued_, true)) waiting().push_back(shared_from_this());
            return nullptr;
        }
        entry_ = draws;
        version_ = version();
        return nullptr;
    }
    if (!frame_) result = draw::RendererFrame::create(*draw_, frame_);
    return frame_.get();
}

void Card::wait(const godot::Node3D& scope)
{
    scope_ = scope.get_instance_id();
    if (!std::exchange(queued_, true)) waiting().push_back(shared_from_this());
}

void Card::leave()
{
    over_ = true;
    if (code_.is_null()) return;
    if (!std::exchange(queued_, true)) waiting().push_back(shared_from_this());
    // No other effect may be drawn after this. Before the nodes that were freed in this frame go.
    callable_mp_static(&Card::callWaiting).call_deferred();
}

void Card::callWaiting()
{
    while (!waiting().empty())
    {
        const auto card = std::move(waiting().front()); // what runs holds it
        waiting().pop_front();
        card->queued_ = false;
        if (!card->calling_) card->call();
    }
}

void Card::release() { waiting().clear(); }

void Card::call()
{
    calling_ = true;
    if (version_ != version())
    {
        version_ = version();
        auto found = find(*draw_->project);
        if (found != entry_) end();
        entry_ = std::move(found);
    }
    if (!over_ && frame_ && entry_ && !entry_->failed)
    {
        if (code_.is_null()) begin();
        if (code_.is_valid() && !over_)
        {
            place();
            if (seen_.is_null()) seen_.instantiate();
            seen_->open(frame_.get());
            code_->draw(seen_);
            seen_->open(nullptr);
        }
    }
    calling_ = false;
    if (over_ || !entry_ || entry_->failed) end();
}

void Card::begin()
{
    auto* scope = node(scope_);
    if (!scope) return;
    const auto entry = entry_; // the factory may register again
    const auto made = entry->factory.call();
    auto code = godot::Ref<LiberaRenderer>(godot::Object::cast_to<LiberaRenderer>(made.operator godot::Object*()));
    if (code.is_null())
    {
        entry->failed = true;
        godot::UtilityFunctions::push_error("LIBERA FX: the factory of the renderer '", godot::String::utf8(draw_->project->name.c_str()),
            "' gives no LiberaRenderer, so its draws are left out.");
        return;
    }
    auto* parent = memnew(godot::Node3D);
    parent->set_name("LiberaFxRenderer");
    parent->set_as_top_level(true); // the scope's frame turns and mirrors Godot's axes
    scope->add_child(parent);
    parent_ = parent->get_instance_id();
    place();
    auto* effect = static_cast<godot::Node*>(scope);
    while (effect && !godot::Object::cast_to<LiberaFxEffect>(effect)) effect = effect->get_parent();
    auto setup = godot::Ref<LiberaRendererSetup>{};
    setup.instantiate();
    setup->assign(effect ? static_cast<std::uint64_t>(effect->get_instance_id()) : 0, parent_, material_, globalOrder_, draw_);
    code_ = code;
    code->begin(setup);
}

// At the origin of the instance, upright and of size 1 whatever its owner does.
void Card::place()
{
    auto* parent = node(parent_);
    if (!parent || !parent->is_inside_tree() || frame_->count() == 0) return;
    const auto& origin = frame_->origin();
    parent->set_global_transform(godot::Transform3D(godot::Basis(), godot::Vector3(origin[0], origin[1], origin[2])));
}

void Card::end()
{
    if (const auto code = std::exchange(code_, {}); code.is_valid()) code->end();
    if (auto* parent = node(std::exchange(parent_, 0)); parent && !parent->is_queued_for_deletion()) parent->queue_free();
}
} // namespace project_renderers

auto PackageRenderRenderer::readCpuProject(const draw::Draw& described, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, CpuParticleDraw& draw) -> Result
{
    if (const auto read = readCpuCommon(described, draw); read != Result::Ok) return read;
    draw.project = std::make_shared<const draw::Draw>(described);
    if (described.materials.empty()) return Result::Ok;
    auto source = sprites::materialSource(described);
    source.material = "builtin:engine-material";
    return prepareSpriteMaterial(source, textureBindings, materialBindings, draw.material);
}

auto PackageRenderRenderer::updateCpuProject(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result
{
    auto result = Result::Ok;
    auto* frame = renderable.project.card->frame(result);
    if (!frame) return result;
    const auto unit = host.coordinateBasis().unitsPerMetre;
    const auto quality = host.hostQuality();
    // One frame serves every camera: it is read while a camera's band draws it, as for lights.
    if (host.displayHidden() || (draw.sort.levels.table && draw.sort.levels.entry >= 0 && renderable.hasPlaced &&
            !draw_order::drawnAnywhere(draw.sort, renderable.lightKey, unit, renderable.placed.origin,
                lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)))))
    {
        buildCpuDraw(scope, draw, renderable, true); // marks it off (quality/LOD)
        frame->clear();
        renderable.activeCount = 0;
        renderable.project.card->wait(node);
        return Result::Ok;
    }
    auto camera = render_views::HostView{};
    auto seen = camera.read(node, draw.sort, draw.viewDependent, renderable.lightKey);
    const auto owner = bounds::hostMatrix(owner_.transform); // of a Fixed box
    seen.ownerToWorld = owner.data();
    if (result = frame->update(host, scope, seen); result != Result::Ok) return result;
    const auto& origin = frame->origin();
    renderable.placed = godot::Transform3D(godot::Basis(), godot::Vector3(origin[0], origin[1], origin[2]));
    renderable.hasPlaced = true;
    renderable.activeCount = static_cast<std::uint32_t>(frame->count());
    renderable.project.card->wait(node);
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
