#!/usr/bin/env python3
"""Read-only structural inventory of an immutable client WASM snapshot.

This tool never instantiates or executes the snapshot. It parses the
WebAssembly binary (sections, types, imports, functions, exports, table
elements, data segments) and decodes every internal function body into
static facts: body ranges, locals, direct/indirect call sites, memory
accesses, constants, globals and traps. Function indices are kept exactly
as they appear in the binary; no names are invented.

The inventory is deterministic: running it twice on the same file yields
identical JSON. Static visibility does not prove reachability; a listed
function, field or branch may never be triggered by the original host.

Usage:
  python3 tools/client/inventory.py [--snapshot <dir>] [--out <dir>] [--check]

Outputs (under --out):
  summary.json    identity, section table, counts, totals, warnings
  types.json      function signatures (type index -> params/results)
  imports.json    imports in index order
  exports.json    exports in index order
  functions.json  per-function static facts (large)
  table.json      declared table(s) and initialized element slots
  data.json       data segments (memory offset, file range, size)
  callgraph.json  direct edges, indirect call sites, caller index
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CURRENT_BUILD = json.loads((ROOT / "data" / "client.json").read_text())["build"]

VALTYPES = {
    0x7F: "i32",
    0x7E: "i64",
    0x7D: "f32",
    0x7C: "f64",
    0x7B: "v128",
    0x70: "funcref",
    0x6F: "externref",
}

SECTION_NAMES = {
    0: "custom",
    1: "type",
    2: "import",
    3: "function",
    4: "table",
    5: "memory",
    6: "global",
    7: "export",
    8: "start",
    9: "element",
    10: "code",
    11: "data",
    12: "data-count",
    13: "tag",
}

EXPORT_KINDS = {0: "func", 1: "table", 2: "memory", 3: "global", 4: "tag"}
IMPORT_KINDS = {0: "func", 1: "table", 2: "memory", 3: "global", 4: "tag"}

MEM_OPS = {
    0x28: "i32.load",
    0x29: "i64.load",
    0x2A: "f32.load",
    0x2B: "f64.load",
    0x2C: "i32.load8_s",
    0x2D: "i32.load8_u",
    0x2E: "i32.load16_s",
    0x2F: "i32.load16_u",
    0x30: "i64.load8_s",
    0x31: "i64.load8_u",
    0x32: "i64.load16_s",
    0x33: "i64.load16_u",
    0x34: "i64.load32_s",
    0x35: "i64.load32_u",
    0x36: "i32.store",
    0x37: "i64.store",
    0x38: "f32.store",
    0x39: "f64.store",
    0x3A: "i32.store8",
    0x3B: "i32.store16",
    0x3C: "i64.store8",
    0x3D: "i64.store16",
    0x3E: "i64.store32",
}

OP_NAMES = {
    0x00: "unreachable",
    0x01: "nop",
    0x02: "block",
    0x03: "loop",
    0x04: "if",
    0x05: "else",
    0x0B: "end",
    0x0C: "br",
    0x0D: "br_if",
    0x0E: "br_table",
    0x0F: "return",
    0x10: "call",
    0x11: "call_indirect",
    0x12: "return_call",
    0x13: "return_call_indirect",
    0x14: "call_ref",
    0x15: "return_call_ref",
    0x1A: "drop",
    0x1B: "select",
    0x1C: "select_t",
    0x1F: "try_table",
    0x20: "local.get",
    0x21: "local.set",
    0x22: "local.tee",
    0x23: "global.get",
    0x24: "global.set",
    0x25: "table.get",
    0x26: "table.set",
    0x3F: "memory.size",
    0x40: "memory.grow",
    0x41: "i32.const",
    0x42: "i64.const",
    0x43: "f32.const",
    0x44: "f64.const",
    0xD0: "ref.null",
    0xD1: "ref.is_null",
    0xD2: "ref.func",
    0xD3: "ref.eq",
    0xD4: "ref.as_non_null",
    0xD5: "br_on_null",
    0xD6: "br_on_non_null",
}

IMM_KIND = {}
for _op in (0x02, 0x03, 0x04, 0x1F):
    IMM_KIND[_op] = "blocktype"
for _op in (0x0C, 0x0D, 0x10, 0x12, 0x14, 0x15, 0x20, 0x21, 0x22, 0x23, 0x24,
            0x25, 0x26, 0xD2, 0xD5, 0xD6):
    IMM_KIND[_op] = "u32"
IMM_KIND[0x0E] = "br_table"
IMM_KIND[0x11] = "call_indirect"
IMM_KIND[0x13] = "call_indirect"
IMM_KIND[0x1C] = "select_t"
for _op in range(0x28, 0x3F):
    IMM_KIND[_op] = "memarg"
IMM_KIND[0x3F] = "zero_byte"
IMM_KIND[0x40] = "zero_byte"
IMM_KIND[0x41] = "s32"
IMM_KIND[0x42] = "s64"
IMM_KIND[0x43] = "f32"
IMM_KIND[0x44] = "f64"
IMM_KIND[0xD0] = "s33"
IMM_KIND[0xFC] = "fc"
IMM_KIND[0xFD] = "fd"
IMM_KIND[0xFE] = "fe"
IMM_KIND[0xFB] = "fb"

# SIMD (0xFD) sub-opcodes with immediates.
SIMD_MEMARG = set(range(0x00, 0x0C)) | {0x5C, 0x5D}
SIMD_LANE = set(range(0x15, 0x23))
SIMD_MEMARG_LANE = set(range(0x54, 0x5C))
SIMD_16BYTES = {0x0C, 0x0D}


class ParseError(Exception):
    pass


def uleb(data, pos, end):
    result = 0
    shift = 0
    while True:
        if pos >= end:
            raise ParseError("truncated LEB128 at offset %d" % pos)
        b = data[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        if not (b & 0x80):
            if shift > 63:
                raise ParseError("LEB128 too long at offset %d" % pos)
            return result, pos
        shift += 7
        if shift > 70:
            raise ParseError("LEB128 too long at offset %d" % pos)


def sleb(data, pos, end, bits=64):
    result = 0
    shift = 0
    while True:
        if pos >= end:
            raise ParseError("truncated signed LEB128 at offset %d" % pos)
        b = data[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        shift += 7
        if not (b & 0x80):
            if shift < bits and (b & 0x40):
                result -= 1 << shift
            if shift > bits + 7:
                raise ParseError("signed LEB128 too long at offset %d" % pos)
            return result, pos
        if shift > bits + 7:
            raise ParseError("signed LEB128 too long at offset %d" % pos)


def read_name(data, pos, end):
    length, pos = uleb(data, pos, end)
    if pos + length > end:
        raise ParseError("name exceeds section at offset %d" % pos)
    raw = data[pos:pos + length]
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        raise ParseError("invalid UTF-8 name at offset %d" % pos)
    return text, pos + length


def read_limits(data, pos, end):
    flags, pos = uleb(data, pos, end)
    if flags & ~0x07:
        raise ParseError("unsupported limits flags 0x%x at offset %d" % (flags, pos))
    minimum, pos = uleb(data, pos, end)
    maximum = None
    if flags & 0x01:
        maximum, pos = uleb(data, pos, end)
    return {"flags": flags, "min": minimum, "max": maximum}, pos


def read_blocktype(data, pos, end):
    if pos >= end:
        raise ParseError("truncated blocktype")
    b = data[pos]
    if b == 0x40:
        return None, pos + 1
    if b in VALTYPES:
        return VALTYPES[b], pos + 1
    value, pos = sleb(data, pos, end, 33)
    return value, pos


def skip_expr(data, pos, end):
    """Skip a constant expression (or element expr) up to its matching end."""
    depth = 0
    while pos < end:
        op = data[pos]
        pos += 1
        if op == 0x0B:
            if depth == 0:
                return pos
            depth -= 1
            continue
        if op in (0x02, 0x03, 0x04, 0x1F):
            _, pos = read_blocktype(data, pos, end)
            if op == 0x1F:
                count, pos = uleb(data, pos, end)
                for _ in range(count):
                    kind = data[pos]
                    pos += 1
                    if kind in (0x00, 0x01):
                        _, pos = uleb(data, pos, end)
                    _, pos = uleb(data, pos, end)
            depth += 1
            continue
        kind = IMM_KIND.get(op)
        if kind is None:
            continue
        if kind == "u32":
            _, pos = uleb(data, pos, end)
        elif kind == "s32" or kind == "s64":
            _, pos = sleb(data, pos, end, 32 if kind == "s32" else 64)
        elif kind == "s33":
            _, pos = sleb(data, pos, end, 33)
        elif kind == "f32":
            pos += 4
        elif kind == "f64":
            pos += 8
        elif kind == "memarg":
            _, pos = uleb(data, pos, end)
            _, pos = uleb(data, pos, end)
        elif kind == "zero_byte":
            pos += 1
        elif kind == "br_table":
            count, pos = uleb(data, pos, end)
            for _ in range(count + 1):
                _, pos = uleb(data, pos, end)
        elif kind == "call_indirect":
            _, pos = uleb(data, pos, end)
            _, pos = uleb(data, pos, end)
        elif kind == "select_t":
            count, pos = uleb(data, pos, end)
            pos += count
        elif kind == "blocktype":
            _, pos = read_blocktype(data, pos, end)
        else:
            raise ParseError("unsupported constant expression opcode 0x%x" % op)
        if pos > end:
            raise ParseError("expression exceeds bounds")
    raise ParseError("unterminated expression")


def parse_const_i32(data, start, end):
    """Evaluate a simple i32.const expression; return None if not simple."""
    pos = start
    value = None
    while pos < end:
        op = data[pos]
        pos += 1
        if op == 0x0B:
            return value
        if op == 0x41:
            value, pos = sleb(data, pos, end, 32)
        elif op == 0x23:
            _, pos = uleb(data, pos, end)
            value = None
        else:
            return None
    return None


def decode_body(data, body_start, body_end):
    """Decode one function body into static facts.

    Returns (facts, unsupported) where unsupported lists opcodes that could
    not be decoded; an empty list means the whole body was parsed.
    """
    pos = body_start
    local_decls = []
    total_locals = 0
    count, pos = uleb(data, pos, body_end)
    for _ in range(count):
        n, pos = uleb(data, pos, body_end)
        if pos >= body_end:
            raise ParseError("truncated local declaration")
        t = data[pos]
        pos += 1
        if t not in VALTYPES:
            raise ParseError("unsupported local type 0x%x" % t)
        local_decls.append({"count": n, "type": VALTYPES[t]})
        total_locals += n
    code_start = pos

    calls = []
    call_indirects = []
    memory = []
    globals_ = []
    constants = []
    br_tables = []
    refs = []
    traps = []
    depth = 0
    max_depth = 0
    blocks = 0
    instructions = 0
    unsupported = []

    while pos < body_end:
        off = pos
        op = data[pos]
        pos += 1
        instructions += 1
        if op in MEM_OPS:
            name = MEM_OPS[op]
        else:
            name = OP_NAMES.get(op, "op_%02x" % op)
        kind = IMM_KIND.get(op)
        if kind == "blocktype":
            bt, pos = read_blocktype(data, pos, body_end)
            depth += 1
            blocks += 1
            if depth > max_depth:
                max_depth = depth
            if op == 0x1F:
                cnt, pos = uleb(data, pos, body_end)
                for _ in range(cnt):
                    ckind = data[pos]
                    pos += 1
                    if ckind in (0x00, 0x01):
                        _, pos = uleb(data, pos, body_end)
                    _, pos = uleb(data, pos, body_end)
            continue
        if op == 0x0B:  # end
            if depth == 0:
                if pos != body_end:
                    unsupported.append({"offset": off, "opcode": "end-early"})
                break
            depth -= 1
            continue
        if op == 0x00:
            traps.append(off)
            continue
        if kind is None:
            continue
        if kind == "u32":
            value, pos = uleb(data, pos, body_end)
            if op == 0x10:
                calls.append({"offset": off, "target": value})
            elif op == 0x12:
                calls.append({"offset": off, "target": value, "tail": True})
            elif op == 0xD2:
                refs.append({"offset": off, "function": value})
            elif op in (0x23, 0x24):
                globals_.append({"offset": off, "op": name, "index": value})
        elif kind == "s32":
            value, pos = sleb(data, pos, body_end, 32)
            constants.append({"offset": off, "op": name, "value": value})
        elif kind == "s64":
            value, pos = sleb(data, pos, body_end, 64)
            constants.append({"offset": off, "op": name, "value": value})
        elif kind == "s33":
            value, pos = sleb(data, pos, body_end, 33)
        elif kind == "f32":
            raw = data[pos:pos + 4]
            if len(raw) != 4:
                raise ParseError("truncated f32 constant")
            pos += 4
            constants.append({"offset": off, "op": name,
                              "value": struct.unpack("<f", raw)[0]})
        elif kind == "f64":
            raw = data[pos:pos + 8]
            if len(raw) != 8:
                raise ParseError("truncated f64 constant")
            pos += 8
            constants.append({"offset": off, "op": name,
                              "value": struct.unpack("<d", raw)[0]})
        elif kind == "memarg":
            align, pos = uleb(data, pos, body_end)
            mem_offset, pos = uleb(data, pos, body_end)
            memory.append({"offset": off, "op": name,
                           "align": align, "memOffset": mem_offset})
        elif kind == "zero_byte":
            pos += 1
        elif kind == "br_table":
            cnt, pos = uleb(data, pos, body_end)
            targets = []
            for _ in range(cnt):
                t, pos = uleb(data, pos, body_end)
                targets.append(t)
            default, pos = uleb(data, pos, body_end)
            br_tables.append({"offset": off, "targets": targets,
                              "default": default})
        elif kind == "call_indirect":
            type_index, pos = uleb(data, pos, body_end)
            table_index, pos = uleb(data, pos, body_end)
            call_indirects.append({"offset": off, "typeIndex": type_index,
                                   "tableIndex": table_index})
        elif kind == "select_t":
            cnt, pos = uleb(data, pos, body_end)
            pos += cnt
        elif kind == "fc":
            sub, pos = uleb(data, pos, body_end)
            if sub in (8, 12):
                _, pos = uleb(data, pos, body_end)
                _, pos = uleb(data, pos, body_end)
            elif sub in (9, 11, 13, 15, 16, 17):
                _, pos = uleb(data, pos, body_end)
            elif sub in (10, 14):
                _, pos = uleb(data, pos, body_end)
                _, pos = uleb(data, pos, body_end)
            elif sub > 17:
                unsupported.append({"offset": off, "opcode": "fc_%d" % sub})
        elif kind == "fd":
            sub, pos = uleb(data, pos, body_end)
            if sub in SIMD_MEMARG:
                _, pos = uleb(data, pos, body_end)
                _, pos = uleb(data, pos, body_end)
            elif sub in SIMD_16BYTES:
                pos += 16
            elif sub in SIMD_LANE:
                pos += 1
            elif sub in SIMD_MEMARG_LANE:
                _, pos = uleb(data, pos, body_end)
                _, pos = uleb(data, pos, body_end)
                pos += 1
            elif sub >= 0x100:
                unsupported.append({"offset": off, "opcode": "fd_%d" % sub})
        elif kind == "fe":
            sub, pos = uleb(data, pos, body_end)
            if sub == 3:
                pos += 1
            else:
                _, pos = uleb(data, pos, body_end)
                _, pos = uleb(data, pos, body_end)
        elif kind == "fb":
            unsupported.append({"offset": off, "opcode": "fb"})
            break
        else:
            unsupported.append({"offset": off, "opcode": "kind_" + kind})
            break
        if pos > body_end:
            raise ParseError("instruction exceeds body at offset %d" % off)

    facts = {
        "bodyStart": body_start,
        "codeStart": code_start,
        "bodyEnd": body_end,
        "size": body_end - body_start,
        "localDecls": local_decls,
        "localCount": total_locals,
        "instructions": instructions,
        "blocks": blocks,
        "maxDepth": max_depth,
        "calls": calls,
        "callIndirects": call_indirects,
        "memory": memory,
        "globals": globals_,
        "constants": constants,
        "brTables": br_tables,
        "refs": refs,
        "traps": traps,
        "unsupported": unsupported,
    }
    return facts


def parse_wasm(wasm):
    if len(wasm) < 8 or wasm[:8] != b"\x00asm\x01\x00\x00\x00":
        raise ParseError("not a WebAssembly v1 binary")
    sections = []
    pos = 8
    while pos < len(wasm):
        section_start = pos
        section_id = wasm[pos]
        pos += 1
        size, pos = uleb(wasm, pos, len(wasm))
        payload = pos
        end = payload + size
        if end > len(wasm):
            raise ParseError("section %d exceeds file" % section_id)
        sections.append({
            "id": section_id,
            "name": SECTION_NAMES.get(section_id, "unknown_%d" % section_id),
            "offset": section_start,
            "payloadOffset": payload,
            "size": size,
            "end": end,
        })
        pos = end
    if pos != len(wasm):
        raise ParseError("trailing bytes after last section")
    return sections


def inventory(snapshot):
    wasm_path = snapshot / "client.wasm"
    js_path = snapshot / "client.js"
    wasm = wasm_path.read_bytes()
    js_bytes = js_path.read_bytes() if js_path.exists() else b""
    sections = parse_wasm(wasm)

    types = []
    imports = []
    func_type_indices = []
    tables = []
    memories = []
    globals_ = []
    exports = []
    start_func = None
    elem_segments = []
    data_segments = []
    custom_sections = []
    code_entries = []

    imported_func_count = 0
    for section in sections:
        sid = section["id"]
        pos = section["payloadOffset"]
        end = section["end"]
        if sid == 0:
            name, pos = read_name(wasm, pos, end)
            custom_sections.append({"name": name, "offset": section["offset"],
                                    "size": section["size"]})
        elif sid == 1:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                if wasm[pos] != 0x60:
                    raise ParseError("unsupported type form 0x%x" % wasm[pos])
                pos += 1
                pc, pos = uleb(wasm, pos, end)
                params = []
                for _ in range(pc):
                    t = wasm[pos]
                    pos += 1
                    if t not in VALTYPES:
                        raise ParseError("unsupported param type 0x%x" % t)
                    params.append(VALTYPES[t])
                rc, pos = uleb(wasm, pos, end)
                results = []
                for _ in range(rc):
                    t = wasm[pos]
                    pos += 1
                    if t not in VALTYPES:
                        raise ParseError("unsupported result type 0x%x" % t)
                    results.append(VALTYPES[t])
                types.append({"params": params, "results": results})
        elif sid == 2:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                module, pos = read_name(wasm, pos, end)
                name, pos = read_name(wasm, pos, end)
                kind = wasm[pos]
                pos += 1
                entry = {"module": module, "name": name,
                         "kind": IMPORT_KINDS.get(kind, "unknown_%d" % kind)}
                if kind == 0:
                    type_index, pos = uleb(wasm, pos, end)
                    entry["typeIndex"] = type_index
                    imported_func_count += 1
                elif kind == 1:
                    reftype = wasm[pos]
                    pos += 1
                    limits, pos = read_limits(wasm, pos, end)
                    entry["reftype"] = VALTYPES.get(reftype, "unknown_0x%x" % reftype)
                    entry["limits"] = limits
                elif kind == 2:
                    limits, pos = read_limits(wasm, pos, end)
                    entry["limits"] = limits
                elif kind == 3:
                    valtype = wasm[pos]
                    mut = wasm[pos + 1]
                    pos += 2
                    entry["type"] = VALTYPES.get(valtype, "unknown_0x%x" % valtype)
                    entry["mutable"] = bool(mut)
                elif kind == 4:
                    attribute = wasm[pos]
                    pos += 1
                    type_index, pos = uleb(wasm, pos, end)
                    entry["attribute"] = attribute
                    entry["typeIndex"] = type_index
                else:
                    raise ParseError("unsupported import kind %d" % kind)
                imports.append(entry)
        elif sid == 3:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                type_index, pos = uleb(wasm, pos, end)
                func_type_indices.append(type_index)
        elif sid == 4:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                reftype = wasm[pos]
                pos += 1
                limits, pos = read_limits(wasm, pos, end)
                tables.append({"reftype": VALTYPES.get(reftype, "unknown_0x%x" % reftype),
                               "limits": limits})
        elif sid == 5:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                limits, pos = read_limits(wasm, pos, end)
                memories.append(limits)
        elif sid == 6:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                valtype = wasm[pos]
                mut = wasm[pos + 1]
                pos += 2
                init_start = pos
                pos = skip_expr(wasm, pos, end)
                globals_.append({"type": VALTYPES.get(valtype, "unknown_0x%x" % valtype),
                                 "mutable": bool(mut),
                                 "initStart": init_start, "initEnd": pos})
        elif sid == 7:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                name, pos = read_name(wasm, pos, end)
                kind = wasm[pos]
                pos += 1
                index, pos = uleb(wasm, pos, end)
                exports.append({"name": name,
                                "kind": EXPORT_KINDS.get(kind, "unknown_%d" % kind),
                                "index": index})
        elif sid == 8:
            start_func, pos = uleb(wasm, pos, end)
        elif sid == 9:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                flags, pos = uleb(wasm, pos, end)
                segment = {"flags": flags}
                if flags in (0, 2, 4, 6):
                    if flags in (2, 6):
                        table_index, pos = uleb(wasm, pos, end)
                        segment["tableIndex"] = table_index
                    else:
                        segment["tableIndex"] = 0
                    offset_start = pos
                    offset_end = skip_expr(wasm, pos, end)
                    segment["offset"] = parse_const_i32(wasm, offset_start, offset_end)
                    pos = offset_end
                if flags in (1, 2, 3, 4, 5, 6, 7):
                    if flags in (0, 1, 2, 3):
                        elemkind = wasm[pos]
                        pos += 1
                        segment["elemkind"] = elemkind
                    else:
                        reftype = wasm[pos]
                        pos += 1
                        segment["reftype"] = VALTYPES.get(reftype, "unknown_0x%x" % reftype)
                n, pos = uleb(wasm, pos, end)
                entries = []
                if flags in (0, 1, 2, 3):
                    for _ in range(n):
                        fi, pos = uleb(wasm, pos, end)
                        entries.append({"functionIndex": fi})
                else:
                    for _ in range(n):
                        expr_start = pos
                        pos = skip_expr(wasm, pos, end)
                        if wasm[expr_start] == 0xD2:
                            fi, _ = uleb(wasm, expr_start + 1, pos)
                            entries.append({"functionIndex": fi})
                        else:
                            entries.append({"exprStart": expr_start, "exprEnd": pos})
                segment["entries"] = entries
                elem_segments.append(segment)
        elif sid == 10:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                size, pos = uleb(wasm, pos, end)
                body_start = pos
                body_end = body_start + size
                if body_end > end:
                    raise ParseError("function body exceeds code section")
                code_entries.append({"bodyStart": body_start, "bodyEnd": body_end})
                pos = body_end
        elif sid == 11:
            count, pos = uleb(wasm, pos, end)
            for index in range(count):
                flags, pos = uleb(wasm, pos, end)
                segment = {"index": index, "flags": flags}
                if flags == 2:
                    memory_index, pos = uleb(wasm, pos, end)
                    segment["memoryIndex"] = memory_index
                if flags in (0, 2):
                    if flags == 0:
                        segment["memoryIndex"] = 0
                    if wasm[pos] != 0x41:
                        raise ParseError("data segment offset is not i32.const")
                    address, pos = sleb(wasm, pos + 1, end, 32)
                    if wasm[pos] != 0x0B:
                        raise ParseError("data segment offset missing end")
                    pos += 1
                    segment["memoryOffset"] = address
                length, pos = uleb(wasm, pos, end)
                if pos + length > end:
                    raise ParseError("data segment exceeds section")
                segment["fileOffset"] = pos
                segment["size"] = length
                segment["sha256"] = hashlib.sha256(wasm[pos:pos + length]).hexdigest()
                pos += length
                data_segments.append(segment)
        elif sid == 12:
            pass
        elif sid == 13:
            count, pos = uleb(wasm, pos, end)
            for _ in range(count):
                attribute = wasm[pos]
                type_index, pos = uleb(wasm, pos, end)
                _ = (attribute, type_index)
        else:
            raise ParseError("unsupported section id %d" % sid)
        if pos != end:
            raise ParseError("section %d has %d trailing bytes" % (sid, end - pos))

    functions = []
    callgraph_edges = []
    indirect_sites = []
    unsupported_all = []
    total_calls = 0
    total_indirect = 0
    total_memory = 0
    total_constants = 0
    total_traps = 0
    total_blocks = 0

    for local_index, entry in enumerate(code_entries):
        function_index = imported_func_count + local_index
        type_index = func_type_indices[local_index]
        facts = decode_body(wasm, entry["bodyStart"], entry["bodyEnd"])
        signature = types[type_index] if type_index < len(types) else None
        functions.append({
            "index": function_index,
            "typeIndex": type_index,
            "signature": signature,
            "fileOffset": entry["bodyStart"],
            "bodyEnd": entry["bodyEnd"],
            "size": entry["bodyEnd"] - entry["bodyStart"],
            "locals": facts["localDecls"],
            "localCount": facts["localCount"],
            "instructions": facts["instructions"],
            "blocks": facts["blocks"],
            "maxDepth": facts["maxDepth"],
            "calls": facts["calls"],
            "callIndirects": facts["callIndirects"],
            "memory": facts["memory"],
            "globals": facts["globals"],
            "constants": facts["constants"],
            "brTables": facts["brTables"],
            "refs": facts["refs"],
            "traps": facts["traps"],
            "unsupported": facts["unsupported"],
        })
        for call in facts["calls"]:
            callgraph_edges.append({"from": function_index,
                                    "to": call["target"],
                                    "offset": call["offset"]})
        for site in facts["callIndirects"]:
            indirect_sites.append({"from": function_index, **site})
        unsupported_all.extend(
            {"function": function_index, **item} for item in facts["unsupported"])
        total_calls += len(facts["calls"])
        total_indirect += len(facts["callIndirects"])
        total_memory += len(facts["memory"])
        total_constants += len(facts["constants"])
        total_traps += len(facts["traps"])
        total_blocks += facts["blocks"]

    export_names = {}
    for export in exports:
        if export["kind"] == "func":
            export_names.setdefault(export["index"], []).append(export["name"])

    # Table initialization: active segments with function entries.
    table_slots = []
    for segment_index, segment in enumerate(elem_segments):
        offset = segment.get("offset")
        if offset is None:
            continue
        for i, entry in enumerate(segment["entries"]):
            if "functionIndex" in entry:
                table_slots.append({"slot": offset + i,
                                    "functionIndex": entry["functionIndex"],
                                    "segment": segment_index})

    callers = {}
    for edge in callgraph_edges:
        callers.setdefault(edge["to"], []).append(edge["from"])

    wasm_sha = hashlib.sha256(wasm).hexdigest()
    js_sha = hashlib.sha256(js_bytes).hexdigest()
    summary = {
        "schemaVersion": 1,
        "build": CURRENT_BUILD,
        "snapshot": str(snapshot),
        "wasm": {
            "path": "client.wasm",
            "size": len(wasm),
            "sha256": wasm_sha,
        },
        "js": {
            "path": "client.js",
            "size": len(js_bytes),
            "sha256": js_sha,
        },
        "sections": sections,
        "customSections": custom_sections,
        "counts": {
            "types": len(types),
            "imports": len(imports),
            "importedFunctions": imported_func_count,
            "functions": len(functions),
            "exports": len(exports),
            "tables": len(tables),
            "memories": len(memories),
            "globals": len(globals_),
            "elemSegments": len(elem_segments),
            "dataSegments": len(data_segments),
            "tableSlots": len(table_slots),
            "startFunction": start_func,
        },
        "tableDeclared": tables,
        "memoryDeclared": memories,
        "totals": {
            "instructions": sum(f["instructions"] for f in functions),
            "calls": total_calls,
            "callIndirectSites": total_indirect,
            "memoryOps": total_memory,
            "constants": total_constants,
            "traps": total_traps,
            "blocks": total_blocks,
        },
        "unsupported": unsupported_all[:100],
        "unsupportedCount": len(unsupported_all),
        "limitations": [
            "Static structure only; does not prove reachability or runtime behavior.",
            "No function/type names are invented; indices are the binary's own.",
            "Code decoding covers standard WebAssembly 1.0, sign-extension, "
            "bulk memory, reference types, SIMD and atomic immediates; GC/tail-call "
            "extensions are reported as unsupported instead of guessed.",
        ],
    }

    output = {
        "summary.json": summary,
        "types.json": types,
        "imports.json": imports,
        "exports.json": exports,
        "functions.json": functions,
        "table.json": {"declared": tables, "elements": elem_segments,
                       "slots": table_slots},
        "data.json": data_segments,
        "callgraph.json": {
            "directEdges": callgraph_edges,
            "indirectSites": indirect_sites,
            "callers": {str(k): v for k, v in sorted(callers.items())},
            "exportNames": {str(k): v for k, v in sorted(export_names.items())},
        },
    }
    return output, wasm, js_bytes


def check(output):
    """Internal consistency checks; return list of problems."""
    problems = []
    summary = output["summary.json"]
    functions = output["functions.json"]
    types = output["types.json"]
    exports = output["exports.json"]
    imports = output["imports.json"]
    table = output["table.json"]
    data = output["data.json"]

    if summary["unsupportedCount"]:
        problems.append("%d unsupported instructions" % summary["unsupportedCount"])
    if len(functions) != summary["counts"]["functions"]:
        problems.append("function count mismatch")
    if len(types) != summary["counts"]["types"]:
        problems.append("type count mismatch")
    if len(exports) != summary["counts"]["exports"]:
        problems.append("export count mismatch")
    if len(imports) != summary["counts"]["imports"]:
        problems.append("import count mismatch")
    if len(data) != summary["counts"]["dataSegments"]:
        problems.append("data segment count mismatch")
    if len(table["slots"]) != summary["counts"]["tableSlots"]:
        problems.append("table slot count mismatch")

    total_functions = summary["counts"]["importedFunctions"] + summary["counts"]["functions"]
    for fn in functions:
        if fn["typeIndex"] >= len(types):
            problems.append("function %d type index out of range" % fn["index"])
        if fn["fileOffset"] >= fn["bodyEnd"]:
            problems.append("function %d empty body range" % fn["index"])
        for call in fn["calls"]:
            if call["target"] >= total_functions:
                problems.append("function %d call target %d out of range"
                                % (fn["index"], call["target"]))
        for site in fn["callIndirects"]:
            if site["typeIndex"] >= len(types):
                problems.append("function %d indirect type out of range" % fn["index"])
        for ref in fn["refs"]:
            if ref["function"] >= total_functions:
                problems.append("function %d ref.func target out of range" % fn["index"])
        for g in fn["globals"]:
            if g["index"] >= summary["counts"]["globals"]:
                problems.append("function %d global index out of range" % fn["index"])
        for mem in fn["memory"]:
            if mem["align"] > 4:
                problems.append("function %d memory alignment %d" % (fn["index"], mem["align"]))
    for export in exports:
        if export["kind"] == "func" and export["index"] >= total_functions:
            problems.append("export %s function index out of range" % export["name"])
    for slot in table["slots"]:
        if slot["functionIndex"] >= total_functions:
            problems.append("table slot %d function index out of range" % slot["slot"])
    for segment in data:
        if segment["size"] < 0:
            problems.append("negative data segment size")
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--snapshot", type=Path,
                        default=ROOT / "reference" / CURRENT_BUILD[:8],
                        help="directory containing client.wasm and client.js")
    parser.add_argument("--out", type=Path,
                        default=ROOT / "reports" / "local" / "client" / "inventory",
                        help="output directory")
    parser.add_argument("--check", action="store_true",
                        help="only run consistency checks; do not write files")
    args = parser.parse_args()
    snapshot = args.snapshot.resolve()
    output, wasm, js_bytes = inventory(snapshot)
    problems = check(output)
    summary = output["summary.json"]
    print("wasm=%s sha256=%s size=%d" % (snapshot / "client.wasm",
                                         summary["wasm"]["sha256"],
                                         summary["wasm"]["size"]))
    counts = summary["counts"]
    print("types=%d imports=%d functions=%d (imported %d) exports=%d "
          "tableSlots=%d dataSegments=%d" % (
              counts["types"], counts["imports"], counts["functions"],
              counts["importedFunctions"], counts["exports"],
              counts["tableSlots"], counts["dataSegments"]))
    totals = summary["totals"]
    print("instructions=%d calls=%d callIndirectSites=%d memoryOps=%d "
          "constants=%d traps=%d blocks=%d" % (
              totals["instructions"], totals["calls"],
              totals["callIndirectSites"], totals["memoryOps"],
              totals["constants"], totals["traps"], totals["blocks"]))
    if problems:
        print("CHECK FAILED: %d problem(s)" % len(problems))
        for problem in problems[:50]:
            print("  - " + problem)
        return 1
    print("check=ok")
    if args.check:
        return 0
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    large = {"functions.json", "callgraph.json", "table.json", "data.json"}
    for name, value in output.items():
        if name in large:
            text = json.dumps(value, ensure_ascii=False, separators=(",", ":")) + "\n"
        else:
            text = json.dumps(value, ensure_ascii=False, indent=2) + "\n"
        (out / name).write_text(text, encoding="utf-8")
    print("wrote %d files to %s" % (len(output), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
