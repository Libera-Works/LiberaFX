"""#193: moves the Collide Plane fields of every Constraint in saved projects into a Constraint Shape.

    python Tools/Convert-ConstraintPlanes.py [--dry-run] [--drop-history] <file or folder> ...

A folder is searched for .lfxproj, .lfxgroup and .lfxmodule files (not through links). "collidePlane", "planeNormal" and
"planeOffset" leave the Constraint Solver (CPU particles), the Constrain Points card (Point Sets) and the Constraints
section (GPU particles). Where the plane was on, the same plane comes back as a Constraint Shape: a card in the same chain,
or an entry of the GPU section's "shapes". The saved edit history is converted with the document. Every other byte, the line
endings and a byte order mark stay. All files are checked before one is written: a file this script cannot convert stops the
run. Running it again changes nothing. Very old steps of a long edit history are saved compressed and cannot be converted:
such a file needs --drop-history, which keeps the document and forgets its undo steps. Keep a copy of the projects, as with
any conversion. The script needs Convert-ProceduralGraphs.py beside it.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import pathlib
import sys
import uuid

source = importlib.util.spec_from_file_location("saved_projects", pathlib.Path(__file__).with_name("Convert-ProceduralGraphs.py"))
saved = importlib.util.module_from_spec(source)
source.loader.exec_module(saved)
Refused = saved.Refused

FIELDS = ("collidePlane", "planeNormal", "planeOffset")
NAMES = {name.lower() for name in FIELDS}
# A Constraint card: the kind (or its type id), its shape card's kind, and the wires of the chain: the port a shape takes
# and the one it hands on. `before` puts the shape before the card, else after it.
CARDS = {
    "CpuParticleConstraintSolver": ("CpuParticleConstraintShape", "signal", "then", True),
    "7c7e1000-2521-4bdb-b8a0-2100000000c0": ("7c7e1000-2521-4bdb-b8a0-2100000000c3", "signal", "then", True),
    "PointSetConstrain": ("PointSetConstraintShape", "value", "points", False),
    "a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4d": ("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c4e", "value", "points", False),
}


def put(members, name, value):
    """Sets a member whatever the case of its name is."""
    members[next((key for key in members if key.lower() == name.lower()), name)] = value


class Converter(saved.Converter):
    def __init__(self, text, drop_history, histories):
        super().__init__(text, drop_history)
        self.histories = histories

    def raw(self, value):
        """A value with the names as they are written."""
        return json.loads(self.text[value.start:value.end])

    def visit(self, value):
        if isinstance(value.data, str) and '"collidePlane"' in value.data:
            raise Refused("a Constraint inside a text value is not converted")
        if isinstance(value.data, list):
            for element in value.data:
                self.visit(element)
        elif isinstance(value.data, dict):
            if self.histories and value.items("archives"):
                self.history(value)
                return
            section = value.get("constraints")
            if section is not None and isinstance(section.data, dict) and NAMES & section.data.keys():
                self.section(section)
            if value.items("nodes") and value.get("connections") is not None:
                self.graph(value)
            for member in value.data.values():
                self.visit(member)

    def section(self, section):
        """The Constraints section of a GPU particle."""
        members = self.raw(section)
        plane = {name.lower(): members.pop(name) for name in list(members) if name.lower() in NAMES}
        if plane.get("collideplane"):
            shapes = next((value for name, value in members.items() if name.lower() == "shapes"), None) or []
            put(members, "shapes", [{"shape": "plane", "normal": plane.get("planenormal", [0, 1, 0]),
                                     "offset": plane.get("planeoffset", 0)}, *shapes])
        self.replace(section, members)
        self.count += 1

    def graph(self, graph):
        for card in graph.items("nodes"):
            parameters = {item.text("id"): item for item in card.items("parameters")}
            if card.text("kind") not in CARDS or not set(FIELDS) & parameters.keys():
                continue
            values = {name: parameters[name].get("value").plain() for name in FIELDS if name in parameters}
            self.replace(card.get("parameters"), [item for item in self.raw(card.get("parameters"))
                                                  if next(value for name, value in item.items() if name.lower() == "id") not in FIELDS])
            if values.get("collidePlane"):
                self.shape(graph, card, values)
            self.count += 1

    def shape(self, graph, card, values):
        kind, takes, gives, before = CARDS[card.text("kind")]
        owner = saved.guid(card.text("id"))
        identity = str(uuid.UUID(bytes=hashlib.sha256(f"LiberaFx.ConstraintPlane.v1:{owner}".encode()).digest()[:16]))
        node = self.raw(card)
        for name, value in (("Id", identity), ("Kind", kind), ("Name", "Constraint Shape"), ("ChildGraph", None), ("Parameters", [
                saved.parameter("shape", "string", "plane"), saved.parameter("normal", "vector3", values.get("planeNormal", [0, 1, 0])),
                saved.parameter("offset", "float", values.get("planeOffset", 0))])):
            put(node, name, value)
        # Above its card, so that it covers nothing in the usual one-row chain.
        put(node, "Y", (card.get("y").data if card.get("y") is not None else 0) - 220)
        self.add(graph.get("nodes"), card, node)
        edges = graph.items("connections")
        end, port = ("targetNodeId", "targetPortId") if before else ("sourceNodeId", "sourcePortId")
        moved = [edge for edge in edges if edge.text(end) and saved.guid(edge.text(end)) == owner and
                 (edge.text(port) or (takes if before else gives)) == (takes if before else gives)]
        for edge in moved:
            self.replace(edge.get(end), identity)
        link = {"SourceNodeId": identity, "TargetNodeId": owner, "TargetPortId": takes, "SourcePortId": gives}
        if not before:
            link["SourceNodeId"], link["TargetNodeId"] = owner, identity
        self.add(graph.get("connections"), edges[-1] if edges else None, link)

    def add(self, items, after, data):
        """A new element behind `after`, in the file's layout."""
        if after is None:
            self.replace(items, [data])
            return
        line = self.text[self.text.rfind("\n", 0, after.start) + 1:after.start]
        own_line = "\n" in self.text and not line.strip()
        self.edits.append((after.end, after.end, "," + (self.newline + line if own_line else "") + self.write(data, after.start)))


