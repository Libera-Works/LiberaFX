"""Which nodes an operation of Editor/Assets/Vm/Operations.json is (its "nodes"), read and checked against the definitions in Editor/Assets/Nodes.

`read` gives the nodes of one target with what its instruction reads. Every mistake names the file, the entry and the nearest known name. Used by Tools/Write-VmOperations.py."""
import difflib
import json

from .vm_catalogue import Problem

ENTRY_KEYS = {"node", "inputs", "uses"}
SPACE = "LiberaFx"
# What an entry says in "uses": the word, and its name in Converter/Ir (IrUseKind), before the name of what is read or written.
USES = {"reads": "ReadsAttribute", "writes": "WritesAttribute", "uniform": "Uniform"}
PICTURE = "libera.nodes.image/"  # before the name of the row in "pixelOperator" (ProceduralPixelGraph.OperatorPrefix)
OTHERS = ("reads others", "ReadsOthers")
# What a call of the CPU can name there: the attributes of a CPU particle (Custom: a channel by its number), and the numbers that Core gives.
ATTRIBUTES = ("Position", "Velocity", "Color", "Size", "Lifetime", "Age", "Id", "Seed", "Custom")
UNIFORMS = ("deltaTime", "spawnIndex")
OUTPUT_LANES = ("x", "y", "z", "w")  # the pins of a node that gives the lanes of a vector
# The type of the CPU's VM of a pin, and of a value.
PINS = {"Float": "Float", "Bool": "Float", "Int32": "Int32", "FloatX2": "Float2", "FloatX3": "Float3", "FloatX4": "Float4", "Color": "Float4",
        "Matrix3x3": "Matrix3x3", "Matrix3x4": "Matrix3x4", "Matrix4x4": "Matrix4x4"}
VALUES = {"float": "Float", "bool": "Float", "int": "Int32", "vector2": "Float2", "vector3": "Float3", "vector4": "Float4", "color": "Float4"}
CALLS = {"CallParameter": "parameter", "CallSignal": "signal"}  # and the 'execution' of their nodes
MATRICES = ("Matrix3x3", "Matrix3x4", "Matrix4x4")
ANY_MATRIX = "Matrix"  # a pin that takes each of them
LANES = "lanes"        # a text that chooses a lane for each lane of the result


def nearest(name: str, known) -> str:
    """'. The nearest known name is X', or nothing when there is nothing to choose from."""
    found = difflib.get_close_matches(str(name), sorted(known), 1, 0)
    return f". The nearest known name is '{found[0]}'" if found else ""


def definitions(folder) -> dict:
    """The standard nodes by their names."""
    found = {}
    for path in sorted(folder.glob("*.json")):
        node = json.loads(path.read_text(encoding="utf-8-sig"))
        if node.get("namespace") == SPACE:
            found[node["kind"]] = node
    return found


def _numeric(ports) -> list[dict]:
    return [port for port in ports or [] if port.get("category", "Parameter") == "Parameter"]


