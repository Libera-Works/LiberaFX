#!/usr/bin/env python3
"""Write both sides of the package's binary blocks from Editor/Assets/Package/Blocks.json (#589, docs/design/effect-ir.md 4.3): the C++
records with their checks (Core reads a block with Core/Source/Package/LbPackageBlock.cpp) and the tables of the C# writer
(Converter/Gpu/PackageBlock.cs). The Godot smokes get the places of the fields, for a test that changes a package.

Run after editing Blocks.json. --check (ctest liberafx_package_blocks_generated) fails when an output is out of date.
"""
import json
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Editor" / "Assets" / "Package" / "Blocks.json"
CPP = "Core/include/liberafx/engine/Package/LbPackageBlocks.generated.h"
CSHARP = "Converter/Gpu/PackageBlocks.generated.cs"
GODOT_TESTS = "Plugins/Godot/Tests/package_blocks.generated.gd"
TARGETS = [CPP, CSHARP, GODOT_TESTS]
BANNER = "Generated from Editor/Assets/Package/Blocks.json by Tools/Write-PackageBlocks.py. DO NOT EDIT."
# type: bytes of one, C++ type, FieldType in both languages
SCALARS = {"u32": (4, "std::uint32_t", "U32"), "i32": (4, "std::int32_t", "I32"), "f32": (4, "float", "F32"), "f64": (8, "double", "F64"),
           "bool": (4, "std::uint32_t", "Bool"), "id": (16, "Id", "Id"), "name": (4, "Name", "Name")}
DATA = {"data": "Bytes", "data:f32": "DataF32", "data:f64": "DataF64"}
FIELD_KEYS = {"name", "type", "json", "cpp", "optional", "absent", "max", "length"}
RECORD_KEYS = {"name", "about", "fields", "constant", "unread", "value", "key", "inside", "library"}
MAX_NAME = 1024
MAX_ROWS = 0xFFFFFFFF
KEYWORDS = {"default", "operator", "register", "union", "template", "class", "struct", "float", "double", "bool", "int"}


class DefinitionError(Exception):
    pass


def require(condition, message: str) -> None:
    if not condition:
        raise DefinitionError(f"Blocks.json: {message}")


def identifier(text: str) -> str:
    text = text.split(":")[-1] or "None"
    require(re.fullmatch(r"[A-Za-z][A-Za-z0-9]*", text), f"'{text}' is no name for a choice")
    return text[0].upper() + text[1:]


def read_field(field: dict, record: str, enums: dict, tables: dict) -> dict:
    where = f"{record}.{field.get('name')}"
    require(set(field) <= FIELD_KEYS and "name" in field and "type" in field, f"{where} has an unknown key or lacks one: {sorted(field)}")
    name = field.get("cpp", field["name"])
    require(re.fullmatch(r"[a-z][A-Za-z0-9]*", name) and name not in KEYWORDS, f"{where}: '{name}' is no name for a member; give it another one with cpp")
    text = field["type"]
    out = {"name": name, "key": field.get("json", field["name"]), "optional": field.get("optional", False), "absent": field.get("absent"),
           "has_absent": "absent" in field, "length": field.get("length", ""), "lanes": 1, "limit": 0, "max": field.get("max", 0), "enum": "", "row": ""}
    array = re.fullmatch(r"(\w+)\[(\d+)\]", text)
    if array:
        text, out["lanes"] = array.group(1), int(array.group(2))
    if text in SCALARS:
        size, cpp, kind = SCALARS[text]
        if text == "name":
            out["limit"] = out["max"] or MAX_NAME
    elif text in DATA:
        size, cpp, kind = 8, "Data", DATA[text]
    elif text.startswith("enum:"):
        out["enum"] = text[5:]
        require(out["enum"] in enums, f"{where}: there is no enum {out['enum']}")
        size, cpp, kind, out["limit"] = 4, out["enum"], "Enum", len(enums[out["enum"]])
    elif text.startswith(("rows:", "row:")):
        kind, out["row"] = ("Rows" if text.startswith("rows:") else "Row"), text.split(":")[1]
        require(out["row"] in tables and tables[out["row"]] > tables[record], f"{where}: {out['row']} must be a record that stands after {record}")
        size, cpp, out["limit"] = 8, f"Rows<{out['row']}Record>", tables[out["row"]]
        out["max"] = out["max"] or (MAX_ROWS if kind == "Rows" else 1)
    else:
        raise DefinitionError(f"Blocks.json: {where}: unknown type '{field['type']}'")
    require(out["lanes"] == 1 or text in ("u32", "i32", "f32", "f64", "id"), f"{where}: no list of {text}")
    if out["has_absent"]:
        require(kind not in ("Id", "Rows", "Row"), f"{where}: an id or rows that may be missing are optional")
        require(text not in DATA or out["absent"] == ("" if text == "data" else []), f"{where}: missing data are empty")
        require(out["lanes"] == 1 or (isinstance(out["absent"], list) and len(out["absent"]) == out["lanes"] and not out["length"]),
                f"{where}: absent has {out['lanes']} numbers")
    require(not out["optional"] or kind in ("Id", "Rows", "Row"), f"{where}: optional is for ids and rows; give the value for a missing key with absent")
    return out | {"size": size, "cpp": cpp if out["lanes"] == 1 else f"std::array<{cpp}, {out['lanes']}>", "kind": kind, "type": text}