def convert(data, drop_history=False):
    """The new bytes and the number of converted Constraints."""
    start = len(saved.BOM) if data.startswith(saved.BOM) else 0
    try:
        text = data[start:].decode("utf-8")
        json.loads(text)
    except (UnicodeDecodeError, json.JSONDecodeError, RecursionError) as problem:
        raise Refused(f"not a JSON file: {problem}")
    try:
        # A file without the fields needs nothing, whatever its history is.
        if not Converter(text, drop_history, False).run()[1]:
            return data, 0
        text, count = Converter(text, drop_history, True).run()
    except (KeyError, TypeError, ValueError, AttributeError, IndexError, StopIteration) as problem:
        raise Refused(f"a Constraint is not in the saved form: {problem!r}")
    return data[:start] + text.encode("utf-8"), count


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+")
    parser.add_argument("--dry-run", action="store_true", help="list what would change and write nothing")
    parser.add_argument("--drop-history", action="store_true", help="forget the undo steps of files whose history is partly compressed")
    options = parser.parse_args()
    results, refused, total = [], 0, 0
    for file in saved.files(options.paths):
        total += 1
        try:
            result, count = convert(file.read_bytes(), options.drop_history)
            if count:
                results.append((file, result, count))
        except Refused as problem:
            refused += 1
            print(f"{file}: {problem}", file=sys.stderr)
    for file, _, count in results:
        print(f"{file}: {count} Constraints")
    if refused:
        print(f"{refused} of {total} files refused; nothing was written.", file=sys.stderr)
        return 1
    if not options.dry_run:
        for file, result, _ in results:
            temporary = file.with_name(file.name + ".converting")
            with open(temporary, "xb") as stream:
                stream.write(result)
            os.replace(temporary, file)
    print(f"{len(results)} of {total} files {'would change' if options.dry_run else 'changed'}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
