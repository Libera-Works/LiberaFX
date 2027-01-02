"""The catalogue of Pyxis operations, Editor/Assets/Vm/Operations.json (docs/design/foundation-2.md, section 3.2), read and checked.

`load` gives a Catalogue: the operations, and for each target what its tables need. Used by Tools/Write-VmOperations.py (the tables), Tools/Write-VmFormulas.py and
Tools/liberatools/gpu_operators.py (the numbers)."""
import json
import re

# What the converter's passes know about an operation: the flags of Converter/Ir/IrOperation.cs.
FLAGS = ("laneByLane", "readsParticle", "readsOutside", "hasEffect", "idempotent", "constant", "lane", "noValue", "passesOn", "follows")
KEYS = {"id", "inputs", "result", "flags", "comment", "nodes", "cpu", "gpu", "picture"}
TARGET_KEYS = {"cpu": {"flags", "nodes", "forms", "group", "number", "operands", "as", "place", "ahead", "aheadUnlessZero", "notAhead", "pins", "noUses"}, "gpu": {"flags", "nodes", "number", "name", "operator", "inPackets", "comment", "vela"},
               "picture": {"flags", "nodes", "number", "name", "comment", "place", "atExport"}}
MAX_CPU_INPUTS = MAX_CPU_OUTPUTS = 4
IDENTIFIER = re.compile(r"[A-Z][A-Za-z0-9]*")
VALUE = re.compile(r"(?:([A-Za-z][A-Za-z0-9]*)(\?|\.\.\.)?: )?([A-Z][A-Za-z0-9]*)")
FORM = re.compile(r"(\d+) ([A-Za-z][A-Za-z0-9]*): (.+?) -> (.+?)(?: \[([A-Za-z0-9]+)\])?")
PACK_NUMBERS = 1024  # from here on the numbers of GPU operators belong to the node packs of projects (docs/design/shared-contracts.md, 8.6)
SHARED_WITH_PICTURES = 1000  # a picture's step below this number is the GPU's instruction


class Problem(ValueError):
    """The catalogue is wrong."""


def require(condition, message: str) -> None:
    if not condition:
        raise Problem(f"Operations.json: {message}")


def alignment(words: int) -> int:
    return 4 if words >= 3 else words


def load(path) -> "Catalogue":
    return Catalogue(json.loads(path.read_text(encoding="utf-8")))


