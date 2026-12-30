#!/usr/bin/env python3
"""Checks PROTOCOL.md against otp.h: every message with its number, every struct's fields, types and size, and the limits.
Stdlib only. Run it after a change to either file:

  python tools/check_protocol.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIZES = {'u8': 1, 'i8': 1, 'u16': 2, 'i16': 2, 'u32': 4, 'i32': 4, 'f32': 4, 'u64': 8, 'i64': 8, 'f64': 8}
C_TYPES = {'float': 'f32', 'double': 'f64', **{f'{u}int{n}_t': f'{"u" if u else "i"}{n}' for u in ('u', '') for n in (8, 16, 32, 64)}}
problems = []


def read(name):
    with open(os.path.join(ROOT, name), encoding='utf-8') as f:
        return f.read()


header = re.sub(r'//.*|/\*.*?\*/', '', read('otp.h'))
page = read('PROTOCOL.md')
numbers = {name: int(value, 0) for name, value in re.findall(r'constexpr \w+ (\w+) ?= ?(0x[0-9a-fA-F]+|\d+)u?;', header)}
for line in re.findall(r'constexpr int (.*?);', header):  # constexpr int A = 1, B = 2;
    numbers.update({name: int(value) for name, value in re.findall(r'(\w+) = (\d+)(?=,|$)', line)})

messages = {name: int(value, 16) for name, value in re.findall(r'(\w+) = (0x\w+)', re.search(r'enum type : uint8_t \{(.*?)\};', header, re.S)[1])}
on_page = {name: int(value, 16) for value, name in re.findall(r'^### (0x\w\w) (\w+) \(', page, re.M)}
for name in sorted(messages.keys() | on_page.keys()):
    if messages.get(name) != on_page.get(name):
        problems.append(f'{name}: {messages.get(name)} in otp.h, {on_page.get(name)} on the page')

structs = {}
for name, body in re.findall(r'struct (\w+) \{(.*?)\n\};', header, re.S):
    fields = []
    for c_type, names in re.findall(r'(\w+) ([^;]+);', body):
        for field in names.split(','):
            field, count = re.match(r'\s*(\w+)(?:\[(\w+)\])?', field).groups()
            count = None if count is None else int(count) if count.isdigit() else numbers[count]
            fields.append((field, C_TYPES[c_type] + (f'[{count}]' if count else '')))
    structs[name] = fields

seen = set()
rows = None
for part in re.split(r'\n(?=[^|\n])', page):  # each text line, with the table after it
    found = re.search(r'`(\w+)`, (\d+) bytes', part.split('\n')[0]) if part else None
    if found:
        rows, size = found[1], int(found[2])
        if rows not in structs:
            problems.append(f'{rows}: not in otp.h')
            rows = None
    table = re.findall(r'^\| `(\w+)` \| ([a-z]+\d+(?:\[\d+\])?) \|', part, re.M)
    if not table or not rows:
        continue
    seen.add(rows)
    if table != structs[rows]:
        problems.append(f'{rows}: otp.h has {structs[rows]}, the page {table}')
    total = sum(SIZES[kind.split('[')[0]] * int((re.findall(r'\[(\d+)', kind) or [1])[0]) for _, kind in table)
    if total != size:
        problems.append(f'{rows}: the fields are {total} bytes, the page says {size}')
    rows = None
for name in sorted(structs.keys() - seen):
    problems.append(f'{name}: not on the page')

limits = re.findall(r'^\| `([A-Z_]+)` \| (\d+) \|$', page, re.M)
for name, value in limits:
    if numbers.get(name) != int(value):
        problems.append(f'{name}: {numbers.get(name)} in otp.h, {value} on the page')

for problem in problems:
    print(problem)
print(f'{len(on_page)} messages, {len(seen)} structs, {len(limits)} limits, {len(problems)} problems')
sys.exit(1 if problems else 0)
