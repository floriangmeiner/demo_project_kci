#!/usr/bin/env python3
"""Generates a C header from link_protocol.json for the C unit tests.

    python3 gen_c_vectors.py link_protocol.json out.h

Run by tests/unit/Makefile. Standard library only, so the C tests need no
Python packages.
"""
import json
import sys


def c_bytes(hex_str):
    data = bytes.fromhex(hex_str)
    return "{ " + ", ".join(f"0x{b:02x}" for b in data) + " }", len(data)


def main(src, dst):
    with open(src, encoding="utf-8") as f:
        v = json.load(f)

    out = [
        "/* Generated from tests/vectors/link_protocol.json by",
        " * gen_c_vectors.py. Don't edit: edit the JSON file. */",
        "#ifndef LINK_PROTOCOL_VECTORS_H",
        "#define LINK_PROTOCOL_VECTORS_H",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "typedef struct {",
        "  const char *name;",
        "  const uint8_t *bytes;",
        "  size_t len;",
        "  uint16_t apid;",
        "  uint16_t seq;",
        "  int result;      /* for rejects */",
        "  uint8_t mask;    /* for set_outputs */",
        "  uint8_t value;",
        "  uint32_t length; /* for update */",
        "  uint8_t slot;    /* for install */",
        "} tc_vector_t;",
        "",
    ]

    tm = {t["name"]: t for t in v["tm"]}
    for name in ("status", "cmd_ack", "update_report", "slots_report"):
        arr, n = c_bytes(tm[name]["bytes"])
        out.append(f"static const uint8_t VEC_{name.upper()}[{n}] = {arr};")
    s, a = tm["status"], tm["cmd_ack"]
    out += [
        "",
        "/* Values the TM vectors encode */",
        f"#define VEC_STATUS_SEQ {s['seq']}u",
        f"#define VEC_STATUS_UPTIME_MS {s['uptime_ms']}u",
        f"#define VEC_STATUS_INPUTS {s['inputs']}u",
        f"#define VEC_STATUS_OUTPUTS {s['outputs']}u",
        f"#define VEC_STATUS_CMDS_ACCEPTED {s['cmds_accepted']}u",
        f"#define VEC_STATUS_CMDS_REJECTED {s['cmds_rejected']}u",
        f"#define VEC_STATUS_BAD_TAGS {s['bad_tags']}u",
        f"#define VEC_STATUS_REPLAYS {s['replays']}u",
        f"#define VEC_STATUS_FAILED_HANDSHAKES {s['failed_handshakes']}u",
        f"#define VEC_CMD_ACK_SEQ {a['seq']}u",
        f"#define VEC_CMD_ACK_UPTIME_MS {a['uptime_ms']}u",
        f"#define VEC_CMD_ACK_TC_APID {a['tc_apid']}u",
        f"#define VEC_CMD_ACK_TC_SEQ {a['tc_seq']}u",
        f"#define VEC_CMD_ACK_RESULT {a['result']}",
    ]
    u = tm["update_report"]
    sha, n = c_bytes(u["sha512"])
    out += [
        f"#define VEC_UPDATE_REPORT_SEQ {u['seq']}u",
        f"#define VEC_UPDATE_REPORT_UPTIME_MS {u['uptime_ms']}u",
        f"#define VEC_UPDATE_REPORT_STATE {u['state']}",
        f"#define VEC_UPDATE_REPORT_SLOT {u['slot']}u",
        f"#define VEC_UPDATE_REPORT_BYTES_RECEIVED {u['bytes_received']}u",
        f"static const uint8_t VEC_UPDATE_REPORT_SHA512[{n}] = {sha};",
    ]
    r = tm["slots_report"]
    out += [
        f"#define VEC_SLOTS_REPORT_SEQ {r['seq']}u",
        f"#define VEC_SLOTS_REPORT_UPTIME_MS {r['uptime_ms']}u",
        f"#define VEC_SLOTS_REPORT_COUNTER {r['counter']}u",
        f"#define VEC_SLOTS_REPORT_RUNNING {r['running']}u",
        f"#define VEC_SLOTS_REPORT_GOOD {r['good']}u",
        f"#define VEC_SLOTS_REPORT_PENDING {r['pending']}u",
        f"#define VEC_SLOTS_REPORT_TRIAL {r['trial']}u",
        "/* kind, dirty, version, program_size, then the commit */",
        "static const struct {",
        "  uint8_t kind; int dirty; uint32_t version; uint32_t size;",
        "  uint8_t commit[20];",
        "} VEC_SLOTS_REPORT_IMAGES[3] = {",
    ]
    for img in r["images"]:
        c, _ = c_bytes(img["commit"])
        out.append(f"  {{ {img['kind']}, {int(img['dirty'])}, "
                   f"{img['version']}u, {img['size']}u, {c} }},")
    out += ["};", ""]

    def table(key, cname, fields):
        rows = []
        for i, t in enumerate(v[key]):
            arr, n = c_bytes(t["bytes"])
            out.append(f"static const uint8_t {cname}_{i}[{n}] = {arr};")
            vals = ", ".join(str(t.get(f, 0)) for f in fields)
            rows.append(f'  {{ "{t["name"]}", {cname}_{i}, {n}, {vals} }},')
        out.append(f"static const tc_vector_t {cname}[] = {{")
        out.extend(rows)
        out.extend(["};", f"#define {cname}_COUNT {len(rows)}u", ""])

    fields = ("apid", "seq", "result", "mask", "value", "length", "slot")
    table("tc", "TC_VALID", fields)
    table("stm32_discard", "TC_DISCARD", fields)
    table("stm32_reject", "TC_REJECT", fields)

    out.append("#endif /* LINK_PROTOCOL_VECTORS_H */")
    with open(dst, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
