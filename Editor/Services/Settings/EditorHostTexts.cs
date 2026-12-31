using System.Runtime.CompilerServices;

namespace LiberaFx.Services.Settings;

// Before the first code of the editor runs, also in a test program that never starts the editor.
internal static class EditorHostTexts
{
    [ModuleInitializer]
    internal static void Use() => HostTexts.Translate = key => LocalizationService.Shared?.Get(key);
}