class _Node:
    """One entry of the list, with the pins and values of its definition."""

    def __init__(self, where: str, entry, known: dict):
        self.where = where
        alone = isinstance(entry, str)
        self.require(alone or isinstance(entry, dict) and isinstance(entry.get("node"), str), "an entry is the name of a node, or an object with 'node'")
        self.entry = {"node": entry} if alone else entry
        self.name = self.entry["node"]
        self.where = f"{where}, '{self.name}'"
        for key in self.entry.keys() - ENTRY_KEYS:
            self.known(key, ENTRY_KEYS, f"unknown word '{key}'")
        self.known(self.name, known, "there is no such standard node")
        self.node = known[self.name]
        self.pins = {port["id"]: port for port in _numeric(self.node.get("inputPorts"))}
        self.values = {value["id"]: value for value in self.node.get("parameters", [])}
        self.runtime = (self.node.get("runtime") or {}).get("execution")
        self.operands = self._operands()
        self.uses = [self._use(text) for text in self._texts("uses")]

    def require(self, condition, message: str) -> None:
        if not condition:
            raise Problem(f"Operations.json: {self.where}: {message}")

    def known(self, name: str, names, message: str) -> None:
        if name not in names:
            self.require(False, message + nearest(name, names))

    def _texts(self, key: str) -> list[str]:
        found = self.entry.get(key, [])
        self.require(isinstance(found, list) and all(isinstance(item, str) for item in found) and (found or key not in self.entry), f"'{key}' is a list of texts")
        self.require(len(set(found)) == len(found), f"'{key}' names something twice")
        return found

    def _operands(self) -> list[tuple]:
        """For each operand: its pin ('' is the pin without a name, None is no pin), its value or None, its type."""
        names = self._texts("inputs") or list(self.pins) or [name for name in ("value",) if name in self.values]
        known = self.pins.keys() | self.values.keys()
        found = []
        for name in names:
            self.known(name, known, f"it has no pin and no value '{name}'")
            pin, value = name if name in self.pins else None, name if name in self.values else None
            if pin is None:  # the wire of a value: the pin without a name, or the one pin that is no operand itself
                if self.node.get("inputPorts") is None:
                    pin = "" if len(names) == 1 else None
                elif len(self.pins) == 1 and not self.pins.keys() & set(names):
                    pin = next(iter(self.pins))
            found.append((pin, value, self._type(name)))
        return found

    def _type(self, name: str) -> str:
        if name in self.pins:
            return self._pin_type(self.pins[name].get("portType") or self.node["portType"])
        kind = self.values[name]["type"]
        return LANES if kind == "string" else "Int32" if kind.startswith("enum:") else VALUES.get(kind, kind)

    @staticmethod
    def _pin_type(port: str) -> str:
        return PINS.get(port, "Int32" if port.startswith("enum:") else port)

    def results(self) -> list[str]:
        ports = self.node.get("outputPorts")
        return [self._pin_type(port.get("portType") or self.node["portType"]) for port in _numeric(ports)] if ports is not None else [self._pin_type(self.node["portType"])]

    def _use(self, text: str) -> tuple:
        if text == OTHERS[0]:
            return OTHERS[1], None
        word, _, name = text.partition(" ")
        self.require(word in USES and name.isidentifier(), f"'{text}' in 'uses' is not '{OTHERS[0]}', and not one of {', '.join(USES)} with a name")
        self.known(name, UNIFORMS if word == "uniform" else ATTRIBUTES, f"'uses' has an unknown name, '{name}'")
        return USES[word], name

    def arrange(self, wanted: list[str]) -> bool:
        """Operand i is the pin with the name of input i of the operation, wherever it stands in the node's file. An entry with "inputs" says the order itself. False: the names do not fit."""
        names = [value if pin is None else pin for pin, value, _ in self.operands]
        if len(names) < 2 or "inputs" in self.entry:
            return True
        if set(names) != set(wanted[:len(names)]):
            return False
        self.operands.sort(key=lambda operand: wanted.index(operand[1] if operand[0] is None else operand[0]))
        return True

    def outputs(self, wanted) -> None:
        """Several outputs are found by their places, so their names must be those of the operation, in its order."""
        names = [port["id"] for port in _numeric(self.node.get("outputPorts"))]
        self.require(len(names) < 2 or tuple(names[:len(wanted)]) == tuple(wanted)[:len(names)], f"its outputs are {', '.join(names)}, and the operation gives {', '.join(wanted)}")

    def forms(self, all_forms: list[dict]) -> list[str]:
        """The instructions of the table that fit the types; a pin for any matrix leaves one for each type of matrix."""
        types, results = [operand[2] for operand in self.operands], self.results()
        needed = {len(form["cpuInputs"]) for form in all_forms}
        self.require(len(types) in needed, f"it gives {len(types)} operands, and the operation takes {' or '.join(map(str, sorted(needed)))}")

        def same(given: str, wanted: str) -> bool:
            return given in (wanted, LANES) or given == ANY_MATRIX and wanted in MATRICES

        def fits(form: dict) -> bool:
            # A matrix with fewer rows takes fewer operands; no other form may leave one out. A node may have more results than the form.
            fewer = len(form["cpuInputs"]) < len(types) and ANY_MATRIX in results
            return (fewer or len(form["cpuInputs"]) == len(types)) and all(map(same, types, form["cpuInputs"])) and \
                0 < len(form["cpuOutputs"]) <= len(results) and all(map(same, results, form["cpuOutputs"]))

        fitting = [form for form in all_forms if fits(form)]
        # Of two forms with the same operands, the one that gives more of the node's results.
        found = [form for form in fitting if not any(other["cpuInputs"] == form["cpuInputs"] and len(other["cpuOutputs"]) > len(form["cpuOutputs"]) for other in fitting)]
        self.require(found, f"no form of the operation takes ({', '.join(types)}) and gives ({', '.join(results)})")
        taken = [tuple(form["cpuInputs"]) + (() if ANY_MATRIX in types else tuple(form["cpuOutputs"])) for form in found]
        self.require(len(found) == 1 or ANY_MATRIX in types + results and len(set(taken)) == len(taken), f"more than one form fits: {', '.join(form['id'] for form in found)}")
        return [form["id"] for form in found]


