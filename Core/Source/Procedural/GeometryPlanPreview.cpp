// The C entry points of a geometry plan, for hosts without C++: the editor's model preview.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include <memory>
#include <new>

struct LiberaGeometryPlanInstance {
    liberafx::geometry_plan::Instance instance;
};

namespace liberafx::geometry_plan {

static auto createInstance(const std::uint8_t* packet, std::uint32_t size, LiberaGeometryPlanInstance** out) -> Result
{
    auto steps = std::vector<Step>{};
    auto counts = Counts{};
    auto status = readPacket(packet, size, steps, counts);
    if (status != Result::Ok)
    {
        return status;
    }
    auto plan = Plan{};
    status = Plan::create(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, plan);
    if (status != Result::Ok)
    {
        return status;
    }
    auto created = std::make_unique<LiberaGeometryPlanInstance>();
    status = Instance::create(plan, created->instance);
    if (status == Result::Ok)
    {
        *out = created.release();
    }
    return status;
}

}

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_create(const uint8_t* packet, uint32_t size,
    LiberaGeometryPlanInstance** instance)
{
    if (packet == nullptr || instance == nullptr)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *instance = nullptr;
    try
    {
        return static_cast<LiberaResult>(liberafx::geometry_plan::createInstance(packet, size, instance));
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_INSUFFICIENT_WORK;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_evaluate(LiberaGeometryPlanInstance* instance, double time, uint32_t* changed)
{
    if (instance == nullptr || changed == nullptr)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return static_cast<LiberaResult>(instance->instance.evaluate(nullptr, 0, time, *changed));
}

LiberaResult LIBERA_INTEROP_CALL libera_geometry_plan_view(const LiberaGeometryPlanInstance* instance, LiberaProceduralModelView* view)
{
    if (instance == nullptr || view == nullptr)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *view = instance->instance.view();
    return LIBERA_OK;
}

void LIBERA_INTEROP_CALL libera_geometry_plan_release(LiberaGeometryPlanInstance* instance)
{
    delete instance;
}

}
