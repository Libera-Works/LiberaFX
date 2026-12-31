"""Names of operations in the shaders (LIBERA_OP_…, LIBERA_STEP_…) stand where an operation is meant, and only there. Used by Tools/Write-VmOperations.py."""
import re

NAME = r"LIBERA_(?:OP|STEP)_\w+"
SWITCH = re.compile(r"\bswitch\s*\(([^()]*)\)")
CASE = re.compile(r"\bcase\s+([^:]+?)\s*:")
OTHER = re.compile(r"\b(?!op\b)(\w+)\s*(?:[=!]=|[<>]=?)\s*" + NAME)


def problems(relative: str, text: str) -> list[str]:
    """What is wrong in a .lsl source: a number in a `switch (op)`, or the name of an operation where something else is meant (a texture slot, say)."""
    # Comments go, lines stay.
    text = re.sub(r"/\*.*?\*/|//[^\n]*", lambda match: re.sub(r"[^\n]", " ", match.group()), text, flags=re.S)
    found = []
    for match in SWITCH.finditer(text):
        start = text.index("{", match.end())
        depth, end = 0, start
        while end < len(text):
            depth += {"{": 1, "}": -1}.get(text[end], 0)
            if depth == 0:
                break
            end += 1
        for case in CASE.finditer(text, start, end):
            line = text.count("\n", 0, case.start()) + 1
            named = re.fullmatch(NAME, case[1]) is not None
            if match[1].strip() == "op" and not named:
                found.append(f"{relative}:{line}: an operation is a number here; its name is in the generated .lsl file")
            elif match[1].strip() != "op" and named:
                found.append(f"{relative}:{line}: {case[1]} is the name of an operation, but '{match[1].strip()}' is none")
    found += [f"{relative}:{text.count(chr(10), 0, match.start()) + 1}: '{match[1]}' is no operation, but it is compared with the name of one" for match in OTHER.finditer(text)]
    return found