def read(catalogue, known: dict, target: str = "cpu", operators: dict | None = None) -> list[dict]:
    """The nodes of a target in the order of the catalogue: kind, type id, operation, operands, the names of its instructions, uses.
    For the GPU: kind, operator, operands. `operators` are those of Converter/Gpu.Nodes/operators.json, by name.
    For a picture: kind, row (its "pixelOperator" without the pack), step, operands as the numbers of its pins."""
    found, owner = [], {}
    for entry in catalogue.operations:
        if "nodes" in entry and "cpu" not in entry and "gpu" not in entry:
            raise Problem(f"Operations.json: {entry['id']}: 'nodes' beside the targets is for the CPU and the GPU, which do not have this operation. The nodes of a picture stand under 'picture'")
        here = entry.get(target, {})
        # The graph of a picture has nodes of its own, so those of the operation itself are only for the CPU and the GPU.
        for part, where in ((entry.get("nodes", []) if target in entry and target != "picture" else [], entry["id"]), (here.get("nodes", []), f"{entry['id']}, {target}")):
            if not isinstance(part, list):
                raise Problem(f"Operations.json: {where}: 'nodes' is a list")
            for item in part:
                node = _Node(f"{where}, nodes", item, known)
                node.require(node.name not in owner, f"the node is there twice, also in {owner.get(node.name)}")
                owner[node.name] = f"{where}, nodes"
                wanted = [name for name, _, _ in catalogue.inputs(entry)]
                named = (here.get("as") or entry["id"]) in CALLS or node.arrange(wanted)
                if target == "gpu":
                    found.append({"kind": node.name, **_gpu(node, entry, catalogue, operators)})
                elif target == "picture":
                    found.append({"kind": node.name, **_picture(node, entry, catalogue)})
                else:
                    found.append({"kind": node.name, "typeId": node.node["typeId"], "op": entry["id"], "uses": node.uses, **_cpu(node, entry, here, catalogue)})
                # Last, as a mistake in the number or in the types of the operands says more.
                node.require(named, f"its pins are {', '.join(node.pins)}, and the operation takes {', '.join(wanted)}: name the pins in that order in 'inputs'")
    return found


def _gpu(node: _Node, entry: dict, catalogue, operators: dict) -> dict:
    """A node that is one operator of a GPU Render Graph."""
    name = entry["gpu"].get("name", entry["id"])
    operator = operators.get(name)
    node.require(operator, f"operators.json has no operator '{name}'")
    node.require(operator["renderGraph"], f"a GPU Render Graph may not use the operator '{name}' (renderGraph)")
    node.require(not node.uses, "only a call of the CPU has 'uses'")
    least, most = operator["minInputs"], operator["maxInputs"]
    node.require(least <= len(node.operands) <= most, f"it gives {len(node.operands)} operands, and the operator takes {least if least == most else f'{least} to {most}'}")
    for (pin, value, kind), (operand, _, allowed) in zip(node.operands, catalogue.inputs(entry)):
        node.require(pin, f"'{value}' has no pin: the operands of the GPU are pins")
        _fits(node, pin, kind, operand, allowed, entry, catalogue)
    return {"op": name, "operands": [operand[:2] for operand in node.operands]}