def read_block(block: dict, enums: dict) -> dict:
    require(re.fullmatch(r"[A-Z]{4}", block["magic"]), f"{block['name']}: the magic has four capital letters")
    names = [record["name"] for record in block["records"]]
    tables = {name: index for index, name in enumerate(names)}
    require(len(tables) == len(names), f"{block['name']}: two records have one name")
    records, used = [], {names[0]}
    for record in block["records"]:
        require(set(record) <= RECORD_KEYS, f"{record['name']}: unknown key {sorted(set(record) - RECORD_KEYS)}")
        fields = [read_field(field, record["name"], enums, tables) for field in record["fields"]]
        used |= {field["row"] for field in fields if field["row"]}
        for key in ("name", "key"):
            keys = [field[key] for field in fields]
            require(len(set(keys)) == len(keys), f"{record['name']}: two fields have one {key}")
        known = {field["key"] for field in fields}
        for key in ("value", "key"):
            require(record.get(key, fields[0]["key"]) in known, f"{record['name']}: {key} names no field")
        for field in fields:
            require(not field["length"] or any(other["key"] == field["length"] and other["kind"] == "U32" for other in fields), f"{record['name']}: length names no u32")
        # The fields of 8 bytes come first, so nothing but the end needs padding.
        fields.sort(key=lambda field: field["kind"] != "F64")
        offset = 0
        for field in fields:
            field["offset"] = offset
            offset += field["size"] * field["lanes"]
        wide = any(field["kind"] == "F64" for field in fields)
        padding = offset % 8 if wide else 0
        records.append(record | {"fields": fields, "padding": padding, "size": offset + padding, "align": 8 if wide else 1 if all(field["kind"] == "Id" for field in fields) else 4})
    require(used == set(names), f"{block['name']}: nothing names {sorted(set(names) - used)}")
    return block | {"records": records}


