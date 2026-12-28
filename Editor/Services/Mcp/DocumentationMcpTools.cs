using System.ComponentModel;
using System.Text;
using System.Text.Json;
using LiberaFx.Services.Extensions;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// The user guides (docs/site, English and Japanese) ship beside the editor in Docs/, so an AI client can
// explain a feature from the documentation that matches the installed editor. Read-only; pages are
// chosen from the bundled list only, never by an arbitrary path. The files of the operator skill are pages too (#600): a client
// that has only its SKILL.md reads the others here.
[McpServerToolType]
public sealed class DocumentationMcpTools
{
    private const int MaxPageCharacters = 60_000;
    private const int MaxResults = 20;
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = false };

    private const string SkillPrefix = "operator-skill/";

    internal static string Root => Path.Combine(AppContext.BaseDirectory, "Docs");

    [McpServerTool(Name = "libera_docs_list", ReadOnly = true, OpenWorld = false)]
    [Description("List the bundled user guides of this editor version (docs that match the installed editor), with each page's title and section headings. Use it to find the page that explains a feature before answering 'what is this feature' questions, then read it with libera_docs_read. operatorSkill has the files of the operator skill, which say how to do each kind of work with these tools.")]
    public static string List(
        [Description("en or ja.")] string language = "en") =>
        JsonSerializer.Serialize(new
        {
            language = Language(language),
            pages = Pages(language).Select(Entry).ToArray(),
            operatorSkill = SkillPages().Select(Entry).ToArray()
        }, JsonOptions);

    private static object Entry((string Id, string Path) page)
    {
        var text = File.ReadAllText(page.Path);
        return new { page = page.Id, title = Title(text, page.Id), sections = Sections(text).Select(section => section.Heading).ToArray() };
    }

    [McpServerTool(Name = "libera_docs_search", ReadOnly = true, OpenWorld = false)]
    [Description("Search the bundled user guides for words (all words must appear in a section). Returns matching pages and section headings with a short snippet. Read the best match with libera_docs_read before summarizing a feature.")]
    public static string Search(
        [Description("Words to search for, such as 'Owner Matrix' or 'Point Set'.")] string query,
        [Description("en or ja.")] string language = "en")
    {
        var terms = query.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (terms.Length == 0)
        {
            throw new McpException("Enter at least one word to search for.");
        }
        var results = new List<(int Score, object Result)>();
        foreach (var page in Pages(language))
        {
            var text = File.ReadAllText(page.Path);
            var title = Title(text, page.Id);
            foreach (var section in Sections(text))
            {
                var body = title + "\n" + section.Heading + "\n" + section.Text;
                if (!terms.All(term => body.Contains(term, StringComparison.OrdinalIgnoreCase)))
                {
                    continue;
                }
                var score = terms.Sum(term => Count(body, term)) +
                    terms.Count(term => (title + " " + section.Heading).Contains(term, StringComparison.OrdinalIgnoreCase)) * 10;
                results.Add((score, new { page = page.Id, title, section = section.Heading, snippet = Snippet(section.Text, terms[0]) }));
            }
        }
        return JsonSerializer.Serialize(new
        {
            language = Language(language),
            results = results.OrderByDescending(item => item.Score).Take(MaxResults).Select(item => item.Result).ToArray()
        }, JsonOptions);
    }

    [McpServerTool(Name = "libera_docs_read", ReadOnly = true, OpenWorld = false)]
    [Description("Read one bundled user guide page as Markdown, or one of its sections. Page names come from libera_docs_list or libera_docs_search. A file of the operator skill is a page too, in English: 'operator-skill/references/graph-editing'. Summarize from what the page says and distinguish documented behavior from your own inference.")]
    public static string Read(
        [Description("Page name from libera_docs_list, such as 'point-sets' or 'releases/2026.12.369'.")] string page,
        [Description("en or ja.")] string language = "en",
        [Description("Optional section heading (or part of it) as the page shows it, not the #anchor of a link; empty reads the whole page.")] string section = "")
    {
        var name = page.Trim();
        if (name.EndsWith(".md", StringComparison.OrdinalIgnoreCase)) name = name[..^3]; // as a link names it
        var match = Pages(language).Concat(SkillPages()).FirstOrDefault(item => string.Equals(item.Id, name, StringComparison.OrdinalIgnoreCase));
        if (match.Path is null)
        {
            throw new McpException($"No bundled page '{page}'. Call libera_docs_list for the page names.");
        }
        var text = File.ReadAllText(match.Path);
        var title = Title(text, match.Id);
        if (!string.IsNullOrWhiteSpace(section))
        {
            var found = Sections(text).FirstOrDefault(item => item.Heading.Contains(section.Trim(), StringComparison.OrdinalIgnoreCase));
            if (found.Heading is null)
            {
                throw new McpException($"Page '{match.Id}' has no section matching '{section}'. Sections: " +
                    string.Join(" | ", Sections(text).Select(item => item.Heading)));
            }
            text = "## " + found.Heading + "\n" + found.Text;
        }
        var truncated = text.Length > MaxPageCharacters;
        return JsonSerializer.Serialize(new
        {
            language = Language(language), page = match.Id, title, truncated,
            markdown = truncated ? text[..MaxPageCharacters] : text
        }, JsonOptions);
    }

    private static string Language(string language) => language.Trim().ToLowerInvariant() switch
    {
        "" or "en" => "en",
        "ja" => "ja",
        _ => throw new McpException("Language must be en or ja.")
    };

    internal static IEnumerable<(string Id, string Path)> Pages(string language)
    {
        var root = Language(language) == "ja" ? Path.Combine(Root, "ja") : Root;
        if (!Directory.Exists(root))
        {
            throw new McpException("The bundled documentation is missing from this editor installation.");
        }
        var files = Directory.EnumerateFiles(root, "*.md", SearchOption.AllDirectories)
            .Select(path => (Id: Path.GetRelativePath(root, path).Replace('\\', '/')[..^3], Path: path))
            .Where(page => language.Trim().ToLowerInvariant() == "ja" || !page.Id.StartsWith("ja/", StringComparison.Ordinal))
            .Where(page => !page.Id.Split('/').Any(part => part.StartsWith('_')));
        return files.OrderBy(page => page.Id, StringComparer.Ordinal).ToArray();
    }

    private static IEnumerable<(string Id, string Path)> SkillPages()
    {
        var root = OperatorSkillPackage.BundledSkillDirectory;
        return Directory.Exists(root)
            ? OperatorSkillPackage.Files(root).Select(name => (SkillPrefix + name[..^3], Path.Combine(root, name))).ToArray()
            : [];
    }

    private static string Title(string text, string fallback)
    {
        foreach (var line in text.Split('\n').Take(40))
        {
            var trimmed = line.Trim();
            if (trimmed.StartsWith("title:", StringComparison.Ordinal))
            {
                return trimmed[6..].Trim().Trim('"');
            }
            if (trimmed.StartsWith("# ", StringComparison.Ordinal))
            {
                return trimmed[2..].Trim();
            }
        }
        return fallback;
    }

    private static IEnumerable<(string Heading, string Text)> Sections(string text)
    {
        var heading = "(introduction)";
        var body = new StringBuilder();
        foreach (var line in text.Split('\n'))
        {
            if (line.StartsWith("## ", StringComparison.Ordinal))
            {
                yield return (heading, body.ToString());
                heading = line[3..].Trim();
                body.Clear();
                continue;
            }
            body.Append(line).Append('\n');
        }
        yield return (heading, body.ToString());
    }

    private static int Count(string text, string term)
    {
        var count = 0;
        for (var index = text.IndexOf(term, StringComparison.OrdinalIgnoreCase); index >= 0;
             index = text.IndexOf(term, index + term.Length, StringComparison.OrdinalIgnoreCase))
        {
            count++;
        }
        return count;
    }

    private static string Snippet(string text, string term)
    {
        var index = text.IndexOf(term, StringComparison.OrdinalIgnoreCase);
        if (index < 0)
        {
            index = 0;
        }
        var start = Math.Max(0, index - 80);
        var length = Math.Min(text.Length - start, 240);
        return text.Substring(start, length).Replace('\n', ' ').Trim();
    }
}
