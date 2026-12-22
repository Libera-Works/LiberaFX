#include "LbNamedIoInternal.h"

#include <algorithm>

namespace liberafx {

auto NamedIo::Impl::readSignalOutput(const named_io_detail::Port& port, std::array<double, 16>& values) noexcept -> Result
{
    const auto result = readOutputValues(port, values);
    const auto rowWidth = port.width == 16 ? 4u : port.width;
    for (auto item = std::size_t{}; item < travellingCount; ++item)
    {
        for (auto row = 0u; row < port.nodeCount; ++row)
        {
            if (std::memcmp(port.nodeIds[row].data(), travelling[item].nodeId, 16) == 0)
            {
                std::copy_n(travelling[item].values, rowWidth, values.data() + row * rowWidth);
            }
        }
    }
    return result;
}

void NamedIo::setTravelling(const NamedIoTravel* values, std::size_t count) noexcept
{
    impl_->travelling = values;
    impl_->travellingCount = count;
}

auto NamedIo::observeSignal(void* context, const std::uint8_t nodeId[16]) noexcept -> Result
{
    auto& impl = *static_cast<Impl*>(context);
    for (const auto& port : impl.ports)
    {
        if (port.kind == NamedIoKind::InputSignal &&
            std::memcmp(port.nodeId.data(), nodeId, 16) == 0)
        {
            return Result::Ok;
        }
    }
    for (auto index = std::size_t{}; index < impl.ports.size(); ++index)
    {
        const auto& port = impl.ports[index];
        if (port.kind != NamedIoKind::OutputSignal ||
            std::memcmp(port.nodeId.data(), nodeId, 16) != 0)
        {
            continue;
        }
        if (!impl.room())
        {
            return Result::QueueRejected;
        }
        // #196: an output signal with a value carries the value its Value pin has now.
        if (const auto* value = impl.signalValueOf(index))
        {
            auto values = std::array<double, 16>{};
            const auto result = impl.readSignalOutput(*value, values);
            if (result != Result::Ok)
            {
                return result;
            }
            impl.append(index, values.data(), value);
            break;
        }
        impl.append(index, nullptr);
        break;
    }
    return Result::Ok;
}

auto NamedIo::emitSignal(const char* name) noexcept -> Result
{
    if (!impl_->dispatching)
    {
        return Result::Busy;
    }
    auto port = impl_->find(name, NamedIoKind::OutputSignal);
    if (!port)
    {
        return Result::NodeNotFound;
    }
    if (!impl_->room())
    {
        return Result::QueueRejected;
    }
    auto index = static_cast<std::size_t>(port - impl_->ports.data());
    if (const auto* value = impl_->signalValueOf(index))
    {
        auto values = std::array<double, 16>{};
        const auto result = impl_->readSignalOutput(*value, values);
        if (result != Result::Ok)
        {
            return result;
        }
        impl_->append(index, values.data(), value);
        return Result::Ok;
    }
    impl_->append(index, nullptr);
    return Result::Ok;
}

auto NamedIo::popEvent(NamedIoEvent& out) noexcept -> bool
{
    if (impl_->executing || !impl_->count)
    {
        return false;
    }
    out = impl_->events[impl_->head];
    impl_->head = (impl_->head + 1) % impl_->events.size();
    --impl_->count;
    return true;
}

void NamedIo::growEvents() noexcept { impl_->growing = true; }

auto NamedIo::queuedEvents() const noexcept -> std::size_t { return impl_->count; }

auto NamedIo::peekEvent(NamedIoEvent& out) const noexcept -> bool
{
    if (impl_->executing || !impl_->count)
    {
        return false;
    }
    out = impl_->events[impl_->head];
    return true;
}

auto NamedIo::portName(std::size_t index) const noexcept -> const char*
{
    return index < impl_->ports.size() ? impl_->ports[index].name.c_str() : nullptr;
}

}
