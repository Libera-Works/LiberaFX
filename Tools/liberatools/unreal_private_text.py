"""What a saved Unreal asset tells about the machine that made it: the folder of an imported file, and the user who made a Level Sequence.

Unreal writes both as strings with their length in front, and other places of the file are found by their offset. So the text is replaced by one
of the same length, and nothing moves.
"""
import re

# The JSON text of UAssetImportData; the path is absolute when the file does not lie beside the asset.
SOURCE_FILE = re.compile(rb'"RelativeFilename" : "([A-Za-z]:[^"]*[\\/]|[\\/]{1,2}[^"]*[\\/])([^"\\/]+)"')
AUTHOR = re.compile(rb"MovieSceneMetaData_Author\0(.{4})([^\0]+)\0", re.DOTALL)


def without_private_text(data: bytes, user: str) -> bytes:
    """The asset with only the name of each imported file, and without the name of the user."""
    # Blanks between two values mean nothing in JSON.
    data = SOURCE_FILE.sub(lambda match: b'"RelativeFilename" : "' + match[2] + b'"' + b" " * len(match[1]), data)
    name = re.compile(rb"(?<=.\0\0\0)" + re.escape(user.encode()) + rb"(?=\0)", re.DOTALL)
    return name.sub(b"-" * len(user.encode()), data)


def private_text(data: bytes, words: list[str]) -> list[str]:
    """What is private in an asset: a full path of an imported file, the author of a sequence, or one of the words."""
    found = [f"the path of an imported file: {match[1].decode(errors='replace')}" for match in SOURCE_FILE.finditer(data)]
    found += [f"the author of a sequence: {match[2].decode(errors='replace')}" for match in AUTHOR.finditer(data) if match[2].strip(b"-")]
    lowered = data.lower()
    found += [f"'{word}'" for word in words if any(word.lower().encode(code) in lowered for code in ("utf-8", "utf-16-le"))]
    return sorted(set(found))
