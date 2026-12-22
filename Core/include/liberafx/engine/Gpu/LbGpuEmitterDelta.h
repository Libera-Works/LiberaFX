#pragma once

#include <array>
#include <cmath>

namespace liberafx::gpu {

// #182: the GPU Emitter Delta Matrix and Emitter Delta Position (uniforms 7-10 and 11, FieldMappings rows
// kLbGpuEmitterDeltaRow + 0..4), the change of the Emitter Matrix since the previous simulation step, as the CPU
// Emitter Input computes it (LbCpuParticleSimulation.cpp): delta = current x previous^-1, delta position =
// current translation - previous translation. The first step after a (re)start reads identity and zero; a previous
// matrix that cannot be inverted gives an identity delta matrix. Matrices are row-major affine; float in, double math.
inline constexpr std::array<float, 16> kLbGpuIdentityRows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct LbGpuEmitterDelta
{
    std::array<float, 16> previous = kLbGpuIdentityRows;
    bool hasPrevious = false;
    // Rows 0-3 the delta matrix, row 4 (delta position, 0).
    std::array<float, 20> rows{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0};

    void reset() noexcept { *this = LbGpuEmitterDelta{}; }

    // Advances to `current` (16 row-major floats): call once per simulation step, before the step's dispatch.
    void advance(const float* current) noexcept
    {
        auto delta = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto position = std::array<double, 3>{};
        if (hasPrevious)
        {
            auto inverse = std::array<double, 16>{};
            if (invertAffine(previous, inverse))
            {
                for (auto r = 0u; r < 4u; ++r)
                    for (auto c = 0u; c < 4u; ++c)
                    {
                        auto sum = 0.0;
                        for (auto k = 0u; k < 4u; ++k) sum += double(current[r * 4u + k]) * inverse[k * 4u + c];
                        delta[r * 4u + c] = sum;
                    }
            }
            for (auto lane = 0u; lane < 3u; ++lane) position[lane] = double(current[lane * 4u + 3u]) - double(previous[lane * 4u + 3u]);
        }
        for (auto lane = 0u; lane < 16u; ++lane)
        {
            rows[lane] = std::isfinite(delta[lane]) ? float(delta[lane]) : kLbGpuIdentityRows[lane];
            previous[lane] = current[lane];
        }
        for (auto lane = 0u; lane < 3u; ++lane) rows[16u + lane] = std::isfinite(position[lane]) ? float(position[lane]) : 0.0f;
        rows[19] = 0.0f;
        hasPrevious = true;
    }

    // The inverse of a row-major affine matrix (the bottom row is taken as 0, 0, 0, 1); false when singular.
    static bool invertAffine(const std::array<float, 16>& m, std::array<double, 16>& inverse) noexcept
    {
        const auto a = [&](unsigned r, unsigned c) { return double(m[r * 4u + c]); };
        const auto c00 = a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1);
        const auto c01 = a(1, 2) * a(2, 0) - a(1, 0) * a(2, 2);
        const auto c02 = a(1, 0) * a(2, 1) - a(1, 1) * a(2, 0);
        const auto det = a(0, 0) * c00 + a(0, 1) * c01 + a(0, 2) * c02;
        auto scale = 0.0;
        for (auto r = 0u; r < 3u; ++r)
            for (auto c = 0u; c < 3u; ++c) scale = std::fmax(scale, std::fabs(a(r, c)));
        if (!std::isfinite(det) || scale == 0.0 || std::fabs(det) <= 1e-12 * scale * scale * scale) return false;
        const auto inv = 1.0 / det;
        const auto linear = std::array<double, 9>{
            c00 * inv, (a(0, 2) * a(2, 1) - a(0, 1) * a(2, 2)) * inv, (a(0, 1) * a(1, 2) - a(0, 2) * a(1, 1)) * inv,
            c01 * inv, (a(0, 0) * a(2, 2) - a(0, 2) * a(2, 0)) * inv, (a(0, 2) * a(1, 0) - a(0, 0) * a(1, 2)) * inv,
            c02 * inv, (a(0, 1) * a(2, 0) - a(0, 0) * a(2, 1)) * inv, (a(0, 0) * a(1, 1) - a(0, 1) * a(1, 0)) * inv};
        inverse = {};
        for (auto r = 0u; r < 3u; ++r)
        {
            auto translated = 0.0;
            for (auto c = 0u; c < 3u; ++c)
            {
                inverse[r * 4u + c] = linear[r * 3u + c];
                translated -= linear[r * 3u + c] * a(c, 3);
            }
            inverse[r * 4u + 3u] = translated;
        }
        inverse[15] = 1.0;
        return true;
    }
};

} // namespace liberafx::gpu
