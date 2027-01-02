"""A small reader of C# sources: gives the code without comments, and the texts (string literals) with their line.
It knows // and /* */ comments, 'c', "text", @"text", $"text {code}", $@"", and raw texts (three or more quotes, with $)."""


def lex(src):
    """Returns (code, texts). `code` has the same length and lines as src; comments and the inside of texts are blanks.
    `texts` is a list of (offset, value, interpolated). Code in the holes of $"…{here}…" stays in `code`, and its texts are in `texts`."""
    out = list(src)
    texts = []
    n = len(src)

    def blank(a, b):
        for k in range(a, min(b, n)):
            if out[k] != "\n":
                out[k] = " "

    def text(i):
        """i is at the first $, @ or quote of a text. Returns the offset behind it, or None if it is no text."""
        start, dollars, verbatim = i, 0, False
        while i < n and src[i] in "$@":
            if src[i] == "$":
                dollars += 1
            else:
                verbatim = True
            i += 1
        if i >= n or src[i] != '"':
            return None
        q = i
        while q < n and src[q] == '"':
            q += 1
        quotes = q - i
        if quotes >= 3 and not verbatim:                      # raw text
            i = q
            value, piece, hole = "", i, "{" * max(dollars, 1)
            while True:
                if src.startswith('"' * quotes, i):
                    while i + quotes < n and src[i + quotes] == '"':
                        i += 1
                    value += src[piece:i]
                    blank(piece, i)
                    break
                if dollars and src.startswith(hole, i) and not src.startswith(hole + "{", i):
                    value += src[piece:i] + "{}"
                    blank(piece, i)
                    i = code(i + dollars, "}")
                    i += dollars - 1
                    piece = i
                    continue
                i += 1
                if i >= n:
                    return n
            texts.append((start, value, dollars > 0))
            return i + quotes
        i += 1                                                # ordinary or verbatim text
        value, piece = "", i
        while i < n:
            c = src[i]
            if c == '"':
                if verbatim and i + 1 < n and src[i + 1] == '"':
                    i += 2
                    continue
                break
            if c == "\\" and not verbatim:
                i += 2
                continue
            if c == "\n" and not verbatim:
                break
            if dollars and c == "{":
                if i + 1 < n and src[i + 1] == "{":
                    i += 2
                    continue
                value += src[piece:i] + "{}"
                blank(piece, i)
                i = code(i + 1, "}")
                piece = i
                continue
            i += 1
        value += src[piece:i]
        blank(piece, i)
        texts.append((start, value, dollars > 0))
        return i + 1

    def code(i, until=None):
        depth = 0
        while i < n:
            c = src[i]
            if c == "/" and i + 1 < n and src[i + 1] == "/":
                e = src.find("\n", i)
                e = n if e < 0 else e
                blank(i, e)
                i = e
            elif c == "/" and i + 1 < n and src[i + 1] == "*":
                e = src.find("*/", i + 2)
                e = n if e < 0 else e + 2
                blank(i, e)
                i = e
            elif c == "'":
                e = i + 1
                while e < n and src[e] != "'" and src[e] != "\n":
                    e += 2 if src[e] == "\\" else 1
                blank(i + 1, e)
                i = e + 1
            elif c == '"' or (c in "$@" and i + 1 < n and src[i + 1] in '$@"'):
                e = text(i)
                i = i + 1 if e is None else e
            elif until and c in "({[":
                depth += 1
                i += 1
            elif until and c == until and depth == 0:
                return i + 1
            elif until and c in ")}]":
                depth -= 1
                i += 1
            else:
                i += 1
        return n

    code(0)
    texts.sort()
    return "".join(out), texts

