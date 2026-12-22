#include "liberafx/engine/Host/LbLifetime.h"
#include "../TestCheck.h"
#include <cmath>
#include <limits>

int main()
{
    auto lifetime = liberafx::Lifetime::infinite();
    auto sample = liberafx::LifetimeSample{};
    LIBERAFX_CHECK(lifetime.sample(12, sample) == liberafx::Result::Ok);
    LIBERAFX_CHECK(sample.age == 12 && std::isinf(sample.remaining) &&
           sample.normalizedAge == 0 && !sample.expired);
    LIBERAFX_CHECK(liberafx::Lifetime::finite(4, lifetime) == liberafx::Result::Ok);
    LIBERAFX_CHECK(lifetime.sample(1, sample) == liberafx::Result::Ok);
    LIBERAFX_CHECK(sample.age == 1 && sample.remaining == 3 && sample.normalizedAge == 0.25 && !sample.expired);
    LIBERAFX_CHECK(lifetime.sample(7, sample) == liberafx::Result::Ok);
    LIBERAFX_CHECK(sample.age == 4 && sample.remaining == 0 && sample.normalizedAge == 1 && sample.expired);
    LIBERAFX_CHECK(liberafx::Lifetime::finite(0, lifetime) == liberafx::Result::Ok);
    LIBERAFX_CHECK(lifetime.sample(0, sample) == liberafx::Result::Ok);
    LIBERAFX_CHECK(sample.age == 0 && sample.remaining == 0 && sample.normalizedAge == 1 && sample.expired);
    LIBERAFX_CHECK(liberafx::Lifetime::finite(-1, lifetime) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(liberafx::Lifetime::finite(std::numeric_limits<double>::infinity(), lifetime) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(liberafx::Lifetime::finite(std::numeric_limits<double>::quiet_NaN(), lifetime) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(lifetime.sample(-1, sample) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(lifetime.sample(std::numeric_limits<double>::infinity(), sample) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(lifetime.sample(std::numeric_limits<double>::quiet_NaN(), sample) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(sample.age == 0 && sample.remaining == 0 && sample.normalizedAge == 1 && sample.expired);
}
