#include "LbNamedIoInternal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace liberafx {

auto NamedIo::Impl::setParameters(const ParameterHandle* parameters, const double* values,
                                  std::size_t width) noexcept -> Result
{
    auto previousValues = std::array<double, 16>{};
    for (auto lane = std::size_t{}; lane < width; ++lane)
    {
        auto result = instance.parameter(parameters[lane], previousValues[lane]);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    for (auto lane = std::size_t{}; lane < width; ++lane)
    {
        auto result = instance.setParameter(parameters[lane], values[lane]);
        if (result != Result::Ok)
        {
            for (auto previous = std::size_t{}; previous < lane; ++previous)
            {
                (void)instance.setParameter(parameters[previous], previousValues[previous]);
            }
            return result;
        }
    }
    return Result::Ok;
}

auto NamedIo::postProcessScreens(double* out, std::uint8_t (*nodes)[16], std::size_t capacity, std::size_t& count) const noexcept -> Result
{
    count = 0;
    const named_io_detail::Port* values = nullptr;
    for (const auto& port : impl_->ports)
    {
        if (port.kind != NamedIoKind::PostProcess) continue;
        if (!values)
        {
            values = &port;
            continue;
        }
        if (nodes && count < capacity) std::memcpy(nodes[count], values->nodeId.data(), 16);
        if (out && count < capacity)
        {
            auto lanes = std::array<double, 16>{};
            for (const auto* item : {values, &port})
            {
                const auto result = impl_->readOutputValues(*item, lanes);
                if (result != Result::Ok) return result;
                std::memcpy(out + count * 32 + (item == values ? 0 : 16), lanes.data(), sizeof(lanes));
            }
        }
        ++count;
        values = nullptr;
    }
    return values ? Result::InvalidBinary : Result::Ok;
}

auto NamedIo::postProcessProperty(std::size_t& next, std::size_t& property, double values[4]) const noexcept -> Result
{
    for (; next < impl_->ports.size(); ++next)
    {
        const auto& port = impl_->ports[next];
        if (port.postProcess < 0) continue;
        auto read = std::array<double, 16>{};
        const auto result = impl_->readProperty(port, read);
        if (result != Result::Ok) return result;
        std::copy_n(read.data(), 4, values);
        property = static_cast<std::size_t>(port.postProcess);
        ++next;
        return Result::Ok;
    }
    return Result::NodeNotFound;
}

auto NamedIo::Impl::readOutputValues(const named_io_detail::Port& port,
                                     std::array<double, 16>& values) noexcept -> Result
{
    auto rowWidth = port.width == 16 ? 4u : port.width;
    for (auto row = 0u; row < port.nodeCount; ++row)
    {
        auto result = instance.value(port.values[row], values.data() + row * rowWidth);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    return Result::Ok;
}

auto NamedIo::Impl::outputChanged(const named_io_detail::Port& port,
                                  const std::array<double, 16>& values) const noexcept -> bool
{
    if (!port.published)
    {
        return true;
    }
    for (auto lane = 0u; lane < port.width; ++lane)
    {
        if (values[lane] != port.previous[lane])
        {
            return true;
        }
    }
    return false;
}

auto NamedIo::Impl::publishProperties() noexcept -> Result
{
    if (silent) return Result::Ok;
    auto pending = std::size_t{};
    for (const auto& port : ports)
    {
        if (port.kind != NamedIoKind::OutputProperty || port.signalValue || port.signalPosition || port.postProcess >= 0)
        {
            continue;
        }
        auto values = std::array<double, 16>{};
        auto result = readOutputValues(port, values);
        if (result != Result::Ok)
        {
            return result;
        }
        if (outputChanged(port, values))
        {
            ++pending;
        }
    }
    if (!room(pending))
    {
        return Result::QueueRejected;
    }
    for (auto index = std::size_t{}; index < ports.size(); ++index)
    {
        auto& port = ports[index];
        if (port.kind != NamedIoKind::OutputProperty || port.signalValue || port.signalPosition || port.postProcess >= 0)
        {
            continue;
        }
        auto values = std::array<double, 16>{};
        auto result = readOutputValues(port, values);
        if (result != Result::Ok)
        {
            return result;
        }
        if (outputChanged(port, values))
        {
            append(index, values.data());
            port.previous = values;
            port.published = true;
        }
    }
    return Result::Ok;
}

auto NamedIo::setProperty(const char* name, const double* values, std::size_t width) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto port = impl_->find(name, NamedIoKind::InputProperty);
    if (!port) return Result::NodeNotFound;
    const auto result = impl_->writeProperty(*port, values, width);
    port->fromGame = port->fromGame || result == Result::Ok;
    return result;
}

auto NamedIo::Impl::writeProperty(named_io_detail::Port& port, const double* values,
                                  std::size_t width) noexcept -> Result
{
    if (!values || width != port.width)
    {
        return Result::InvalidValueType;
    }
    for (auto lane = std::size_t{}; lane < width; ++lane)
    {
        if (!std::isfinite(values[lane]))
        {
            return Result::NonFinite;
        }
    }
    if (!port.isWorld)
    {
        return setParameters(port.parameters.data(), values, width);
    }
    auto absolute = std::array<double, 16>{};
    std::copy_n(values, width, absolute.data());
    auto relative = absolute;
    named_io_detail::shiftWorld(relative.data(), width, origin.data(), -1.0);
    const auto result = setParameters(port.parameters.data(), relative.data(), width);
    if (result == Result::Ok)
    {
        port.previous = absolute;
        port.published = true;
    }
    return result;
}

auto NamedIo::Impl::readProperty(const named_io_detail::Port& port, std::array<double, 16>& values) noexcept -> Result
{
    if (port.kind == NamedIoKind::OutputProperty)
    {
        if (!started)
        {
            return Result::NotReady;
        }
        const auto result = readOutputValues(port, values);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    else if (port.published)
    {
        values = port.previous;
        return Result::Ok;
    }
    else
    {
        for (auto lane = 0u; lane < port.width; ++lane)
        {
            const auto result = instance.parameter(port.parameters[lane], values[lane]);
            if (result != Result::Ok)
            {
                return result;
            }
        }
    }
    if (port.isWorld)
    {
        named_io_detail::shiftWorld(values.data(), port.width, origin.data(), 1.0);
    }
    return Result::Ok;
}

auto NamedIo::property(const char* name, double values[16], std::uint8_t& width) const noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto port = impl_->find(name, NamedIoKind::InputProperty);
    if (!port)
    {
        port = impl_->find(name, NamedIoKind::OutputProperty);
    }
    if (!port)
    {
        return Result::NodeNotFound;
    }
    auto read = std::array<double, 16>{};
    const auto result = impl_->readProperty(*port, read);
    if (result == Result::Ok)
    {
        std::copy_n(read.data(), port->width, values);
        width = port->width;
    }
    return result;
}

auto NamedIo::clearProperty(const char* name, const Program& program) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto port = impl_->find(name, NamedIoKind::InputProperty);
    if (!port)
    {
        return Result::NodeNotFound;
    }
    auto values = std::array<double, 16>{};
    std::copy_n(port->start.data(), port->start.size(), values.data());
    const auto rowWidth = port->width == 16 ? 4u : port->width;
    for (auto lane = 0u; lane < port->width && !port->hasStart; ++lane)
    {
        if (port->editedLanes >> lane & 1u)
        {
            values[lane] = port->edited[lane];
            continue;
        }
        const auto result = Instance::defaultParameter(program, port->nodeIds[lane / rowWidth].data(), 0,
                                                       static_cast<std::uint8_t>(lane % rowWidth), values[lane]);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    const auto result = impl_->setParameters(port->parameters.data(), values.data(), port->width);
    if (result == Result::Ok)
    {
        port->published = false;
        port->fromGame = false;
    }
    return result;
}

auto NamedIo::setStartProperty(const char* name, const double* values, std::size_t width, const Program& program) noexcept
    -> Result
{
    if (impl_->executing) return Result::Busy;
    auto port = impl_->find(name, NamedIoKind::InputProperty);
    if (!port) return Result::NodeNotFound;
    if (port->isWorld || port->width > port->start.size() || (values && width != port->width)) return Result::InvalidValueType;
    for (auto lane = std::size_t{}; values && lane < width; ++lane)
        if (!std::isfinite(values[lane]) || !std::isfinite(static_cast<float>(values[lane]))) return Result::NonFinite;
    port->hasStart = values != nullptr;
    if (values) std::copy_n(values, width, port->start.data());
    return port->fromGame ? Result::Ok : clearProperty(name, program);
}

void NamedIo::editProperty(const std::uint8_t nodeId[16], std::uint8_t component, double value, const Program& program) noexcept
{
    for (auto& port : impl_->ports)
    {
        if (port.kind != NamedIoKind::InputProperty) continue;
        const auto rowWidth = port.width == 16 ? 4u : port.width;
        for (auto row = 0u; row < port.nodeCount && component < rowWidth; ++row)
        {
            if (std::memcmp(port.nodeIds[row].data(), nodeId, 16) != 0) continue;
            const auto lane = row * rowWidth + component;
            port.edited[lane] = value;
            port.editedLanes = static_cast<std::uint16_t>(port.editedLanes | 1u << lane);
            if (port.hasStart && !port.fromGame) (void)clearProperty(port.name.c_str(), program);
            return;
        }
    }
}

// #196: the firing's value goes to the parameters (it stays the value until the next firing) and straight into the
// node's evaluated value, so what the signal starts now (a Spawn Input capture, an output signal) reads it.
auto NamedIo::Impl::writeSignalValue(named_io_detail::Port& port, const double* values,
                                     std::size_t width) noexcept -> Result
{
    if (!values || width != port.width)
    {
        return Result::InvalidValueType;
    }
    for (auto lane = std::size_t{}; lane < width; ++lane)
    {
        if (!std::isfinite(values[lane]))
        {
            return Result::NonFinite;
        }
    }
    auto relative = std::array<double, 16>{};
    std::copy_n(values, width, relative.data());
    if (port.isWorld) named_io_detail::shiftWorld(relative.data(), width, origin.data(), -1.0);
    auto result = setParameters(port.parameters.data(), relative.data(), width);
    const auto rowWidth = width == 16 ? 4u : static_cast<unsigned>(width);
    for (auto row = 0u; row < port.nodeCount && result == Result::Ok; ++row)
    {
        result = instance.overrideValue(port.values[row], relative.data() + row * rowWidth);
    }
    return result;
}

auto NamedIo::setSignalValue(const char* name, const double* values, std::size_t width) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto signal = impl_->find(name, NamedIoKind::InputSignal);
    if (!signal)
    {
        return Result::NodeNotFound;
    }
    auto value = impl_->signalValueOf(static_cast<std::size_t>(signal - impl_->ports.data()));
    return value ? impl_->writeSignalValue(*value, values, width) : Result::InvalidValueType;
}

