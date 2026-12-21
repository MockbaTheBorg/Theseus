#!/usr/bin/env python3
"""Copies the KiCad symbols that the modules name into the module folders.

usage: import_symbols.py [--force] KICAD_SYMBOLS_FOLDER [MODULE_FOLDER...]

Each module.json with a "kicad": {"symbol": "Library:Name"} entry gets a symbol.kicad_sym next to
it. Symbols that extend another one are flattened, alternative body styles and metadata are left
out, and the pin numbers are compared with module.json. A symbol made or edited by hand is left alone
unless --force is given (see symbol_files.py).

It also makes the primitive symbols that many chips share, such as a NAND gate, from one unit of a KiCad
symbol: modules/symbols/primitives/NAME.kicad_sym. Their pins are numbered by role: the inputs from top to
bottom, then the outputs, so that each chip can name its own pins for each role (see docs/module-api.md).

Corrections go into the same entry: "names" gives pins other names, by number, or is "ours" for those
of the module; "shapes" gives them other shapes, such as "line", "clock" or "inverted".
"""
import copy
import json
import re
import sys
from pathlib import Path

from symbol_files import may_write, shared, take_force


def parse(text):
    """S-expression to nested lists. Strings keep their quotes, so they can be written back."""
    stack, top = [], []
    for token in re.findall(r'"(?:\\.|[^"\\])*"|[()]|[^\s()"]+', text):
        if token == "(":
            stack.append(top)
            top = []
        elif token == ")":
            stack[-1].append(top)
            top = stack.pop()
        else:
            top.append(token)
    return top[0]


def write(node, depth=0):
    if not isinstance(node, list):
        return node
    if not any(isinstance(n, list) for n in node):
        return "(" + " ".join(node) + ")"
    flat = "(" + " ".join(write(n) for n in node) + ")"
    if len(flat) + depth < 100 and "\n" not in flat:
        return flat
    head = [n for n in node if not isinstance(n, list)]
    rest = [n for n in node if isinstance(n, list)]
    pad = "\n" + "\t" * (depth + 1)
    return "(" + " ".join(head) + "".join(pad + write(n, depth + 1) for n in rest) + "\n" + "\t" * depth + ")"


libraries = {}


def find(folder, library, name):
    if library not in libraries:
        tree = parse((folder / f"{library}.kicad_sym").read_text())
        libraries[library] = {n[1].strip('"'): n for n in tree if isinstance(n, list) and n[0] == "symbol"}
    symbol = libraries[library].get(name)
    if symbol is None:
        sys.exit(f"no symbol {library}:{name}")
    parent = next((n[1].strip('"') for n in symbol if n[0] == "extends"), None)
    return find(folder, library, parent) if parent else symbol


def convert(symbol, name):
    old, out = symbol[1].strip('"'), ["symbol", f'"{name}"']
    for n in symbol[2:]:
        if n[0] in ("pin_names", "pin_numbers", "power"):
            out.append(n)
        elif n[0] == "property" and n[1] in ('"Reference"', '"Value"'):
            out.append(n)
        elif n[0] == "symbol":
            unit, style = n[1].strip('"')[len(old) + 1:].split("_")
            if style in ("0", "1"):
                out.append(["symbol", f'"{name}_{unit}_{style}"'] + n[2:])
    return out


def correct(node, names, shapes):
    for n in node:
        if not isinstance(n, list):
            continue
        if n[0] != "pin":
            correct(n, names, shapes)
            continue
        number = next(x[1].strip('"') for x in n if x[0] == "number")
        n[2] = shapes.get(number, n[2])
        for x in n:
            if x[0] == "name" and number in names:
                x[1] = json.dumps(names[number], ensure_ascii=False)


def pin_numbers(symbol):
    for n in symbol:
        if isinstance(n, list):
            if n[0] == "pin" and n[1] == "no_connect":
                continue
            if n[0] == "pin":
                yield next(x[1].strip('"') for x in n if x[0] == "number")
            else:
                yield from pin_numbers(n)


