#include "liberafx/engine/Procedural/LbVertexRules.h"
#include "../PointSets/LbPointRule.h"
#include <algorithm>
#include <new>

namespace liberafx::vertex_rules {

using geometry_plan::Step;

inline constexpr std::uint32_t kLbMaxOuterValues = 128;

struct Rules::Impl {
    struct OfStep {
        std::uint32_t step = 0;
        std::shared_ptr<point_rule::Rule> rule;
    };
    std::vector<OfStep> rules;
    std::uint32_t outer = 0;
    std::vector<float> values;
};

Rules::Rules() noexcept = default;
Rules::~Rules() = default;
Rules::Rules(Rules&&) noexcept = default;
Rules& Rules::operator=(Rules&&) noexcept = default;

static auto word(const std::uint8_t*& bytes, std::size_t& left) -> std::uint32_t
{
    if (left < 4)
    {
        left = 0;
        return 0;
    }
    const auto value = static_cast<std::uint32_t>(bytes[0]) | static_cast<std::uint32_t>(bytes[1]) << 8 |
        static_cast<std::uint32_t>(bytes[2]) << 16 | static_cast<std::uint32_t>(bytes[3]) << 24;
    bytes += 4;
    left -= 4;
    return value;
}

Result Rules::read(const std::uint8_t* bytes, std::size_t size, std::vector<Step>& steps, Rules& rules) noexcept
{
    if (bytes == nullptr || size < 16)
    {
        return Result::InvalidArgument;
    }
    try
    {
        auto out = std::make_unique<Impl>();
        auto changed = steps;
        const auto magic = word(bytes, size), version = word(bytes, size);
        out->outer = word(bytes, size);
        const auto count = word(bytes, size);
        if (magic != kLbVertexRulesMagic || version != kLbVertexRulesVersion || out->outer > kLbMaxOuterValues || count == 0 || count > steps.size())
        {
            return Result::InvalidArgument;
        }
        for (auto i = 0u; i < count; ++i)
        {
            const auto step = word(bytes, size), length = word(bytes, size);
            if (length == 0 || length > size || step >= steps.size() || (i != 0 && step <= out->rules.back().step) ||
                (steps[step].operation != geometry_plan::Operation::Modifier && steps[step].operation != geometry_plan::Operation::Sweep))
            {
                return Result::InvalidArgument;
            }
            auto rule = point_rule::load(bytes, length, point_rule::Reads::Rows);
            bytes += length;
            size -= length;
            if (!rule)
            {
                return Result::InvalidArgument;
            }
            const auto inputs = point_rule::rowInputs(*rule);
            if (inputs.outer > out->outer)
            {
                return Result::InvalidArgument;
            }
            changed[step].varies = inputs.writes;
            changed[step].rowColumns = inputs.reads;
            out->rules.push_back({step, std::move(rule)});
        }
        if (size != 0)
        {
            return Result::InvalidArgument;
        }
        steps = std::move(changed);
        rules.impl_ = std::move(out);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

bool Rules::empty() const noexcept { return !impl_; }

std::uint32_t Rules::outerValues() const noexcept { return impl_ ? impl_->outer : 0; }

Result Rules::run(geometry_plan::Instance& model, const float* outer) noexcept
{
    if (!impl_)
    {
        return Result::Ok;
    }
    try
    {
        for (const auto& of : impl_->rules)
        {
            const auto rows = model.rows(of.step);
            if (rows.count == 0)
            {
                continue; // the step is off, or the result does not need it
            }
            impl_->values.resize(std::max(impl_->values.size(), std::size_t{rows.count} * 16));
            if (!point_rule::runRows(*of.rule, rows.values, rows.count, outer, impl_->values.data()))
            {
                return Result::InvalidBinary;
            }
            const auto status = model.setRowValues(of.step, impl_->values.data(), rows.count);
            if (status != Result::Ok)
            {
                return status;
            }
        }
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

}