def _fits(node: _Node, pin: str, kind: str, operand: str, allowed: str, entry: dict, catalogue) -> None:
    kind = {"Int32": "Int"}.get(kind, kind)
    node.require(kind in catalogue.members(allowed, entry["id"]) or kind == "Float" and allowed in catalogue.families, f"the pin '{pin}' is {kind}, and the operand '{operand}' takes {allowed}")


def _picture(node: _Node, entry: dict, catalogue) -> dict:
    """A node of a picture that is exactly one step. One with values, a condition or a second step is made in PixelProgramCompiler.Make."""
    row = node.node.get("pixelOperator") or ""
    node.require(row.startswith(PICTURE), "it is no node of a picture ('pixelOperator')")
    node.require("number" in entry["picture"], "a picture has no step for this operation")
    node.require(not node.uses, "only a call of the CPU has 'uses'")
    node.require(not node.values, f"it has the value '{next(iter(node.values), None)}', and a node that is one step has only pins")
    node.require(len(node.results()) == 1, "a node that is one step has one result")
    declared, pins = catalogue.inputs(entry), list(node.pins)
    least = sum(not mark for _, mark, _ in declared)
    node.require(least <= len(node.operands) <= len(declared), f"it gives {len(node.operands)} operands, and the step takes {least if least == len(declared) else f'{least} to {len(declared)}'}")
    for (pin, _, kind), (operand, _, allowed) in zip(node.operands, declared):
        if kind != "Float":  # one number stands in all four lanes
            _fits(node, pin, kind, operand, allowed, entry, catalogue)
    return {"row": row[len(PICTURE):], "step": entry["picture"].get("name", entry["id"]), "operands": [pins.index(pin) for pin, _, _ in node.operands]}


def _cpu(node: _Node, entry: dict, cpu: dict, catalogue) -> dict:
    call = cpu.get("as") or entry["id"]
    if call in CALLS:
        execution = CALLS[call]
        node.require(node.runtime == execution, f"a call needs a node whose 'runtime' has the execution '{execution}'")
        node.require(node.uses and "inputs" not in node.entry, "a node with a 'runtime' is a call by its own file; here stand only its 'uses'")
        reads = [name for kind, name in node.uses if kind == "ReadsAttribute"]
        node.require(not reads or entry["id"] != "CallParameter", f"a call that gives the attribute '{next(iter(reads), None)}' stands under ReadAttribute")
        return {"operands": [], "forms": [call]}
    node.require(node.runtime is None, "a node with a 'runtime' is a call, and no operation of the table")
    node.require(not node.uses, "only a call has 'uses'")
    if "forms" in cpu:
        forms = node.forms([form for form in catalogue.table if form["op"] == entry["id"]])
        given = next(form["outputs"] for form in catalogue.table if form["id"] == forms[0])
        if len(given) > 1:
            node.outputs([name for name, _ in given])
    else:
        declared = catalogue.inputs(entry)
        least, most = sum(not mark for _, mark, _ in declared), len(declared)
        node.require(least <= len(node.operands) <= most, f"it gives {len(node.operands)} operands, and the operation takes {least if least == most else f'{least} to {most}'}")
        node.require("number" in cpu or cpu.get("place"), "the CPU has no instruction for this operation")
        forms = [entry["id"]] if "number" in cpu else []
        node.outputs(OUTPUT_LANES)
    return {"operands": [operand[:2] for operand in node.operands], "forms": forms}


