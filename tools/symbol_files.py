"""The rule that keeps the symbol scripts off symbols made or edited by hand.

A script writes a symbol.kicad_sym only when the file is not there yet, or when its generator is that
script's own, and never for a module that shares a symbol of the folder modules/symbols ("symbol" in its
module.json); shared symbols are kept by hand. Anything else, "theseus_symbols" for symbols made or edited by hand above all, is left alone
unless --force is given.
"""
import json
import re
import sys

HAND = "theseus_symbols"


def generator(path):
    """The generator a symbol file names, or None."""
    found = re.search(r'\(generator\s+"?([^")\s]+)"?\)', path.read_text())
    return found.group(1) if found else None


def may_write(path, own, force):
    if force or not path.exists():
        return True
    made_by = generator(path)
    if made_by == own:
        return True
    print(f"{path}: left alone, made by {made_by or 'hand'}; --force writes it anyway", file=sys.stderr)
    return False


def shared(manifest):
    """The shared symbol a module.json names, or None; says so when there is one."""
    module = json.loads(re.sub(r"(?m)^\s*//.*$", "", manifest.read_text()))
    if "symbol" in module:
        print(f"{manifest.parent}: left alone, it shares modules/symbols/{module['symbol']}.kicad_sym", file=sys.stderr)
        return module["symbol"]
    return None


def take_force(argv):
    """Removes --force from the arguments and tells whether it was there."""
    force = "--force" in argv
    argv[:] = [a for a in argv if a != "--force"]
    return force
