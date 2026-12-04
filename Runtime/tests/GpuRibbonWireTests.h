#pragma once
#include "liberafx/gpu/LbGpuRibbonWire.h"
#include <iostream>

// CPU metadata tests only. Never a dispatch/draw/completion receipt.
inline auto testGpuRibbonWire() -> bool
{
    using Wire = liberafx::gpu::OrderedRibbonWire;
    const auto key=Wire::DisplayKey{7,19,5,4};
    for (const auto capacity : {257u,4096u,100000u,Wire::maxCapacity})
    {
        auto larger=key; larger.capacity=capacity;
        if (!larger.valid() || Wire::vertexCapacity(capacity,1,0,0)!=capacity*6u) return false;
    }
    if (Wire::vertexCapacity(Wire::maxCapacity,2,1,Wire::maxTrailPoints)!=0 ||
        Wire::vertexCapacity(4096,2,1,16)!=4096u*2u*16u*15u*6u) return false;
    const auto guard=Wire::Guard{1,7,0,5,19,0,1,4};
    if (!key.valid() || !Wire::guardMatches(guard,key))
    {
        return false;
    }
    for (auto index=std::size_t{};index<guard.size();++index)
    {
        auto bad=guard; bad[index]^=1;
        if (Wire::guardMatches(bad,key))
        {
            return false;
        }
    }
    for (auto selector : {0u,2u,3u,4u,7u,0xffffffffu})
    {
        auto bad=key; bad.selector=selector;
        if (bad.valid())
        {
            return false;
        }
        for (auto status : {0u,2u,3u,4u,6u,0xffffffffu})
        {
            auto bad=guard; bad[0]=status;
            if (Wire::guardMatches(bad,key))
            {
                return false;
            }
        }
        for (auto capacity : {0u,Wire::maxCapacity+1u,0xffffffffu})
        {
            auto bad=key; bad.capacity=capacity;
            if (bad.valid())
            {
                return false;
            }
        }
        for (auto value : {std::uint64_t{0},std::uint64_t{0x8000000000000000ull}})
        {
            auto bad=key; bad.scope=value;
            if (bad.valid())
            {
                return false;
            }
            bad=key; bad.nonce=value;
            if (bad.valid())
            {
                return false;
            }
        }
        if (!Wire::DisplayKey{7,20,6,256}.valid() || !Wire::DisplayKey{7,21,9,1}.valid())
        {
            return false;
        }
    }
    auto receipt = std::array<std::uint32_t,9>{1,7,0,2,0,2,2,19,0};
    auto good = Wire::State{};
    good[0]=1;
    for (auto index=std::size_t{};index<receipt.size();++index)
    {
        good[index+1]=receipt[index];
    }
    good[10]=5; good[11]=2; good[12]=2; good[14]=1;
    good[15]=6; good[16]=1; good[17]=4;
    if (!Wire::matches(good,receipt,5,4))
    {
        std::cerr << "GPU Ribbon exact metadata rejected\n";
        return false;
    }
    // Payload fields are binding. Tail SLOT is range/zero-consistency only:
    auto cross=good;
    cross[15]=12; cross[18]=1;
    const auto crossKey=Wire::DisplayKey{7,19,5,4,2};
    const auto crossGuard=Wire::CrossGuard{1,7,0,5,19,0,2,4,12,1,0,0};
    if (!Wire::matches(cross,receipt,5,4,2) || Wire::matches(cross,receipt,5,4) ||
        Wire::matches(good,receipt,5,4,2) ||
        !Wire::crossGuardMatches(crossGuard,crossKey,cross,receipt))
    {
        return false;
    }
    for (auto index=std::size_t{};index<crossGuard.size();++index)
    {
        auto bad=crossGuard; bad[index]^=1;
        if (Wire::crossGuardMatches(bad,crossKey,cross,receipt))
        {
            return false;
        }
    }
    auto overflow=cross; overflow[14]=4; overflow[15]=48;
    if (Wire::matches(overflow,receipt,5,4,2) || Wire::DisplayKey{7,19,5,4,3}.valid())
    {
        return false;
    }
    cross[14]=0; cross[15]=0;
    auto emptyGuard=crossGuard; emptyGuard[8]=0;
    if (!Wire::crossGuardMatches(emptyGuard,crossKey,cross,receipt))
    {
        return false; // Empty is Ready with a zero vertex count, never an old draw.
    }
    cross[14]=3; cross[15]=36;
    auto fullGuard=crossGuard; fullGuard[8]=36;
    if (!Wire::crossGuardMatches(fullGuard,crossKey,cross,receipt))
    {
        return false;
    }
    // v12/v13: profile changes prepared segment count, NOT topology edge count.
    // Both Single/Cross use appended GPU indirect args, including empty roots.
    for (auto planes : {1u,2u})
    {
        auto profileKey=Wire::DisplayKey{7,19,5,4,planes,1};
        auto profileState=good;
        profileState[18]=planes-1; profileState[19]=1;
        for (auto segments : {1u,7u,16u})
        {
            profileState[15]=segments*6*planes;
            auto profileGuard=Wire::CrossGuard{1,7,0,5,19,0,planes,4,profileState[15],1,0,0};
            if (!Wire::indirectGuardMatches(profileGuard,profileKey,profileState,receipt) ||
                Wire::matches(profileState,receipt,5,4,planes))
            {
                return false;
            }
            for (auto count : {0u,17u*6*planes,0xffffffffu})
            {
                auto bad=profileState; bad[15]=count;
                profileGuard[8]=count;
                if (Wire::indirectGuardMatches(profileGuard,profileKey,bad,receipt))
                {
                    return false;
                }
            }
        }
        profileState[14]=3; profileState[15]=3*16*6*planes;
        auto profileGuard=Wire::CrossGuard{1,7,0,5,19,0,planes,4,profileState[15],1,0,0};
        if (!Wire::indirectGuardMatches(profileGuard,profileKey,profileState,receipt))
        {
            return false;
        }
        profileState[14]=profileState[15]=profileGuard[8]=0;
        if (!Wire::indirectGuardMatches(profileGuard,profileKey,profileState,receipt))
        {
            return false;
        }
        profileKey.profile=2;
        if (profileKey.valid())
        {
            return false;
        }
    }
    // CPU metadata cannot prove its identity without inspecting GPU links/IDs.
    for (auto planes : {1u,2u})
    {
        for (auto profile : {0u,1u})
        {
            const auto trailKey=Wire::DisplayKey{7,19,5,4,planes,profile,8};
            auto trail=good; trail[16]=2; trail[18]=planes-1; trail[19]=profile|(8u<<8);
            trail[14]=4*7; trail[15]=trail[14]*6*planes*(profile?16:1);
            auto args=Wire::IndirectGuard{1,7,0,5,19,0,planes,4,trail[15],1,0,0};
            if (!Wire::indirectGuardMatches(args,trailKey,trail,receipt) ||
                Wire::matches(trail,receipt,5,4,planes,profile))
            {
                return false; // Multiple point-history edges per particle, never Chain.
            }
            auto bad=trail; bad[14]=29; bad[15]=29*6*planes;
            args[8]=bad[15];
            if (Wire::indirectGuardMatches(args,trailKey,bad,receipt))
            {
                return false;
            }
            trail[14]=trail[15]=args[8]=0;
            if (!Wire::indirectGuardMatches(args,trailKey,trail,receipt))
            {
                return false; // Dead cohort/singletons may commit empty history geometry.
            }
        }
    }
    if (!Wire::DisplayKey{7,19,5,4096,1,0,16}.valid() || Wire::DisplayKey{7,19,5,4,1,0,1}.valid() ||
        Wire::DisplayKey{7,19,5,4,1,0,Wire::maxTrailPoints+1}.valid())
    {
        return false;
    }
    for (auto index=std::size_t{};index<good.size();++index)
    {
        if (index==11)
        {
            continue;
        }
        auto bad=good;
        bad[index]^=1;
        if (Wire::matches(bad,receipt,5,4))
        {
            std::cerr << "GPU Ribbon metadata mismatch admitted\n";
            return false;
        }
        for (auto tail : {0u,5u,0xffffffffu})
        {
            auto bad=good; bad[11]=tail;
            if (Wire::matches(bad,receipt,5,4))
            {
                return false;
            }
        }
    }
    for (auto status : {0u,2u,3u,4u,6u,0xffffffffu})
    {
        auto bad=good; bad[0]=status;
        if (Wire::matches(bad,receipt,5,4))
        {
            return false;
        }
    }
    for (auto capacity : {0u,1u,3u,257u,0xffffffffu})
    {
        if (Wire::matches(good,receipt,5,capacity))
        {
            return false;
        }
    }
    // Invalid receipts remain invalid even if copied consistently into State.
    for (auto index : {1u,2u,4u,5u,6u,7u,8u})
    {
        auto badReceipt=receipt;
        badReceipt[index]=index==1 || index==7 ? 0u : 0xffffffffu;
        auto bad=good;
        for (auto j=std::size_t{};j<receipt.size();++j)
        {
            bad[j+1]=badReceipt[j];
        }
        bad[12]=badReceipt[3]; bad[13]=badReceipt[4];
        if (Wire::matches(bad,badReceipt,5,4))
        {
            return false;
        }
    }
    auto empty=good;
    receipt[3]=receipt[5]=0;
    empty[11]=empty[12]=empty[14]=empty[15]=0;
    for (auto index=std::size_t{};index<receipt.size();++index)
    {
        empty[index+1]=receipt[index];
    }
    return Wire::matches(empty,receipt,5,4) && !Wire::matches(good,receipt,6,4);
}
