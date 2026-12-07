#!/usr/bin/env python3
"""Generates a C header from a JSON vector file for the C unit tests.

    python3 gen_c_crypto_vectors.py crypto_primitives.json out.h
    python3 gen_c_crypto_vectors.py link_handshake.json out.h

Run by tests/unit/Makefile. Standard library only, so the C tests need no
Python packages.

Each list in the JSON becomes an array of structs, one field per hex string
(a pointer and a length) plus any integers, so the C tests loop over them.
"""
import json
import os
import re
import sys


def c_bytes(name, hex_str):
    data = bytes.fromhex(hex_str)
    if not data:
        # Zero-length arrays aren't standard C; a NULL pointer with length 0
        # is what the functions under test accept for empty input
        return None
    body = ", ".join(f"0x{b:02x}" for b in data)
    return f"static const uint8_t {name}[{len(data)}] = {{ {body} }};"


def section(out, key, items):
    """Emits CRYPTO_<KEY>[] and CRYPTO_<KEY>_COUNT from a list of dicts."""
    if isinstance(items, dict):
        items = [items]
    cname = f"CRYPTO_{key.upper()}"
    fields = [f for f in items[0] if f != "source"]
    hex_fields = [f for f in fields if isinstance(items[0][f], str)]
    int_fields = [f for f in fields if isinstance(items[0][f], int)]

    out.append("typedef struct {")
    out.append("  const char *source;")
    for f in hex_fields:
        out.append(f"  const uint8_t *{f};")
        out.append(f"  size_t {f}_len;")
    for f in int_fields:
        out.append(f"  long {f};")
    out.append(f"}} {key}_vector_t;")
    out.append("")

    rows = []
    for i, item in enumerate(items):
        vals = [f'"{item["source"]}"']
        for f in hex_fields:
            arr = f"{cname}_{i}_{f.upper()}"
            decl = c_bytes(arr, item[f])
            if decl is None:
                vals += ["NULL", "0"]
            else:
                out.append(decl)
                vals += [arr, str(len(bytes.fromhex(item[f])))]
        vals += [str(item[f]) for f in int_fields]
        rows.append("  { " + ", ".join(vals) + " },")
    out.append(f"static const {key}_vector_t {cname}[] = {{")
    out.extend(rows)
    out.extend(["};", f"#define {cname}_COUNT {len(rows)}u", ""])


def main(src, dst):
    with open(src, encoding="utf-8") as f:
        v = json.load(f)

    # The include guard comes from the output's name, so two generated
    # headers can be included together
    guard = re.sub(r"\W", "_", os.path.basename(dst)).upper()
    out = [
        f"/* Generated from tests/vectors/{os.path.basename(src)} by",
        " * gen_c_crypto_vectors.py. Don't edit: edit the JSON file. */",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
    ]
    for key, items in v.items():
        if not key.startswith("_"):
            section(out, key, items)
    out.append(f"#endif /* {guard} */")
    with open(dst, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