def cpp_text(blocks: list[dict], enums: dict) -> str:
    out = ["#pragma once", "", f"// {BANNER}", "", '#include "liberafx/engine/Package/LbPackageBlock.h"', "", "#include <array>", "#include <cstddef>",
           "#include <cstdint>", "#include <type_traits>", "", "namespace liberafx::blocks {", ""]
    for name, choices in enums.items():
        out.append(f"enum class {name} : std::uint32_t {{ {', '.join(identifier(choice) for choice in choices)} }};")
    for block in blocks:
        out += ["", f"// {block['magic']}: {block['about']}", ""]
        out += [f"struct {record['name']}Record;" for record in block["records"]]
        for table, record in enumerate(block["records"]):
            name = record["name"] + "Record"
            out += ["", f"// {record['about']}", f"struct {name} final", "{", f"    static constexpr std::uint32_t kLbTable = {table};"]
            for field in record["fields"]:
                note = " // or none" if field["optional"] and field["kind"] == "Id" else ""
                out.append(f"    {field['cpp']} {field['name']};{note}")
            if record["padding"]:
                out.append("    std::uint32_t zero;")
            out += ["};", f"static_assert(sizeof({name}) == {record['size']} && alignof({name}) == {record['align']} && std::is_trivially_copyable_v<{name}>);"]
            out += [f"static_assert(offsetof({name}, {field['name']}) == {field['offset']});" for field in record["fields"]]
            out.append(f"inline constexpr FieldInfo kLb{record['name']}Fields[] = {{")
            for field in record["fields"]:
                optional = "true" if field["optional"] else "false"
                out.append(f'    {{"{field["key"]}", FieldType::{field["kind"]}, {optional}, {field["lanes"]}u, {field["offset"]}u, {field["limit"]}u, {field["max"]}u}},')
            out.append("};")
        out += ["", f"inline constexpr RecordInfo kLb{block['name']}Records[] = {{"]
        for record in block["records"]:
            out.append(f'    {{"{record["name"]}", {record["size"]}u, {record["padding"]}u, {len(record["fields"])}u, kLb{record["name"]}Fields}},')
        magic = ", ".join(f"'{letter}'" for letter in block["magic"])
        out += ["};", f"inline constexpr BlockInfo kLb{block['name']}{{{{{magic}}}, {block['version']}u, {len(block['records'])}u, kLb{block['name']}Records,",
                f'    {quote(block.get("subject", "The package"))}, {quote(block.get("again", "export the effect again"))}}};']
    return "\n".join(out + ["", "} // namespace liberafx::blocks", ""])


def quote(text) -> str:
    return json.dumps(text, ensure_ascii=False)


def single(number: float) -> float:
    return struct.unpack("f", struct.pack("f", number))[0]


def csharp_value(field: dict) -> str:
    value = field["absent"]
    if field["kind"] == "F32":
        value = [single(number) for number in value] if field["lanes"] != 1 else single(value)
    return quote(json.dumps(value))


def csharp_text(blocks: list[dict], enums: dict) -> str:
    out = ["// <auto-generated>", f"// {BANNER}", "// </auto-generated>", "namespace LiberaFx.Converter.Gpu;", "", "public static class PackageBlocks", "{"]
    for name, choices in enums.items():
        out.append(f"    private static readonly string[] {name} = [{', '.join(quote(choice) for choice in choices)}];")
    for block in blocks:
        out += ["", f"    /// <summary>{block['magic']}: {block['about']}</summary>",
                f"    public static readonly PackageBlockInfo {block['name']} = new({quote(block['magic'])}, {block['version']},", "    ["]
        for record in block["records"]:
            extra = []
            if record.get("constant"):
                extra.append("Constants = [" + ", ".join(f"({quote(key)}, {quote(json.dumps(value))})" for key, value in record["constant"].items()) + "]")
            if record.get("unread"):
                extra.append("Unread = [" + ", ".join(quote(key) for key in record["unread"]) + "]")
            extra += [f"{key.capitalize()} = {quote(record[key])}" for key in ("value", "key", "inside") if key in record]
            if record.get("library"):
                extra.append("Library = true")
            out += [f"        new({quote(record['name'])}, {record['size']},", "        ["]
            for field in record["fields"]:
                more = []
                if field["optional"]:
                    more.append("Optional = true")
                if field["has_absent"]:
                    more.append(f"Absent = {csharp_value(field)}")
                if field["lanes"] != 1:
                    more.append(f"Lanes = {field['lanes']}")
                if field["length"]:
                    more.append(f"Length = {quote(field['length'])}")
                if field["enum"]:
                    more.append(f"Choices = {field['enum']}")
                if field["limit"] and not field["enum"]:
                    more.append(f"Limit = {field['limit']}")
                if field["kind"] == "Rows" and field["max"] != MAX_ROWS:
                    more.append(f"Max = {field['max']}")
                out.append(f"            new({quote(field['key'])}, PackageFieldType.{field['kind']}, {field['offset']})" + (f" {{ {', '.join(more)} }}" if more else "") + ",")
            out.append("        ])" + (f" {{ {', '.join(extra)} }}" if extra else "") + ",")
        out.append("    ]);")
    return "\n".join(out + ["}", ""])


