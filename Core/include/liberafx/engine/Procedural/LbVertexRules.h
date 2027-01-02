#pragma once
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include <memory>

// The values of a model's modifiers that differ from vertex to vertex, because they come from attributes
// (docs/design/values-from-attributes.md). Each rule is a calculation in the format of a Point Attributes card (LFPA). It runs once for
// each different row of the attributes that it reads, not for each vertex.
namespace liberafx::vertex_rules {

// What follows the steps of a model in a package, as little-endian words: this magic, the version, the number of values from outside
// and of rules, then for each rule its step and its bytes, and the LFPA binary.
inline constexpr std::uint32_t kLbVertexRulesMagic = 0x5647464cu; // LFGV
inline constexpr std::uint32_t kLbVertexRulesVersion = 1;

class LIBERA_RUNTIME_CORE_API Rules final {
public:
    Rules() noexcept;
    ~Rules();
    Rules(Rules&&) noexcept;
    Rules& operator=(Rules&&) noexcept;
    // Writes Step::varies and Step::rowColumns of each step that has a rule. On an error `rules` is unchanged.
    static Result read(const std::uint8_t* bytes, std::size_t size, std::vector<geometry_plan::Step>& steps, Rules& rules) noexcept;
    bool empty() const noexcept;
    std::uint32_t outerValues() const noexcept;
    // Gives the model the values for these values from outside, four floats each. Takes memory the first time only.
    Result run(geometry_plan::Instance& model, const float* outer) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
