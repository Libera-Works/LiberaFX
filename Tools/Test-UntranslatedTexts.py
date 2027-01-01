#!/usr/bin/env python3
"""No English sentence built in the code of the editor reaches the user without its translation.

Every C# file of the editor is searched for the places that hand a text to the user: Text, Header, Title and their like, tool tips, the status
line, and the description of a step in the history. A literal of two words or more there has to come from the translation files
(LocalizationService, HostTexts, or a T(...), L(...) or Text(...) of the file); EXCEPTIONS names the few others with the reason.

What it cannot see: a text that goes through a variable or a tuple first, a single word, and the message of an exception. Those messages come from
the compiler too, which the command line shares, and are English.

Usage: python Tools/Test-UntranslatedTexts.py [repository root]"""
import re
import sys
from pathlib import Path

# (file, beginning of the text): why it stays English
EXCEPTIONS = {
    ('Editor/ViewLocator.cs', 'Not Found: '): 'only a programmer who forgot a view sees it',
    ('Editor/Views/Gpu/FluidWorkspaceView.Fluid2D.cs', 'Pressure ↔ PressureScratch'): 'names of the fields, as in the lines of the other passes',
    ('Editor/Views/Gpu/FluidWorkspaceView.Fluid3D.cs', 'Pressure ↔ PressureScratch'): 'names of the fields, as in the lines of the other passes',
}
# The samples name their nodes, and what the MCP server says is for a program.
NOT_SEARCHED = ('/obj/', '/bin/', '/Services/Samples/', '/Mcp/')

STRING = re.compile(r'\$?@?"((?:[^"\\]|\\.)*)"')
ASSIGNED = re.compile(r'\b(?:Text|Header|Content|Title|SuggestedFileName|PlaceholderText|Watermark|Description|Message|Status|StatusText|Caption|Label|Summary|'
                      r'description|label|summary)\s*(?:=>|=(?!=)|:(?!:))')
CALLED = re.compile(r'\b(?:SetTip|SetName|SetHelpText|SetStatus|SetOperationStatus|AddDiagnostic|ReportStatus|EditDocument|EditConnect|RunCompound|ReplaceCurrent|'
                    r'ReplaceLevel|SetLink|ApplyRenderSchema|EditWithResourceIdentities|SetCurve|SetSignalKeys|new \w+Command|new TextBlock|new Button)\s*\(')
TRANSLATED = re.compile(r'\b(?:Get\w*|L|T|Text|Localize\w*)\([^()]*$')
NOT_SHOWN = re.compile(r'(?:HandlerFailure\.Report|\bnew \w*Exception|\bTrace\w*(?:\.\w+)?)\([^;]*$')
VALUE = re.compile(r'\{[^{}]*\}?')
# Two words, or one with a value after it ("Material: {name}").
WORDS = re.compile(r'[A-Za-z]{2,}[^A-Za-z]* [^A-Za-z]*[A-Za-z]{2,}|^[A-Z][a-z]+: ')


def end_of(text: str, start: int, called: bool) -> int:
    """Where the value or the arguments that begin at start end."""
    depth, at = 0, start
    while at < len(text):
        if text[at] == '"' or text[at] in '$@' and STRING.match(text, at):
            at = STRING.match(text, at).end() if STRING.match(text, at) else at + 1
            continue
        if text[at] in '([{':
            depth += 1
        elif text[at] in ')]}':
            depth -= 1
            if depth < 0:
                return at
        elif depth == 0 and not called and text[at] in ';,':
            return at
        at += 1
    return at


def found(text: str) -> list:
    """(line, literal) of every sentence that goes to the user as it is."""
    text = re.sub(r'(?m)^[ \t]*//.*$', '', text)
    places = {}
    for sink, called in ((ASSIGNED, False), (CALLED, True)):
        for match in sink.finditer(text):
            for literal in STRING.finditer(text, match.end(), end_of(text, match.end(), called)):
                before = text[max(match.start(), literal.start() - 400):literal.start()]
                if WORDS.search(VALUE.sub('', literal[1])) and not TRANSLATED.search(before) and not NOT_SHOWN.search(before):
                    places[literal.start()] = literal[1]
    return [(text.count('\n', 0, at) + 1, places[at]) for at in sorted(places)]


def self_test() -> None:
    """Each kind of place is found, and what is translated or no sentence is not."""
    for text, wanted in (
            ('Text = "Two words";', 1), ('Text = open ? "Two words" : "Three more words",', 2), ('Status = $"Could not save {name}.";', 1),
            ('public string Description => $"Rename {_name} node";', 1), ('ToolTip.SetTip(box, "Two words");', 1), ('_graph.ReportStatus($"Load failed: {error}");', 1),
            ('new ReplaceGraphSnapshotCommand(this, before, F(after), "Add spray")', 1), ('void A(string description = "Edit the names")', 1),
            ('Header = new TextBlock { Text = "Two words" }', 1), ('Status = "Failed: " + error;', 1),
            ('Text = LocalizationService.Shared.Get("A.B", "Two words");', 0), ('Description => HostTexts.Get("A", "Add {0} node", name);', 0), ('Text = T("Two words")', 0),
            ('Text = "Word";', 0), ('Text = "Editor.Key";', 0), ('Text = $"{a} · {b}";', 0), ('// Text = "Two words";', 0), ('if (Text == "Two words") return;', 0),
            ('var a = "Two words";', 0), ('Text = a; Log.Add("Two words");', 0), ('Text = read ?? throw new InvalidDataException("No text here");', 0)):
        assert len(found(text)) == wanted, (text, found(text), wanted)


def main() -> int:
    self_test()
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    faults, used, files = [], set(), 0
    for path in sorted((root / 'Editor').rglob('*.cs')):
        name = path.relative_to(root).as_posix()
        if any(part in name for part in NOT_SEARCHED):
            continue
        files += 1
        for line, text in found(path.read_text(encoding='utf-8-sig')):
            known = next((key for key in EXCEPTIONS if key[0] == name and text.startswith(key[1])), None)
            used.add(known) if known else faults.append(f'{name}:{line}: "{text}"')
    faults += [f'{name}: "{text}" is no longer there; take it out of EXCEPTIONS' for name, text in EXCEPTIONS if (name, text) not in used]
    for fault in faults:
        print(f'FAIL: {fault}')
    if faults:
        print('The editor speaks the language of the user: put the text into Editor/Assets/Translations/<Area>.en.json and .ja.json and read it with '
              'LocalizationService.Shared.Get, or with HostTexts.Get in code that the command line shares.')
    elif not files:
        print('FAIL: no file of the editor was found')
    else:
        print(f'PASS: no sentence without a translation in {files} files of the editor ({len(EXCEPTIONS)} exceptions)')
    return 1 if faults or not files else 0


if __name__ == '__main__':
    sys.exit(main())