class Catalogue:
    def __init__(self, data: dict):
        self.types = data["types"]
        self.type = {entry["id"]: entry for entry in self.types}
        self.families = data["families"]
        self.operations = data["operations"]
        for name, members in self.families.items():
            require(name not in self.type and all(member in self.type for member in members), f"family {name}")
        ids = set()
        for entry in self.operations:
            require(IDENTIFIER.fullmatch(entry.get("id", "")) and entry["id"] not in ids, f"no valid id, or one that is there twice: {entry.get('id')}")
            ids.add(entry["id"])
            where = entry["id"]
            require(not entry.keys() - KEYS, f"{where}: unknown {', '.join(sorted(entry.keys() - KEYS))}")
            targets = [target for target in TARGET_KEYS if target in entry]
            require(targets, f"{where}: no target has it")
            for target in targets:
                unknown = entry[target].keys() - TARGET_KEYS[target]
                require(not unknown, f"{where}, {target}: unknown {', '.join(sorted(unknown))}")
            for part in [entry, *(entry[target] for target in targets)]:
                require(not set(part.get("flags", [])) - set(FLAGS), f"{where}: unknown flags in {part.get('flags')}")
            self.inputs(entry)
            self.results(entry)
        self.table, self.system = self._cpu()
        self.gpu, self.without_instruction = self._gpu(data["gpuWithoutInstruction"]["operators"])
        self.pictures = self._pictures()

    # ---- Types
    def members(self, name: str, where: str) -> list[str]:
        """The types that a type or a family stands for."""
        require(name in self.type or name in self.families, f"{where}: unknown type {name}")
        return [name] if name in self.type else self.families[name]

    def values(self, text: str, where: str) -> list[tuple[str, str, str]]:
        """name, '' or '?' or '...', and type or family of each value of a list."""
        found = []
        for item in text.split(", ") if text else []:
            match = VALUE.fullmatch(item)
            require(match, f"{where}: '{item}' is not 'name: type'")
            self.members(match[3], where)
            found.append((match[1] or "value", match[2] or "", match[3]))
        return found

    def inputs(self, entry: dict):
        return self.values(entry.get("inputs", ""), entry["id"])

    def results(self, entry: dict):
        found = self.values(entry.get("result", ""), entry["id"])
        require(len(found) <= 1, f"{entry['id']}: more than one result")
        return found

    # ---- Targets
    @staticmethod
    def flags(entry: dict, target: str) -> list[str]:
        """What a pass knows of the operation on a target, in the order of FLAGS."""
        own = {*entry.get("flags", []), *entry[target].get("flags", [])}
        return [flag for flag in FLAGS if flag in own]

    def cpu_types(self) -> list[tuple[str, int, str]]:
        """name, words and the Pyxis type of each type of the CPU's VM, by its number from 1."""
        numbers = {}
        for entry in self.types:
            if "cpu" in entry:
                numbers.setdefault(entry["cpu"]["number"], (entry["cpu"]["name"], entry["words"], entry["id"]))
                require(numbers[entry["cpu"]["number"]][:2] == (entry["cpu"]["name"], entry["words"]), f"type {entry['id']}: its CPU type is another one's")
        require(sorted(numbers) == list(range(1, len(numbers) + 1)), "the numbers of the CPU's types have a gap")
        return [numbers[number] for number in sorted(numbers)]

    def cpu_type(self, name: str, where: str) -> dict:
        require("cpu" in self.type.get(name, {}), f"{where}: the CPU has no type {name}")
        return self.type[name]["cpu"]

    def _cpu(self):
        table, system = [], []
        for entry in self.operations:
            cpu = entry.get("cpu", {})
            for text in cpu.get("forms", []):
                match = FORM.fullmatch(text)
                require(match, f"{entry['id']}: bad form '{text}'")
                number, name, group, where = int(match[1]), match[2], match[5] or cpu.get("group", entry["id"]), match[2]
                inputs = [value[2] for value in self.values(match[3], where)]
                results = [(value[0], value[2]) for value in self.values(match[4], where)]
                require(len(inputs) <= MAX_CPU_INPUTS and len(results) <= MAX_CPU_OUTPUTS, f"{where}: at most {MAX_CPU_INPUTS} inputs and {MAX_CPU_OUTPUTS} results")
                self._fits(entry, inputs, results[0][1], where)
                offsets, cursor = [], 0
                for _, type_name in results:
                    self.cpu_type(type_name, where)
                    words = self.type[type_name]["words"]
                    cursor = (cursor + alignment(words) - 1) // alignment(words) * alignment(words)
                    offsets.append(cursor)
                    cursor += words
                table.append({"number": number, "id": name, "op": entry["id"], "operation": group, "inputs": inputs, "outputs": results, "offsets": offsets, "resultWords": cursor,
                              "inputWords": sum(self.type[type_name]["words"] for type_name in inputs), "cpuInputs": [self.cpu_type(type_name, where)["name"] for type_name in inputs],
                              "cpuOutputs": [self.cpu_type(type_name, where)["name"] for _, type_name in results], "flags": self.flags(entry, "cpu")})
            if "number" in cpu:
                require("forms" not in cpu and "operands" in cpu, f"{entry['id']}: an instruction outside of the CPU's table has operands and no forms")
                system.append({"number": cpu["number"], "id": entry["id"], "op": entry["id"], "flags": self.flags(entry, "cpu")})
        table.sort(key=lambda item: item["number"])
        system.sort(key=lambda item: item["number"])
        require([item["number"] for item in table + system] == list(range(1, len(table) + len(system) + 1)),
                "the CPU's numbers have a gap or a double, or one outside of the table stands before its end")
        names = [item["id"] for item in table + system]
        require(len(set(names)) == len(names), "two CPU instructions have one name")
        for entry in self.operations:
            require(entry.get("cpu", {}).get("as") in (None, *names), f"{entry['id']}: 'as' names no CPU instruction")
        return table, system

    def _fits(self, entry: dict, inputs: list[str], result: str, where: str) -> None:
        """A form must be one that the operation allows."""
        declared = self.inputs(entry)
        least = sum(not mark for _, mark, _ in declared)
        require(least <= len(inputs) <= len(declared), f"{where}: {len(inputs)} inputs do not fit {entry['id']}")
        for type_name, (name, _, allowed) in zip(inputs, declared):
            members = self.members(allowed, where)
            require(type_name in members or type_name == "Float" and allowed in self.families, f"{where}: {type_name} does not fit the input {name} of {entry['id']}")
        require(any(result in self.members(allowed, where) for _, _, allowed in self.results(entry)), f"{where}: {result} does not fit the result of {entry['id']}")

    def cpu_twin(self, entry: dict) -> str:
        """The CPU's operation of the same meaning, as the tests of CPU against GPU name it: the group of its forms, or the one form."""
        cpu = entry.get("cpu", {})
        return "" if "forms" not in cpu else cpu["group"] and FORM.fullmatch(cpu["forms"][0])[2] if "group" in cpu else entry["id"]

    def _gpu(self, replaced: list[dict]):
        found = []
        for entry in self.operations:
            if "gpu" not in entry:
                continue
            gpu = entry["gpu"]
            found.append({"op": gpu["number"], "id": gpu.get("name", entry["id"]), "pyxis": entry["id"], "flags": self.flags(entry, "gpu"), "cpu": self.cpu_twin(entry),
                          "operator": gpu.get("operator", True), "inPackets": gpu.get("inPackets", True), "comment": gpu.get("comment", "")})
        found.sort(key=lambda item: item["op"])
        without = [{"op": item["number"], "id": item["name"]} for item in replaced]
        for item in found + without:
            require(0 <= item["op"] < PACK_NUMBERS, f"{item['id']}: the GPU number {item['op']} is not in 0..{PACK_NUMBERS - 1}")
        for key in ("op", "id"):
            values = [item[key] for item in found + without]
            require(len(set(values)) == len(values), "two GPU operators have one number or one name")
        return found, without

    def _pictures(self):
        gpu = {item["pyxis"]: item["op"] for item in self.gpu}
        found = []
        for entry in self.operations:
            if "number" not in entry.get("picture", {}):
                continue
            picture = entry["picture"]
            number = picture["number"]
            require(number >= SHARED_WITH_PICTURES or gpu.get(entry["id"]) == number, f"{entry['id']}: a picture's number below {SHARED_WITH_PICTURES} is the GPU's")
            found.append({"number": number, "id": picture.get("name", entry["id"]), "op": entry["id"], "flags": self.flags(entry, "picture"), "comment": picture.get("comment", ""), "atExport": picture.get("atExport", False)})
        found.sort(key=lambda item: item["number"])
        for key in ("number", "id"):
            values = [item[key] for item in found]
            require(len(set(values)) == len(values), "two steps of a picture have one number or one name")
        return found

    def gpu_numbers(self) -> dict:
        """The numbers of the GPU's instructions, and of the operators that the converter replaces, for gpu_operators.py."""
        return {"opcodes": self.gpu, "withoutInstruction": self.without_instruction}
