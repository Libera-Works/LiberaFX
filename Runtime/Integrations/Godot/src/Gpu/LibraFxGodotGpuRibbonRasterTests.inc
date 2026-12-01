// Included inside Impl after the real selected transaction. Source-only focused
// DEV checks; NEVER run as part of normal playback. Not executed for this change.
static auto ribbonPixelCount(const PackedByteArray& image) -> std::size_t
{
    auto count=std::size_t{};
    if (image.size()!=128*128*4)
    {
        return 0;
    }
    for (auto index=0;index<image.size();index+=4)
    {
        if (image[index]>8 || image[index+1]>8 || image[index+2]>8)
        {
            ++count;
        }
    }
    return count;
}

auto verifyRibbonRasterSelection(String& error) -> bool
{
    for (auto trail : {false,true})
    {
        for (auto planes : {1u,2u})
        {
            for (auto feature=0u;feature<3;++feature)
            {
                auto options=RibbonOptions{};
                options.planes=planes; options.trailPoints=trail?8u:0u;
                if (feature)
                {
                    options.keys={0,1,0,0,1.f/3,1.f/3,1,3,1,0,0,0,1.f/3,1.f/3,1,3};
                    options.widthScale=2;
                    options.waveEnabled=feature==2;
                    if (options.waveEnabled)
                    {
                        options.wave[0]=.5f; options.wave[1]=1; options.wave[2]=1;
                    }
                }
                const auto frozen=std::make_shared<const RibbonOptions>(options);
                auto selected=SelectedFrame{};
                if (createSelectedFixture(selected,error,false,true,trail)!=Result::Ok)
                {
                    return false;
                }
                auto inputs=selected->cpuFrame;
                inputs.pendingBurst=trail?1u:2u;
                auto proposal=FrameProposal{};
                if (stageFromExpectedSource(selected,inputs,proposal,1,.125,error,false,false,false,frozen)!=Result::Ok)
                {
                    return false;
                }
                const auto beforeCreated=ribbonRastersCreated.load(std::memory_order_acquire);
                auto denied=std::shared_ptr<SelectedRibbonRaster>{};
                if (prepareRibbonRaster(proposal,denied,error,RibbonRasterPurpose::Playback)!=Result::NotReady ||
                    denied || ribbonRastersCreated.load(std::memory_order_acquire)!=beforeCreated)
                {
                    return false; // No caller opt-in may bypass non-readback proof.
                }
                error=String{};
                if (commitSelected(selected,proposal,error,false,false,true)!=Result::Ok ||
                    !selected->ribbonRaster || selected->topology || selected->elapsed!=1 ||
                    selected->host->clock().effectTime!=1 || selected->host->clock().realTime!=1 ||
                    selected->selector!=5)
                {
                    return false; // GPU policy is NOT a CPU Chain topology snapshot.
                }
                proposal={};
                auto held=acquireSelected(selected);
                if (!held.isCurrent())
                {
                    return false;
                }
                inputs=selected->cpuFrame; inputs.pendingBurst=0;
                if (stageFromExpectedSource(selected,inputs,proposal,1.125,.125,error)!=Result::Ok ||
                    commitSelected(selected,proposal,error,false,false,true)!=Result::Ok ||
                    held.isCurrent() || selected->selector!=6 || selected->elapsed!=1.125 ||
                    selected->host->clock().effectTime!=1.125 || selected->host->clock().realTime!=1.125)
                {
                    return false;
                }
                proposal={}; // Drop expected-source pin; the old CPU lease remains.
                const auto retired=ribbonRastersCompleted.load(std::memory_order_acquire);
                held={};
                if (ribbonRastersCompleted.load(std::memory_order_acquire)!=retired+1)
                {
                    return false; // Last CPU consumer -> actual DEV GPU wait -> reclaim.
                }
                auto image=PackedByteArray{};
                if (readSelectedRibbonRaster(acquireSelected(selected),image,error)!=Result::Ok ||
                    ribbonPixelCount(image)==0)
                {
                    return false; // Actual raster output, not imported/generated pixels.
                }
                const auto source=selected;
                for (auto fault=0u;fault<5;++fault)
                {
                    proposal={};
                    if (stageFromExpectedSource(source,source->cpuFrame,proposal,1.25,.125,error,fault==0)!=Result::Ok)
                    {
                        return false;
                    }
                    if (fault==2)
                    {
                        proposal.receipt[7]^=1; // Explicit wrong-nonce verification fault.
                    }
                    if (fault==3)
                    {
                        ++proposal.candidate->capacity; // Actual buffers still have C4: GPU must clip/reject.
                    }
                    if (fault==4)
                    {
                        proposal.candidate->recordedNonce^=1; // Native display key != GPU Guard nonce.
                    }
                    const auto closed=ribbonRastersCompleted.load(std::memory_order_acquire);
                    if (commitSelected(selected,proposal,error,false,fault==1,true)!=Result::NotReady ||
                        selected!=source || selected->host!=source->host || selected->elapsed!=1.125 ||
                        ribbonRastersCompleted.load(std::memory_order_acquire)!=closed+1)
                    {
                        return false; // Failure/abort must not expose Host or target.
                    }
                    error=String{};
                    auto unchanged=PackedByteArray{};
                    if (readSelectedRibbonRaster(acquireSelected(selected),unchanged,error)!=Result::Ok || unchanged!=image)
                    {
                        return false;
                    }
                }
                for (auto invalid=0u;invalid<3;++invalid)
                {
                    proposal={};
                    if (stageFromExpectedSource(source,source->cpuFrame,proposal,1.25,.125,error)!=Result::Ok)
                    {
                        return false;
                    }
                    if (invalid==0)
                    {
                        proposal.candidate->ribbonTime=0;
                    }
                    else if (invalid==1)
                    {
                        proposal.candidate->instanceId=1;
                    }
                    else
                    {
                        proposal.candidate->capacity=trail?65u:257u;
                    }
                    const auto created=ribbonRastersCreated.load(std::memory_order_acquire);
                    if (commitSelected(selected,proposal,error,false,false,true)!=Result::NotReady ||
                        selected!=source || ribbonRastersCreated.load(std::memory_order_acquire)!=created)
                    {
                        return false; // Invalid time/root/capacity rejected BEFORE native allocation.
                    }
                    error=String{};
                }
                proposal={};
                if (stageFromExpectedSource(selected,selected->cpuFrame,proposal,1,0,error)!=Result::InvalidArgument ||
                    proposal.candidate)
                {
                    return false;
                }
                error=String{};
                const auto stale=acquireSelected(selected);
                selected->owner->scopeEpoch->close();
                auto invisible=PackedByteArray{};
                if (readSelectedRibbonRaster(stale,invisible,error)!=Result::NotReady || !invisible.is_empty())
                {
                    return false; // Stop/revoked scope cannot expose an old target.
                }
                error=String{};
            }
        }
    }
    return true;
}