GDSCRIPT = '''

# Where `field` of each record stands in all blocks of this kind that the package has.
static func places(package: PackedByteArray, block: Dictionary, record: String, field: String) -> PackedInt64Array:
	var found := PackedInt64Array()
	var entry: Array = block.records[record]
	for start in starts(package, block):
		for table in package.decode_u32(start + 12):
			var at := start + HEADER_BYTES + table * ENTRY_BYTES
			if package.decode_u32(at) != entry[0]:
				continue
			for index in package.decode_u32(at + 8):
				found.append(start + package.decode_u32(at + 12) + index * package.decode_u32(at + 4) + entry[1][field])
	return found


# Writes another text of the same length over each name in `field`, and returns how many there were. Records can share a name.
static func rename(package: PackedByteArray, block: Dictionary, record: String, field: String, text: String) -> int:
	var changed := 0
	var other := text.to_utf8_buffer()
	for start in starts(package, block):
		var bytes := package.slice(start, start + package.decode_u32(start + 8))
		for place in places(bytes, block, record, field):
			var at := start + package.decode_u32(start + 16) + bytes.decode_u32(place)
			if package[at + other.size()] != 0 or package.slice(at, at + other.size()).has(0):
				push_error("%s.%s has another length than '%s'" % [record, field, text])
				return 0
			for index in other.size():
				package[at + index] = other[index]
			changed += 1
	return changed


static func starts(package: PackedByteArray, block: Dictionary) -> PackedInt64Array:
	var found := PackedInt64Array()
	var magic: PackedByteArray = block.magic.to_ascii_buffer()
	var at := package.find(magic[0])
	while at >= 0 and at + HEADER_BYTES <= package.size():
		if package.slice(at, at + 4) == magic and package.decode_u32(at + 4) == block.version and package.decode_u32(at + 8) <= package.size() - at:
			found.append(at)
			at += package.decode_u32(at + 8) - 1
		at = package.find(magic[0], at + 1)
	return found
'''


def gdscript_text(blocks: list[dict]) -> str:
    out = [f"# {BANNER}", "# The places of the fields in a package's binary blocks, for a smoke that changes a package before it plays it. Load it with",
           '# preload("res://package_blocks.generated.gd").', "extends RefCounted", "", "const HEADER_BYTES := 32", "const ENTRY_BYTES := 16"]
    for block in blocks:
        out += [f"# {block['magic']}: its records, each with the number of its table and the offsets of its fields.", f"const {block['magic']} := {{",
                f"\t\"magic\": \"{block['magic']}\", \"version\": {block['version']},", "\t\"records\": {"]
        for table, record in enumerate(block["records"]):
            fields = ", ".join(f"{quote(field['name'])}: {field['offset']}" for field in record["fields"])
            out.append(f"\t\t{quote(record['name'])}: [{table}, {{{fields}}}],")
        out += ["\t},", "}"]
    return "\n".join(out) + "\n" + GDSCRIPT


def outputs() -> dict[str, str]:
    definition = json.loads(SOURCE.read_text(encoding="utf-8"))
    enums = definition["enums"]
    blocks = [read_block(block, enums) for block in definition["blocks"]]
    return {CPP: cpp_text(blocks, enums), CSHARP: csharp_text(blocks, enums), GODOT_TESTS: gdscript_text(blocks)}


def reads() -> list[str]:
    """What --check reads, for Tools/test-impact.json."""
    return ["Tools/Write-PackageBlocks.py", SOURCE.relative_to(ROOT).as_posix(), *TARGETS]


def main() -> int:
    try:
        rendered = outputs()
    except DefinitionError as error:
        print(error, file=sys.stderr)
        return 1
    if "--check" not in sys.argv:
        for target, content in rendered.items():
            (ROOT / target).write_text(content, encoding="utf-8", newline="\n")
        return 0
    stale = 0
    for target, content in rendered.items():
        path = ROOT / target
        if not path.exists() or path.read_text(encoding="utf-8").replace("\r\n", "\n") != content:
            print(f"{target} is out of date: run python Tools/Write-PackageBlocks.py", file=sys.stderr)
            stale = 1
    return stale


if __name__ == "__main__":
    sys.exit(main())
