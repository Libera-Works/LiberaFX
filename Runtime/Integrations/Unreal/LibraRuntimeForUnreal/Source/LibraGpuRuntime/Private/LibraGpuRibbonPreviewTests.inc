IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonFrozenBindingsTest,
    "Libra.GPU.Ribbon.PreviewFrozenBindingsMechanics",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonFrozenBindingsTest::RunTest(const FString&)
{
    auto source = FShaderParameterBindings{};
    auto parameter = FShaderParameterBindings::FParameter{};
    parameter.BufferIndex = 4;
    parameter.BaseIndex = 8;
    parameter.ByteSize = 4;
    source.Parameters.Add(parameter);
    const auto copied = source;
    source.Parameters[0].BufferIndex = 9;
    TestEqual(TEXT("Frozen binding arrays do not alias the original map storage"),
        copied.Parameters[0].BufferIndex, uint16(4));
    auto frozen = TLibraFrozenRibbonShader<FLibraGpuRibbonVS, FRHIVertexShader>{};
    TestFalse(TEXT("Missing shader/RHI cannot create a valid frozen snapshot"),
        frozen.capture(TShaderRef<FLibraGpuRibbonVS>{}, nullptr));
    AddInfo(TEXT("CPU binding-copy mechanics only, not a real shader/map-replacement/fence test."));
    return true;
}
