#pragma once

// RegisterMenus is called through the owning Editor module's ToolMenus startup
// callback. UnregisterMenus releases this helper's distinct ToolMenus owner.
namespace LibraGpuRibbonDiagnosticMenu
{
    void RegisterMenus();
    void UnregisterMenus();
}
