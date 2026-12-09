# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""Writes a tuned Media/Camera/CameraPhysics.xml for the cockpit camera (<DriverCam>).

The game drives its cockpit camera's motion from layers in that file: each maps an input (lateral
or longitudinal G, slip, bumps, collisions, speed) through a three-point curve and an optional
spring to an output (a car- or camera-space offset in metres or degrees, an impulse, FOV, ...).
A preset (JSON) changes attributes of existing layers, checked by their input and output types so
a different file is refused, and appends new layers cloned from existing ones. Only <DriverCam>
is touched, and the original's formatting (attribute order, CRLF) is kept.

usage: python -I make_camera_physics.py <original CameraPhysics.xml> <preset.json> <output>
"""

import json
import re
import sys

SECTION = "DriverCam"


def fmt(value):
    return f"{float(value):.6f}"


def set_attributes(layer, values):
    for name, value in values.items():
        text = value if isinstance(value, str) else fmt(value)
        pattern = re.compile(r'(\s' + re.escape(name) + r'=")[^"]*(")')
        if pattern.search(layer):
            layer = pattern.sub(lambda m: m.group(1) + text + m.group(2), layer, count=1)
        else:
            layer = layer[: -len("/>")] + f' {name}="{text}"/>'
    return layer


def attribute(layer, name):
    match = re.search(r'\s' + re.escape(name) + r'="([^"]*)"', layer)
    return match.group(1) if match else None


def main(source, preset_path, output):
    with open(source, "rb") as handle:
        text = handle.read().decode("ascii")
    with open(preset_path, encoding="utf-8") as handle:
        preset = json.load(handle)

    section = re.search(r'(<' + SECTION + r' NumLayers=")(\d+)(">)(.*?)(\r?\n\s*</' + SECTION + '>)',
                        text, re.S)
    if not section:
        sys.exit(f"No <{SECTION}> section in {source}")
    count = int(section.group(2))
    body = section.group(4)
    layer_re = re.compile(r'<Layer [^>]*/>')
    layers = layer_re.findall(body)
    if len(layers) != count:
        sys.exit(f"<{SECTION}> says {count} layers but holds {len(layers)}")
    original = list(layers)

    def checked(index, expect):
        if not 0 <= index < len(original):
            sys.exit(f"Layer {index} does not exist ({len(original)} layers)")
        found = [attribute(original[index], "InputType"), attribute(original[index], "OutputType")]
        if found != expect:
            sys.exit(f"Layer {index} is {found}, the preset expects {expect}: not the file it was made for")
        return original[index]

    for edit in preset.get("edit", []):
        checked(edit["layer"], edit["expect"])
        layers[edit["layer"]] = set_attributes(layers[edit["layer"]], edit["set"])
        print(f"edit  layer {edit['layer']:2}: {edit['set']}  ({edit.get('why', '')})")

    added = []
    for add in preset.get("add", []):
        layer = set_attributes(checked(add["from"], add["expect"]), add["set"])
        added.append(layer)
        print(f"add   layer {len(layers) + len(added) - 1:2} from {add['from']}: {add['set']}  ({add.get('why', '')})")

    # Replace layer by layer in order, so each layer keeps its own line and indentation.
    pieces = layer_re.split(body)
    rebuilt = pieces[0]
    for layer, after in zip(layers, pieces[1:]):
        rebuilt += layer + after
    if added:
        newline = "\r\n" if "\r\n" in body else "\n"
        indent = re.search(r'(\r?\n)([ \t]*)<Layer', body).group(2)
        rebuilt += "".join(newline + indent + layer for layer in added)
    total = len(layers) + len(added)

    text = (text[: section.start()] + section.group(1) + str(total) + section.group(3) + rebuilt +
            section.group(5) + text[section.end():])
    with open(output, "wb") as handle:
        handle.write(text.encode("ascii"))
    print(f"<{SECTION}>: {count} -> {total} layers, written to {output}")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
