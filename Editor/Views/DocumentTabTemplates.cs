using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Dock.Avalonia.Controls;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views;

/// <summary>
/// The tab of a document shows no view of it. The places in the tab (icon, close button) take their templates from the control around the tab; when a dock is
/// taken apart, a tab without that control asked the application how to show the document and got the graph editor, which already stands in the window: an
/// exception that closed the program, for example when the last pane beside the documents became a window of its own.
/// </summary>
internal static class DocumentTabTemplates
{
    private static bool _registered;

    public static void Register()
    {
        if (_registered) return;
        _registered = true;
        TemplatedControl.TemplateAppliedEvent.AddClassHandler<DocumentTabStripItem>((tab, _) =>
        {
            if (!tab.DataTemplates.OfType<NoView>().Any()) tab.DataTemplates.Add(new NoView());
        });
    }

    private sealed class NoView : IDataTemplate
    {
        public Control? Build(object? data) => null;
        public bool Match(object? data) => data is GraphDocumentViewModel;
    }
}