# Primitive symbols: one unit of a KiCad symbol each.
PRIMITIVES = {
    "and2": ("74xx", "74LS08", 1), "and3": ("74xx", "74LS11", 1), "and4": ("74xx", "74LS21", 1),
    "nand2": ("74xx", "74LS00", 1), "nand3": ("74xx", "74LS10", 1), "nand8": ("74xx", "74LS30", 1),
    "nand4": ("74xx", "74LS20", 1), "nor3": ("74xx", "74LS27", 1),
    "buffer-enable": ("74xx", "74LS125", 1), "buffer-enable-high": ("74xx", "74LS126", 1),
    "nand2-schmitt": ("74xx", "74LS132", 1),
    "or2": ("74xx", "74LS32", 1), "nor2": ("74xx", "74LS02", 1),
    "xor2": ("74xx", "74LS86", 1), "xnor2": ("4xxx", "4077", 1),
    "not": ("74xx", "74LS04", 1), "not-schmitt": ("74xx", "74LS14", 1), "buffer": ("74xx", "74LS07", 1),
    "power": ("74xx", "74LS00", 5),  # the supply pins of a chip: the positive one, then the negative one
    "opamp": ("Amplifier_Operational", "LM2904", 1), "opamp-power": ("Amplifier_Operational", "LM2904", 3),
    "comparator": ("Comparator", "LM339", 1), "comparator-power": ("Comparator", "LM339", 5),
    "analog-switch": ("Analog_Switch", "DG411xJ", 1), "analog-switch-power": ("Analog_Switch", "DG411xJ", 5),
    "bilateral-switch": ("4xxx", "4066", 1), "cmos-power": ("4xxx", "4066", 5),
    "jk-flipflop": ("74xx", "74LS76", 1),
    "npn": ("Transistor_BJT", "2N3904", 1), "pnp": ("Transistor_BJT", "2N3906", 1),
    "nmos": ("Transistor_FET", "2N7000", 1), "diode": ("Diode", "1N4007", 1),
    "regulator": ("Regulator_Linear", "L7805", 1), "regulator-negative": ("Regulator_Linear", "L7905", 1),
    "oscillator": ("Oscillator", "CXO_DIP14", 1),
}


def pins_of(node):
    for n in node:
        if isinstance(n, list):
            if n[0] == "pin":
                yield n
            else:
                yield from pins_of(n)


def primitive(source, name, library, symbol_name, unit):
    """One unit of a KiCad symbol as unit 1 of a new symbol, its pins numbered by role."""
    symbol = copy.deepcopy(convert(find(source, library, symbol_name), name))  # the library stays as read
    out = [n for n in symbol if not (isinstance(n, list) and n[0] == "symbol")]
    for n in symbol:
        if isinstance(n, list) and n[0] == "symbol":
            u, style = n[1].strip('"')[len(name) + 1:].split("_")
            if u in ("0", str(unit)):
                out.append(["symbol", f'"{name}_{1 if u != "0" else 0}_{style}"'] + n[2:])
    pins = list(pins_of(out))
    def where(p):
        at = next(x for x in p if x[0] == "at")
        return float(at[1]), float(at[2])
    inputs = [p for p in pins if p[1] == "input"]
    others = [p for p in pins if p[1] != "input"]
    order = sorted(inputs, key=lambda p: (-where(p)[1], where(p)[0])) + sorted(others, key=lambda p: (-where(p)[1], where(p)[0]))
    for role, p in enumerate(order, 1):
        for x in p:
            if x[0] == "number":
                x[1] = f'"{role}"'
    for n in out:
        if isinstance(n, list) and n[0] == "property" and n[1] == '"Value"':
            n[2] = f'"{name}"'
    outside(out)
    return out


