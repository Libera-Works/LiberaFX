#include "LbGlobalGameIoInternal.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <algorithm>
#include <new>
#include <utility>

namespace liberafx {

void NamedIo::ImplDelete::operator()(Impl* value) const noexcept
{
    static_assert(sizeof(ImplPtr) == sizeof(Impl*)); // no byte for an effect without globals
    if (value && value->global) delete static_cast<GlobalImpl*>(value);
    else delete value;
}
NamedIo::NamedIo(ImplPtr impl) noexcept : impl_(std::move(impl)) {}
NamedIo::~NamedIo()
{
    if (impl_->observerAttached)
    {
        (void)impl_->instance.setSignalObserver(nullptr, nullptr);
    }
}

auto NamedIo::Impl::addPort(const NamedIoPort& source) -> Result
{
    auto length = std::size_t{};
    if (!named_io_detail::validName(source.name, length))
    {
        return Result::InvalidArgument;
    }
    auto name = std::string(source.name, length);
    // #196: a signal value follows its signal (Input Property after Input Signal, Output Property after Output
    // Signal) with the same name.
    if (source.signalValue &&
        (ports.empty() || ports.back().name != name || ports.back().signalValue ||
         (source.kind == NamedIoKind::InputProperty ? ports.back().kind != NamedIoKind::InputSignal
          : source.kind == NamedIoKind::OutputProperty ? ports.back().kind != NamedIoKind::OutputSignal : true)))
    {
        return Result::InvalidArgument;
    }
    // #290: a position follows its Output Signal, or that Signal's value.
    if (source.signalPosition &&
        (source.signalPosition > 2 || source.signalValue || source.kind != NamedIoKind::OutputProperty || source.width != 3 ||
         !source.isWorld || ports.empty() || ports.back().name != name || ports.back().signalPosition ||
         (ports.back().kind != NamedIoKind::OutputSignal &&
          !(ports.back().kind == NamedIoKind::OutputProperty && ports.back().signalValue))))
    {
        return Result::InvalidArgument;
    }
    for (const auto& existing : ports)
    {
        if (existing.name == name && existing.kind != NamedIoKind::OwnerMatrix &&
            source.kind != NamedIoKind::OwnerMatrix && source.kind != NamedIoKind::PostProcess &&
            !(source.signalValue && &existing == &ports.back()) && !source.signalPosition)
        {
            return Result::InvalidArgument;
        }
    }
    auto property = source.kind == NamedIoKind::InputProperty ||
                    source.kind == NamedIoKind::OutputProperty ||
                    source.kind == NamedIoKind::OwnerMatrix ||
                    source.kind == NamedIoKind::PostProcess;
    auto signal = source.kind == NamedIoKind::InputSignal ||
                  source.kind == NamedIoKind::OutputSignal;
    auto matrix = source.width == 16;
    auto nodeCount = static_cast<unsigned>(source.nodeCount == 0 ? 1 : source.nodeCount);
    if ((!property && !signal) ||
        (signal && (source.width || source.isColor || nodeCount != 1)) ||
        ((source.kind == NamedIoKind::OwnerMatrix || source.kind == NamedIoKind::PostProcess) &&
         (!matrix || source.isColor)) ||
        (property && ((!matrix && (source.width < 1 || source.width > 4 ||
                                    (source.isColor && source.width != 4))) ||
                      (matrix && (source.isColor || nodeCount != 4)) ||
                      (!matrix && nodeCount != 1))) ||
        (source.isWorld && (signal || source.kind == NamedIoKind::OwnerMatrix ||
                            source.kind == NamedIoKind::PostProcess || source.isColor ||
                            (source.width != 3 && !matrix))))
    {
        return Result::InvalidArgument;
    }

    auto port = named_io_detail::Port{};
    port.name = std::move(name);
    port.kind = source.kind;
    if (port.kind == NamedIoKind::OutputProperty && !source.signalValue && !source.signalPosition)
    {
        port.postProcess = static_cast<std::int8_t>(post_process::propertyIndex(port.name.c_str()));
        if (port.postProcess >= 0 && source.width != post_process::propertyWidth(port.postProcess)) return Result::InvalidArgument;
    }
    std::memcpy(port.nodeId.data(), source.nodeId, 16);
    port.nodeIds[0] = port.nodeId;
    for (auto row = 1u; row < nodeCount; ++row)
    {
        std::memcpy(port.nodeIds[row].data(), source.additionalNodeIds[row - 1], 16);
    }
    port.width = source.width;
    port.isColor = source.isColor;
    port.isWorld = source.isWorld;
    port.signalValue = source.signalValue;
    port.signalPosition = source.signalPosition;
    port.nodeCount = static_cast<std::uint8_t>(nodeCount);

    auto status = Result::Ok;
    if (source.kind == NamedIoKind::InputProperty || source.kind == NamedIoKind::OwnerMatrix)
    {
        auto rowWidth = matrix ? 4u : source.width;
        for (auto row = 0u; row < nodeCount; ++row)
        {
            for (auto lane = 0u; lane < rowWidth; ++lane)
            {
                auto index = row * rowWidth + lane;
                status = instance.bindParameter(port.nodeIds[row].data(), 0,
                    static_cast<std::uint8_t>(lane), port.parameters[index]);
                if (status != Result::Ok)
                {
                    return status;
                }
                auto current = double{};
                status = instance.parameter(port.parameters[index], current);
                if (status == Result::Ok)
                {
                    status = instance.setUnconnectedParameter(port.nodeIds[row].data(), 0,
                        static_cast<std::uint8_t>(lane), current);
                }
                if (status != Result::Ok)
                {
                    return status;
                }
            }
            // #196: a signal's value is also written straight into the node's evaluated value at each firing.
            if (port.signalValue)
            {
                status = instance.bindValue(port.nodeIds[row].data(), port.values[row]);
                if (status != Result::Ok)
                {
                    return status;
                }
            }
        }
    }
    else if (source.kind == NamedIoKind::OutputProperty || source.kind == NamedIoKind::PostProcess)
    {
        auto rowWidth = matrix ? 4u : source.width;
        for (auto row = 0u; row < nodeCount; ++row)
        {
            status = instance.bindValue(port.nodeIds[row].data(), port.values[row]);
            if (status != Result::Ok)
            {
                return status;
            }
            if (port.values[row].componentCount != rowWidth)
            {
                return Result::InvalidValueType;
            }
        }
    }
    else
    {
        status = instance.bindSignal(source.nodeId, port.signal);
        if (status != Result::Ok)
        {
            return status;
        }
    }
    ports.push_back(std::move(port));
    return Result::Ok;
}

auto NamedIo::create(Instance& instance, const NamedIoPort* ports, std::size_t count,
                     std::size_t eventCapacity, std::unique_ptr<NamedIo>& out,
                     const NamedIoIdentity& identity) noexcept -> Result
{
    out.reset();
    try
    {
        auto impl = ImplPtr(new Impl(instance));
        impl->identity = identity;
        return createInto(std::move(impl), ports, count, eventCapacity, out);
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (...)
    {
        return Result::InvalidArgument;
    }
}

auto NamedIo::attachObserver(Impl& impl) noexcept -> Result
{
    return impl.instance.setSignalObserver(impl.global ? &NamedIo::observeGlobalSignal : &NamedIo::observeSignal, &impl);
}

auto NamedIo::createInto(ImplPtr impl, const NamedIoPort* ports, std::size_t count, std::size_t eventCapacity,
                         std::unique_ptr<NamedIo>& out) -> Result
{
    if ((count && !ports) || count > 256 || !eventCapacity || eventCapacity > 8192)
    {
        return Result::InvalidArgument;
    }
    {
        auto& instance = impl->instance;
        impl->ports.reserve(count);
        for (auto i = std::size_t{}; i < count; ++i)
        {
            auto result = impl->addPort(ports[i]);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        auto outputCount = std::size_t{};
        auto ownerMatrixCount = std::size_t{};
        for (const auto& port : impl->ports)
        {
            if (port.kind == NamedIoKind::OutputProperty && !port.signalValue && !port.signalPosition)
            {
                ++outputCount;
            }
            if (port.kind == NamedIoKind::OwnerMatrix)
            {
                ++ownerMatrixCount;
            }
        }
        if (outputCount > eventCapacity || ownerMatrixCount > 1)
        {
            return Result::InvalidArgument;
        }
        // #153: only output signals and output properties queue events; an effect without them keeps no ring
        // (eventCapacity events of 160 bytes, 20 KiB a prepared host by default).
        const auto outputs = std::any_of(impl->ports.begin(), impl->ports.end(), [](const auto& port) {
            return port.kind == NamedIoKind::OutputProperty || port.kind == NamedIoKind::OutputSignal;
        });
        impl->events.resize(outputs ? eventCapacity : 0, std::any_of(impl->ports.begin(), impl->ports.end(), [](const auto& port) {
            return port.kind == NamedIoKind::OutputProperty && port.signalValue && port.width == 16;
        }));
        out.reset(new NamedIo(std::move(impl)));
        auto result = attachObserver(*out->impl_);
        if (result != Result::Ok)
        {
            out.reset();
            return result;
        }
        out->impl_->observerAttached = true;
        return Result::Ok;
    }
}
auto NamedIo::resetBindings() noexcept -> Result
{
    auto& value=*impl_;
    if (value.executing || value.dispatching) return Result::Busy;
    for (auto& port : value.ports) {
        port.previous={}; port.published=false; port.hasStart=port.fromGame=false; port.editedLanes=0;
        const auto width=port.width==16 ? 4u : port.width;
        auto status=Result::Ok;
        if (port.kind==NamedIoKind::InputProperty || port.kind==NamedIoKind::OwnerMatrix) {
            for (auto row=0u;row<port.nodeCount && status==Result::Ok;++row) {
                for (auto lane=0u;lane<width && status==Result::Ok;++lane)
                    status=value.instance.bindParameter(port.nodeIds[row].data(),0,static_cast<std::uint8_t>(lane),port.parameters[row*width+lane]);
                if (status==Result::Ok && port.signalValue) status=value.instance.bindValue(port.nodeIds[row].data(),port.values[row]);
            }
        } else if (port.kind==NamedIoKind::OutputProperty || port.kind==NamedIoKind::PostProcess) {
            for (auto row=0u;row<port.nodeCount && status==Result::Ok;++row)
                status=value.instance.bindValue(port.nodeIds[row].data(),port.values[row]);
        } else status=value.instance.bindSignal(port.nodeId.data(),port.signal);
        if (status!=Result::Ok) return status;
    }
    value.events.clear();
    for (auto& port : value.ports) port.sent=0;
    value.started=false; value.instructionBudget=10000;
    if (value.global) static_cast<GlobalImpl&>(value).reset();
    const auto status=attachObserver(value);
    if (status==Result::Ok) value.observerAttached=true;
    return status;
}

}
