using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views;

/// <summary>
/// The last guard of an async void UI handler: an exception that escapes one would end the editor.
/// The editor log keeps the details; the caller shows the returned message in its own status line.
/// </summary>
internal static class HandlerFailure
{
    public static string Report(Visual view, Exception error, string category = "Editor")
    {
        var message = LocalizationService.Shared.Get("Editor.CommandFailed", MessageLocalization.Error(error.Message));
        Trace.TraceError("{0}: {1}", category, error);
        (TopLevel.GetTopLevel(view)?.DataContext as MainViewModel)?.Log.Add(category, message + Environment.NewLine + error);
        return message;
    }
}
