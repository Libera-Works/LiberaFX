"""#193: brings the Constraints of saved projects into their present form.

    python Tools/Convert-Constraints.py [--dry-run] [--drop-history] <file or folder> ...

A folder is searched for .lfxproj, .lfxgroup and .lfxmodule files (not through links).

1. The Constraint Solver and the Constraint Shapes of a CPU particle leave its Update stage for the particle's own Constraint
graph: the shapes in the order the Signal reached them, then the solver. What came after them in the chain is wired to what
came before. A card that Update's event does not reach through Then pins, or that sits in a group, is refused by name: in the
Constraint graph it would always run.

2. "collidePlane", "planeNormal" and "planeOffset" leave the Constraint Solver (CPU particles), the Constrain Points card
(Point Sets) and the Constraints section (GPU particles). Where the plane was on, the same plane comes back as a Constraint Shape: a card in the same chain,
or an entry of the GPU section's "shapes".

The saved edit history is converted with the document. Every other byte, the line endings and a byte order mark stay. All files are checked before one is written: a file this script cannot convert stops the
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
        if card.text("portType") == "ConstraintSolver":
            takes, gives = "shapes", None
        owner = saved.guid(card.text("id"))
        identity = str(uuid.UUID(bytes=hashlib.sha256(f"LiberaFx.ConstraintPlane.v1:{owner}".encode()).digest()[:16]))
        node = self.raw(card)
        for name, value in (("Id", identity), ("Kind", kind), ("Name", "Constraint Shape"), ("ChildGraph", None), ("PortType", "Constraint" if gives is None else card.text("portType")), ("Parameters", [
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


PARTICLE, UPDATE, EVENT, SOLVER, SHAPE = "CpuParticle", "CpuParticleUpdate", "CpuParticleStageEvent", "CpuParticleConstraintSolver", "CpuParticleConstraintShape"
CPU = "7c7e1000-2521-4bdb-b8a0-210000000"
CPU_IDS = {CPU + "001": PARTICLE, CPU + "003": UPDATE, CPU + "005": EVENT, CPU + "0c0": SOLVER, CPU + "0c3": SHAPE}
LAYER = "ParticleConstraintLayer"


def cpu_kind(node):
    kind = node.text("kind") or ""
    return CPU_IDS.get(kind.lower(), kind)


class Layers(Converter):
    """Step 1: the cards of Update move into the particle's Constraint graph."""

    def visit(self, value):
        if isinstance(value.data, str) and SOLVER in value.data:
            raise Refused("a Constraint inside a text value is not converted")
        if isinstance(value.data, list):
            for element in value.data:
                self.visit(element)
        elif isinstance(value.data, dict):
            if self.histories and value.items("archives"):
                self.history(value)
            elif value.items("nodes") and value.get("connections") is not None:
                self.graph(value)
                for name, member in value.data.items():
                    if name not in ("nodes", "connections"):
                        self.visit(member)
            else:
                for member in value.data.values():
                    self.visit(member)

    def graph(self, graph):
        for node in graph.items("nodes"):
            kind, child = cpu_kind(node), node.get("childGraph")
            if kind in (SOLVER, SHAPE):
                raise Refused(f"'{node.text('name')}' is not in the Update stage of a CPU particle itself. Move it there first")
            if child is None:
                continue
            update = next((stage.get("childGraph") for stage in child.items("nodes") if cpu_kind(stage) == UPDATE), None) if kind == PARTICLE else None
            if update is not None and any(cpu_kind(card) in (SOLVER, SHAPE) for card in update.items("nodes")):
                self.particle(node, child, update)
            for inner in child.items("nodes"):
                if inner.get("childGraph") is not None and cpu_kind(inner) != LAYER:
                    (self.stage if inner.get("childGraph") is update else self.graph)(inner.get("childGraph"))

    def stage(self, update):
        """The groups in Update: no card may hide there."""
        for node in update.items("nodes"):
            if node.get("childGraph") is not None:
                self.graph(node.get("childGraph"))

    def particle(self, particle, child, update):
        nodes = {saved.guid(node.text("id")): node for node in update.items("nodes")}
        cards = {name for name, node in nodes.items() if cpu_kind(node) in (SOLVER, SHAPE)}
        edges = update.items("connections")
        ends = [(saved.guid(edge.text("sourceNodeId")), saved.guid(edge.text("targetNodeId"))) for edge in edges]
        order, seen = [], set()

        def walk(at):
            if at not in seen:
                seen.add(at)
                order.append(at)
                for edge, (source, target) in zip(edges, ends):
                    if source == at and edge.text("targetPortId") == "signal" and (edge.text("sourcePortId") or "then") == "then":
                        walk(target)
        for name, node in nodes.items():
            if cpu_kind(node) == EVENT:
                walk(name)
        for card in sorted(cards - seen, key=list(nodes).index):
            raise Refused(f"'{nodes[card].text('name')}' in '{particle.text('name')}' does not hang on Then pins from the Update event. "
                          "In the Constraint graph it would always run: wire it behind Particle Stage Output, or remove it")
        if sum(cpu_kind(nodes[card]) == SOLVER for card in cards) > 1:
            raise Refused(f"'{particle.text('name')}' has more than one Constraint Solver. Remove the extra ones")
        before = {}
        for edge, (source, target) in zip(edges, ends):
            if target in cards:
                if target in before:
                    raise Refused(f"'{nodes[target].text('name')}' has more than one Signal wire. Keep one")
                before[target] = (source, edge)
        gone = []
        for edge, (source, target) in zip(edges, ends):
            if target in cards:
                gone.append(edge)
            elif source in cards:
                while source in cards:
                    source, first = before[source]
                self.replace(edge.get("sourceNodeId"), source)
                if edge.get("sourcePortId") is not None:
                    self.replace(edge.get("sourcePortId"), first.text("sourcePortId") or "then")
        self.remove(update.get("nodes"), [nodes[card] for card in cards])
        self.remove(update.get("connections"), gone)
        line = sorted((name for name in order if name in cards), key=lambda name: cpu_kind(nodes[name]) == SOLVER)
        moved = []
        for name in line:
            card = self.raw(nodes[name])
            put(card, "PortType", "ConstraintSolver" if cpu_kind(nodes[name]) == SOLVER else "Constraint")
            put(card, "PortCategory", "Parameter")
            moved.append(card)
        owner = saved.guid(particle.text("id"))
        layer = saved.node(str(uuid.UUID(bytes=hashlib.sha256(f"LiberaFx.ConstraintLayer.v1:{owner}".encode()).digest()[:16])),
                           LAYER, "Constraint", "Float", None)
        layer["ChildGraph"] = {"Nodes": moved, "Connections": [
            {"SourceNodeId": above, "TargetNodeId": below, "TargetPortId": "shapes", "SourcePortId": None} for above, below in zip(line, line[1:])]}
        self.add(child.get("nodes"), child.items("nodes")[-1], layer)
        self.count += 1

    def remove(self, items, doomed):
        """Takes elements out of an array, each with one comma."""
        if len(doomed) == len(items.data):
            self.replace(items, [])
            return
        kept = [item for item in items.data if not any(item is other for other in doomed)]
        for before, after in zip([None, *kept], [*kept, None]):
            start = items.data.index(before) + 1 if before is not None else 0
            end = items.data.index(after) if after is not None else len(items.data)
            if start < end:
                self.edits.append((items.data[start].start, after.start, "") if after is not None else (before.end, items.data[end - 1].end, ""))


def convert(data, drop_history=False):
    """The new bytes and the number of converted Constraints."""
    start = len(saved.BOM) if data.startswith(saved.BOM) else 0
    try:
        text = data[start:].decode("utf-8")
        json.loads(text)
    except (UnicodeDecodeError, json.JSONDecodeError, RecursionError) as problem:
        raise Refused(f"not a JSON file: {problem}")
    try:
        count = 0
        for step in (Converter, Layers):
            # A file without old Constraints needs nothing, whatever its history is.
            if step(text, drop_history, False).run()[1]:
                text, changes = step(text, drop_history, True).run()
                count += changes
        if not count:
            return data, 0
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