def check_calls(catalogue, known: dict) -> None:
    """A call gives its pins to Core's function in the order of the node's file, and no name goes with them. So the catalogue has that order too ("pins"; behind '->' the outputs, when there are
    several), and a pin that moves in the file is refused. Each call of a Signal also says what it uses, or why it has nothing to say ("noUses")."""
    for operation, execution in CALLS.items():
        call = next(entry for entry in catalogue.operations if entry["id"] == operation)["cpu"]
        calls = {name: node for name, node in known.items() if (node.get("runtime") or {}).get("execution") == execution}
        lines = {}
        for key in ("pins", "noUses") if execution == "signal" else ("pins",):
            lines[key] = {}
            for line, names in call[key].items():
                for name in names:
                    where = f"Operations.json: {operation}, {key}, '{name}'"
                    if name not in calls:
                        raise Problem(f"{where}: no standard node with this name is such a call{nearest(name, calls)}")
                    if name in lines[key]:
                        raise Problem(f"{where}: it is there twice")
                    lines[key][name] = line
        for name, node in sorted(calls.items()):
            inputs, outputs = ([port["id"] for port in _numeric(node.get(side))] for side in ("inputPorts", "outputPorts"))
            order = ", ".join(inputs) + (f" -> {', '.join(outputs)}" if len(outputs) > 1 else "")
            line = lines["pins"].get(name)
            if line is None and max(len(inputs), len(outputs)) > 1:
                raise Problem(f"Operations.json: {operation}, pins: '{name}' has no line. Write it under '{order}' when that is the order of Core's function")
            if line not in (None, order):
                raise Problem(f"Operations.json: {operation}, pins, '{name}': the line says {line}, and its file has {order}. Core's function takes them in the order of the file")
        if execution == "signal":
            used = {item["node"] for item in call["nodes"]}
            for name in sorted(calls.keys() ^ (used | lines["noUses"].keys()) | used & lines["noUses"].keys()):
                raise Problem(f"Operations.json: {operation}: '{name}' needs one answer: what it uses ('nodes'), or under 'noUses' why there is nothing to say")


def ahead(catalogue, known: dict) -> dict[str, bool]:
    """The calls of which a fixed one may be calculated while a package is made ("ahead" of CallParameter), and whether a 0 among its results can stand for a wrong value, of which the author is told
    ("aheadUnlessZero"). Each call needs an answer with its reason; one with "uses" has it there."""
    call = next(entry for entry in catalogue.operations if entry["id"] == "CallParameter")["cpu"]
    answers = {name: "uses" for entry in catalogue.operations for name in (item["node"] for item in entry.get("cpu", {}).get("nodes", []) if isinstance(item, dict) and "uses" in item)}
    calls = {name for name, node in known.items() if (node.get("runtime") or {}).get("execution") == "parameter"}
    for key in ("ahead", "aheadUnlessZero", "notAhead"):
        for why, names in call[key].items():
            for name in names:
                where = f"Operations.json: CallParameter, {key}, '{name}'"
                if name not in calls:
                    raise Problem(f"{where}: no standard node with this name is a call{nearest(name, calls)}")
                if name in answers:
                    raise Problem(f"{where}: it has an answer already, in '{answers[name]}'")
                answers[name] = why
    for name in sorted(calls - answers.keys()):
        raise Problem(f"Operations.json: CallParameter: '{name}' is a call and has no answer. Write it under 'ahead' when only its inputs decide its value (no state, no random number, nothing from outside), under 'aheadUnlessZero' when it also replaces a wrong value with 0, else under 'notAhead'")
    return {name: key != "ahead" for key in ("ahead", "aheadUnlessZero") for names in call[key].values() for name in names}


def render_csharp(nodes: list[dict], may_ahead: dict[str, bool]) -> list[str]:
    """The class VmNodes of Converter/Cpu/VmOperations.generated.cs."""
    def text(value) -> str:
        return "null" if value is None else f'"{value}"'

    lines = ["", "/// <summary>#648: the nodes that are an operation of the CPU, by their kinds (\"nodes\" in the catalogue).</summary>", "internal static partial class VmNodes", "{",
             "    private static VmNode[] Read() =>", "    ["]
    for node in nodes:
        operands = ", ".join(f"new({text(pin)}, {text(value)})" for pin, value in node["operands"])
        forms = ", ".join(f"VmOp.{form}" for form in node["forms"])
        uses = ", ".join(f"new(IrUseKind.{kind}{'' if name is None else f', {text(name)}'})" for kind, name in node["uses"])
        lines.append(f'        new("{node["kind"]}", new("{node["typeId"]}"), IrOp.{node["op"]}, [{operands}], [{forms}], [{uses}]),')
    return [*lines, "    ];", "",
            "    /// <summary>The type ids of the calls that may be calculated ahead (\"ahead\" in the catalogue). True: a 0 in the result can stand for a wrong value, of which the author is told in play.</summary>",
            "    public static readonly Dictionary<Guid, bool> Ahead = new()", "    {", *(f'        [new("{type_id}")] = {str(zero).lower()},' for type_id, zero in may_ahead.items()), "    };", "}"]