def outside(symbol):
    """KiCad writes the reference and value inside a gate; they go above and below its body here."""
    points = []
    def collect(n):
        if not isinstance(n, list) or n[0] == "pin":
            return
        if n[0] in ("xy", "start", "mid", "end", "center") and len(n) >= 3:
            points.append((float(n[1]), float(n[2])))
        if n[0] == "circle":
            c = next(x for x in n if isinstance(x, list) and x[0] == "center")
            r = float(next(x for x in n if isinstance(x, list) and x[0] == "radius")[1])
            points.extend([(float(c[1]) - r, float(c[2]) - r), (float(c[1]) + r, float(c[2]) + r)])
        for x in n[1:]:
            collect(x)
    for n in symbol:
        if isinstance(n, list) and n[0] == "symbol":
            collect(n)
    if not points:
        return
    left, right = min(p[0] for p in points), max(p[0] for p in points)
    bottom, top = min(p[1] for p in points), max(p[1] for p in points)
    for n in symbol:
        if isinstance(n, list) and n[0] == "property" and n[1] in ('"Reference"', '"Value"'):
            at = next(x for x in n if isinstance(x, list) and x[0] == "at")
            if left < float(at[1]) < right and bottom < float(at[2]) < top:
                middle = round((left + right) / 2 / 1.27) * 1.27
                y = top + 1.27 if n[1] == '"Reference"' else bottom - 1.27
                at[1:3] = [f"{middle:g}", f"{round(y / 1.27) * 1.27:.2f}".rstrip("0").rstrip(".")]
                for e in n:
                    if isinstance(e, list) and e[0] == "effects":
                        e[:] = [x for x in e if not (isinstance(x, list) and x[0] == "justify")]


def main():
    force = take_force(sys.argv)
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    source = Path(sys.argv[1])
    roots = [Path(p) for p in sys.argv[2:]] or [Path(__file__).resolve().parent.parent / "modules"]
    status = 0
    if not sys.argv[2:]:
        folder = Path(__file__).resolve().parent.parent / "modules" / "symbols" / "primitives"
        folder.mkdir(parents=True, exist_ok=True)
        for name, (library, symbol_name, unit) in PRIMITIVES.items():
            target = folder / f"{name}.kicad_sym"
            if not may_write(target, "theseus_import_symbols", force):
                continue
            tree = ["kicad_symbol_lib", ["version", "20241209"], ["generator", '"theseus_import_symbols"'],
                    primitive(source, name, library, symbol_name, unit)]
            target.write_text(write(tree) + "\n")
            print(f"primitive {name}: {library}:{symbol_name} unit {unit}")
    for manifest in sorted(m for r in roots for m in r.rglob("module.json")):
        module = json.loads(re.sub(r"(?m)^\s*//.*$", "", manifest.read_text()))
        wanted = module.get("kicad", {}).get("symbol")
        if not wanted or shared(manifest):
            continue
        library, name = wanted.split(":")
        symbol = copy.deepcopy(convert(find(source, library, name), name))
        names = module["kicad"].get("names", {})
        if names == "ours":
            names = {str(p["number"]): p["name"] for p in module["pins"] if not isinstance(p["number"], list)}
        correct(symbol, names, module["kicad"].get("shapes", {}))
        ours = set()
        for p in module["pins"]:
            ours |= {str(n) for n in p["number"]} if isinstance(p["number"], list) else {str(p["number"])}
        theirs = set(pin_numbers(symbol))
        if ours != theirs:
            print(f"{manifest}: pins only in module {sorted(ours - theirs)}, only in symbol {sorted(theirs - ours)}")
            status = 1
        target = manifest.parent / "symbol.kicad_sym"
        if not may_write(target, "theseus_import_symbols", force):
            continue
        tree = ["kicad_symbol_lib", ["version", "20241209"], ["generator", '"theseus_import_symbols"'], symbol]
        target.write_text(write(tree) + "\n")
        print(f"{module['name']}: {wanted}")
    sys.exit(status)


if __name__ == "__main__":
    main()
