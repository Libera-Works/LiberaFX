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

auto NamedIo::Impl::placeOf(std::size_t index, double out[3]) noexcept -> Result
{
    auto at = index + 1;
    if (at < ports.size() && ports[at].signalValue)
    {
        ++at;
    }
    if (at < ports.size() && ports[at].signalPosition)
    {
        const auto& port = ports[at];
        const double* relative = nullptr;
        for (auto item = std::size_t{}; item < travellingCount && !relative; ++item)
        {
            if (std::memcmp(port.nodeIds[0].data(), travelling[item].nodeId, 16) == 0)
            {
                relative = travelling[item].values;
            }
        }
        auto values = std::array<double, 16>{};
        if (!relative && port.signalPosition == 1)
        {
            if (const auto result = readOutputValues(port, values); result != Result::Ok)
            {
                return result;
            }
            relative = values.data();
        }
        if (relative)
        {
            std::copy_n(relative, 3, out);
            named_io_detail::shiftWorld(out, 3, origin.data(), 1.0);
            return Result::Ok;
        }
    }
    const double* owner = ownerPlace;
    for (auto port = ports.begin(); port != ports.end() && !owner; ++port)
    {
        if (port->kind == NamedIoKind::OwnerMatrix && port->published)
        {
            owner = port->previous.data();
        }
    }
    for (auto axis = 0u; axis < 3; ++axis)
    {
        out[axis] = owner ? owner[axis * 4 + 3] : origin[axis];
    }
    return Result::Ok;
}

void NamedIo::setOwnerPlace(const double* ownerMatrix) noexcept
{
    impl_->ownerPlace = ownerMatrix;
}

void NamedIo::setTravelling(const NamedIoTravel* values, std::size_t count) noexcept
{
    impl_->travelling = values;
    impl_->travellingCount = static_cast<std::uint32_t>(count);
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
        double place[3]{};
        if (const auto placed = impl.placeOf(index, place); placed != Result::Ok)
        {
            return placed;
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
            impl.append(index, values.data(), value, place);
            break;
        }
        impl.append(index, nullptr, nullptr, place);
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
    double place[3]{};
    if (const auto placed = impl_->placeOf(index, place); placed != Result::Ok)
    {
        return placed;
    }
    if (const auto* value = impl_->signalValueOf(index))
    {
        auto values = std::array<double, 16>{};
        const auto result = impl_->readSignalOutput(*value, values);
        if (result != Result::Ok)
        {
            return result;
        }
        impl_->append(index, values.data(), value, place);
        return Result::Ok;
    }
    impl_->append(index, nullptr, nullptr, place);
    return Result::Ok;
}

auto NamedIo::popEvent(NamedIoEvent& out) noexcept -> bool
{
    if (impl_->executing || impl_->events.empty())
    {
        return false;
    }
    impl_->events.front(out);
    impl_->events.pop();
    return true;
}

void NamedIo::growEvents() noexcept { impl_->growing = true; }

void NamedIo::setSilent(bool silent) noexcept { impl_->silent = silent; }

auto NamedIo::queuedEvents() const noexcept -> std::size_t { return impl_->events.count(); }

auto NamedIo::peekEvent(NamedIoEvent& out) const noexcept -> bool
{
    if (impl_->executing || impl_->events.empty())
    {
        return false;
    }
    impl_->events.front(out);
    return true;
}

auto NamedIo::portName(std::size_t index) const noexcept -> const char*
{
    return index < impl_->ports.size() ? impl_->ports[index].name.c_str() : nullptr;
}

}