auto NamedIo::checkSignal(const char* name, const double* values, std::size_t width) const noexcept -> Result
{
    auto signal = impl_->find(name, NamedIoKind::InputSignal);
    if (!signal)
    {
        return Result::NodeNotFound;
    }
    const auto index = static_cast<std::size_t>(signal - impl_->ports.data());
    const auto* value = index + 1 < impl_->ports.size() && impl_->ports[index + 1].signalValue
        ? &impl_->ports[index + 1] : nullptr;
    if (!value)
    {
        return values || width ? Result::InvalidValueType : Result::Ok;
    }
    if (!values || width != value->width)
    {
        return Result::InvalidValueType;
    }
    for (auto lane = std::size_t{}; lane < width; ++lane)
    {
        if (!std::isfinite(values[lane]) || !std::isfinite(static_cast<float>(values[lane])))
        {
            return Result::NonFinite;
        }
    }
    return Result::Ok;
}

auto NamedIo::setOrigin(const double origin[3]) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    if (!origin || !std::isfinite(origin[0]) || !std::isfinite(origin[1]) || !std::isfinite(origin[2]))
    {
        return Result::NonFinite;
    }
    std::copy_n(origin, 3, impl_->origin.data());
    // #290: a World value the game set before the origin was known is stored relative to the old one.
    for (auto& port : impl_->ports)
    {
        if (port.kind != NamedIoKind::InputProperty || !port.isWorld || !port.published)
        {
            continue;
        }
        const auto absolute = port.previous;
        const auto result = impl_->writeProperty(port, absolute.data(), port.width);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    return Result::Ok;
}

