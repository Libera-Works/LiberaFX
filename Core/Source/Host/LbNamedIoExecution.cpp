#include "LbNamedIoInternal.h"

namespace liberafx {

auto NamedIo::start(double time, const std::uint8_t* onStartNodeId,
                    std::size_t instructionBudget) noexcept -> Result
{
    return startInternal(time, onStartNodeId, instructionBudget, nullptr, nullptr);
}

auto NamedIo::startCaptured(double time, const std::uint8_t* onStartNodeId,
                            std::size_t instructionBudget, const std::uint8_t lifeNodeId[16],
                            Lifetime& lifetime) noexcept -> Result
{
    if (!lifeNodeId || impl_->started)
    {
        return Result::InvalidArgument;
    }
    return startInternal(time, onStartNodeId, instructionBudget, lifeNodeId, &lifetime);
}

auto NamedIo::startInternal(double time, const std::uint8_t* onStartNodeId,
                            std::size_t instructionBudget, const std::uint8_t* lifeNodeId,
                            Lifetime* lifetime) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (impl_->started)
    {
        return Result::Ok;
    }
    if (onStartNodeId && !instructionBudget)
    {
        return Result::InvalidArgument;
    }
    auto entry = SignalHandle{};
    if (onStartNodeId)
    {
        auto status = impl_->instance.bindSignal(onStartNodeId, entry);
        if (status != Result::Ok)
        {
            return status;
        }
    }
    auto life = ValueHandle{};
    if (lifeNodeId)
    {
        auto status = impl_->instance.bindValue(lifeNodeId, life);
        if (status != Result::Ok)
        {
            return status;
        }
        if (life.componentCount != 1)
        {
            return Result::InvalidValueType;
        }
    }
    auto scope = named_io_detail::ExecutionScope{impl_->executing};
    auto status = impl_->instance.updateAsync(time, named_io_detail::inlineJob, nullptr);
    if (status != Result::Ok)
    {
        return status;
    }
    status = impl_->instance.result();
    if (status != Result::Ok)
    {
        return status;
    }
    if (lifeNodeId)
    {
        auto value = std::array<double, 4>{};
        status = impl_->instance.value(life, value.data());
        if (status != Result::Ok)
        {
            return status;
        }
        status = Lifetime::finite(value[0], *lifetime);
        if (status != Result::Ok)
        {
            return status;
        }
    }
    status = impl_->publishProperties();
    if (status != Result::Ok)
    {
        return status;
    }

    // A partially traversed signal must not be replayed after an error.
    impl_->started = true;
    impl_->instructionBudget = instructionBudget ? instructionBudget : 10000;
    auto dispatch = named_io_detail::ExecutionScope{impl_->dispatching};
    status = impl_->instance.dispatchGeneratedSignals(impl_->instructionBudget);
    if (status != Result::Ok)
    {
        return status;
    }
    status = impl_->publishProperties();
    if (status != Result::Ok || !onStartNodeId)
    {
        return status;
    }
    status = impl_->instance.dispatchSignal(entry, time, instructionBudget);
    return status == Result::Ok ? impl_->publishProperties() : status;
}

auto NamedIo::update(double time) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!impl_->started)
    {
        return Result::NotReady;
    }
    auto scope = named_io_detail::ExecutionScope{impl_->executing};
    auto status = impl_->instance.updateAsync(time, named_io_detail::inlineJob, nullptr);
    if (status != Result::Ok)
    {
        return status;
    }
    status = impl_->instance.result();
    if (status != Result::Ok)
    {
        return status;
    }
    auto dispatch = named_io_detail::ExecutionScope{impl_->dispatching};
    status = impl_->instance.dispatchGeneratedSignals(impl_->instructionBudget);
    return status == Result::Ok ? impl_->publishProperties() : status;
}

auto NamedIo::fireSignal(NameId name, double time,
                         std::size_t instructionBudget) noexcept -> Result
{
    return fireSignal(name, nullptr, 0, time, instructionBudget);
}

auto NamedIo::fireSignal(NameId name, const double* values, std::size_t width, double time,
                         std::size_t instructionBudget) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!impl_->started)
    {
        return Result::NotReady;
    }
    auto port = impl_->find(name, NamedIoKind::InputSignal);
    if (!port)
    {
        return Result::NodeNotFound;
    }
    return firePort(static_cast<std::size_t>(port - impl_->ports.data()), values, width, time, instructionBudget);
}

// The port is an Input Signal of a facade that has started and is not executing.
auto NamedIo::firePort(std::size_t index, const double* values, std::size_t width, double time,
                       std::size_t instructionBudget) noexcept -> Result
{
    // #196: a valued signal needs exactly its value; a signal without one takes none.
    auto value = impl_->signalValueOf(index);
    if (value)
    {
        auto status = impl_->writeSignalValue(*value, values, width);
        if (status != Result::Ok)
        {
            return status;
        }
    }
    else if (values || width)
    {
        return Result::InvalidValueType;
    }
    auto scope = named_io_detail::ExecutionScope{impl_->executing};
    auto dispatch = named_io_detail::ExecutionScope{impl_->dispatching};
    auto status = impl_->instance.dispatchSignal(impl_->ports[index].signal, time, instructionBudget);
    return status == Result::Ok ? impl_->publishProperties() : status;
}

auto NamedIo::signalsPending() const noexcept -> bool
{
    return impl_->started && impl_->instance.signalsPending();
}

auto NamedIo::continueSignals(std::size_t instructionBudget) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!signalsPending())
    {
        return Result::Ok;
    }
    auto scope = named_io_detail::ExecutionScope{impl_->executing};
    auto dispatch = named_io_detail::ExecutionScope{impl_->dispatching};
    auto status = impl_->instance.dispatchGeneratedSignals(instructionBudget);
    return status == Result::Ok ? impl_->publishProperties() : status;
}

auto NamedIo::fireLifecycleSignal(const SignalHandle& signal, double time,
                                 std::size_t instructionBudget) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!impl_->started)
    {
        return Result::NotReady;
    }
    auto scope = named_io_detail::ExecutionScope{impl_->executing};
    auto dispatch = named_io_detail::ExecutionScope{impl_->dispatching};
    auto status = impl_->instance.dispatchSignal(signal, time, instructionBudget);
    return status == Result::Ok ? impl_->publishProperties() : status;
}

auto NamedIo::fireDeferredSignal(double time,
                                std::size_t instructionBudget, bool drop) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!impl_->started)
    {
        return Result::NotReady;
    }
    auto scope = named_io_detail::ExecutionScope{impl_->executing};
    auto dispatch = named_io_detail::ExecutionScope{impl_->dispatching};
    auto status = impl_->instance.dispatchDeferredSignal(time, instructionBudget, drop);
    return status == Result::Ok ? impl_->publishProperties() : status;
}

}
