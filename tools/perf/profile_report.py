"""Names the places of a sample profile (BT2_SAMPLE_PROFILE, BT2_SAMPLE_GS_THREADS) with the linker's map file
(Windows) or the program itself (Linux, its symbols read with nm).

Usage: profile_report.py PROFILE MAP|PROGRAM [--top N] [--module NAME] [--inclusive]

The profile holds one line per place: module file name, offset in the module (hex), samples and,
for a place in another module, the offset of the program's code that called into it (0: unknown). The
map file (linked with /MAP) lists each function's address; an offset belongs to the function with
the highest address not above it. Places in other modules are summed per module and caller.
`--inclusive` (Linux profiles, which keep each sample's frames in PROFILE.stacks): each function's share of the samples
with it anywhere on the stack, so the time inside it with what it calls.
"""
import argparse, bisect, collections, re, subprocess
from pathlib import Path


def read_program(path):
    """Returns sorted [(offset, name)] of an ELF program's functions (a position-independent program: offsets from 0)."""
    out = subprocess.run(['nm', '-C', '-n', '--defined-only', str(path)], check=True, capture_output=True, text=True).stdout
    symbols = []
    for line in out.splitlines():
        parts = line.split(' ', 2)
        if len(parts) == 3 and parts[1] in ('T', 't', 'W', 'w'): symbols.append((int(parts[0], 16), parts[2]))
    symbols.sort()
    return symbols


def is_elf(path):
    with open(path, 'rb') as f: return f.read(4) == b'\x7fELF'


def read_map(path):
    """Returns (preferred load address, sorted [(address, name)]) of a MSVC map file."""
    base = None; symbols = []
    for line in Path(path).read_text(errors='replace').splitlines():
        if base is None:
            m = re.search(r'Preferred load address is ([0-9a-fA-F]+)', line)
            if m: base = int(m.group(1), 16)
            continue
        # " 0001:00000000       name                       0000000140001000 f   object"
        m = re.match(r'\s+[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s', line)
        if m and int(m.group(2), 16) >= base: symbols.append((int(m.group(2), 16) - base, m.group(1)))
    if base is None: raise ValueError('Not a linker map file: no preferred load address')
    symbols.sort()
    return symbols


def report(profile, symbols, module):
    """Returns (total samples, Counter by function or module)."""
    lines = Path(profile).read_text().splitlines()
    total = int(lines[0].split()[1]); counts = collections.Counter(); addresses = [a for a, _ in symbols]
    def named(offset):
        at = bisect.bisect_right(addresses, offset) - 1
        return symbols[at][1] if at >= 0 else '[before the first symbol]'
    for line in lines[1:]:
        name, offset, samples, caller = line.rsplit(' ', 3)
        if name.lower() != module.lower():
            counts['[' + name + ']' + (' <- ' + named(int(caller, 16)) if int(caller, 16) else '')] += int(samples); continue
        counts[named(int(offset, 16))] += int(samples)
    return total, counts


def inclusive(profile, symbols):
    """Returns (total samples, Counter of the samples with each function on the stack) from PROFILE.stacks."""
    total = int(Path(profile).read_text().splitlines()[0].split()[1]); counts = collections.Counter(); addresses = [a for a, _ in symbols]
    for line in Path(str(profile) + '.stacks').read_text().splitlines():
        samples, *frames = line.split()
        names = set()
        for frame in frames:
            at = bisect.bisect_right(addresses, int(frame, 16)) - 1
            names.add(symbols[at][1] if at >= 0 else '[before the first symbol]')
        for name in names: counts[name] += int(samples)
    return total, counts


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('profile'); p.add_argument('map'); p.add_argument('--top', type=int, default=40)
    p.add_argument('--module', default=None, help='the program module (default: the program\'s file name, or bt2-entry-probe.exe with a map)')
    p.add_argument('--inclusive', action='store_true')
    a = p.parse_args()
    elf = is_elf(a.map)
    symbols = read_program(a.map) if elf else read_map(a.map)
    module = a.module or (Path(a.map).name if elf else 'bt2-entry-probe.exe')
    total, counts = inclusive(a.profile, symbols) if a.inclusive else report(a.profile, symbols, module)
    print(f'{total} samples')
    for name, samples in counts.most_common(a.top):
        print(f'{samples / total * 100:6.2f}%  {samples:7d}  {name[:110]}')


if __name__ == '__main__':
    main()