auto NamedIo::setOwnerMatrix(const double* values, std::size_t width) noexcept -> Result
{
    if (impl_->executing)
    {
        return Result::Busy;
    }
    auto port = static_cast<named_io_detail::Port*>(nullptr);
    for (auto& candidate : impl_->ports)
    {
        if (candidate.kind == NamedIoKind::OwnerMatrix)
        {
            port = &candidate;
            break;
        }
    }
    if (!port)
    {
        return Result::NodeNotFound;
    }
    if (!values || (width != 12 && width != 16))
    {
        return Result::InvalidValueType;
    }
    for (auto lane = std::size_t{}; lane < width; ++lane)
    {
        if (!std::isfinite(values[lane]))
        {
            return Result::NonFinite;
        }
    }
    // #144 stage 5: the owner is a 3x4 world transform; the origin leaves its translation in double.
    auto relative = std::array<double, 16>{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    std::copy_n(values, width, relative.data());
    if (!impl_->ownerPlace)
    {
        port->previous = relative;
        port->published = true;
    }
    named_io_detail::shiftWorld(relative.data(), 16, impl_->origin.data(), -1.0);
    return impl_->setParameters(port->parameters.data(), relative.data(), 16);
}

auto NamedIo::publishProperties() noexcept -> Result
{
    return impl_->executing ? Result::Busy : impl_->publishProperties();
}

}
