// CPU layout/mapping source checks. Real GPU A/B coverage is attached to the
// existing VerifyGpuRibbonPresentation matrix in Presentation.inc. NOT run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonIndexedLayoutTest,
    "Libra.GPU.Ribbon.IndexedQuadLayout",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonIndexedLayoutTest::RunTest(const FString&)
{
    for (const auto capacity : {1u,2u,64u,256u,4096u})
    {
        for (const auto planes : {1u,2u})
        {
            for (const auto profile : {0u,1u})
            {
                for (const auto points : {0u,2u,8u})
                {
                    const auto count=LibraGpuPrivate::ribbonDrawVertexCapacity(capacity,planes,profile,points);
                    const auto expected=capacity*(points?points-1:1)*6*planes*(profile?16:1);
                    TestEqual(TEXT("Index count matches existing triangle soup allocation"),count,expected);
                    auto valid=true;
                    for (auto index=0u;index<count;++index)
                    {
                        const auto mapped=LibraGpuPrivate::ribbonQuadVertexIndex(index);
                        const auto corner=index%6;
                        const auto expectedCorner=corner==3?2u:corner==4?1u:corner;
                        valid=valid && mapped<count && mapped/6==index/6 && mapped%6==expectedCorner;
                    }
                    TestTrue(TEXT("Every index preserves quad/plane/segment boundaries and winding"),valid);
                }
            }
        }
    }
    const auto largest=LibraGpuPrivate::ribbonDrawVertexCapacity(64,2,1,8);
    TestEqual(TEXT("Largest supported layout"),largest,86016u);
    TestTrue(TEXT("Last index requires real 32-bit storage, no uint16 truncation"),
        LibraGpuPrivate::ribbonQuadVertexIndex(largest-1)==86015u);
    TestEqual(TEXT("No empty-capacity allocation"),LibraGpuPrivate::ribbonDrawVertexCapacity(0,1,0,0),0u);
    TestEqual(TEXT("No invalid plane allocation"),LibraGpuPrivate::ribbonDrawVertexCapacity(2,3,0,0),0u);
    TestEqual(TEXT("No invalid profile allocation"),LibraGpuPrivate::ribbonDrawVertexCapacity(2,1,2,0),0u);
    TestEqual(TEXT("Extended history allocation"),LibraGpuPrivate::ribbonDrawVertexCapacity(2,1,0,9),96u);
    TestEqual(TEXT("No unsupported history allocation"),LibraGpuPrivate::ribbonDrawVertexCapacity(2,1,0,1025),0u);
    TestEqual(TEXT("No overflowing vertex count"),LibraGpuPrivate::ribbonDrawVertexCapacity(1000000,2,1,1024),0u);
    return !HasAnyErrors();
}
