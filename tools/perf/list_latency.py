"""Time from each display list the game sends to the pictures that show it.

    python tools/perf/list_latency.py <latency log> <present times>

<latency log> is BT2_LATENCY_LOG's path (the probe writes <path>.lists: the field that sent each list and when) and
<present times> BT2_PRESENT_TIMES' file (each present, its kind and, last, the field of the list it shows). Over the
middle three quarters of the run it prints, for each list, the time from its sending to the first picture that shows it
(an in-between picture blended towards it, or its own) and to its own picture, and the gaps between presents.
"""
import sys


def read_lists(path):
    """{field: microseconds} of each list sent (<latency log>.lists)."""
    lists = {}
    with open(path) as f:
        for line in f:
            field, us = line.split()
            lists[int(field)] = int(us)
    return lists


def read_presents(path, lists):
    """The first present showing each list, its own (main) present, and every present's time."""
    first, own, times = {}, {}, []
    with open(path) as f:
        for line in f:
            c = line.split()
            if len(c) < 9:
                continue
            at, main_picture, tag = int(c[0]), c[1] == '1', int(c[8])
            times.append(at)
            if tag in lists:
                first.setdefault(tag, at)
                if main_picture:
                    own.setdefault(tag, at)
    return first, own, times


def percentile(values, q):
    return values[min(len(values) - 1, int(q * len(values)))]


def summary(lists, first, own, times):
    """Milliseconds from sending to the first and to the own picture over the middle of the run, and the gaps."""
    fields = sorted(lists)
    middle = fields[len(fields) // 8: len(fields) * 7 // 8]
    result = {}
    for name, shown in (('first', first), ('own', own)):
        result[name] = sorted((shown[f] - lists[f]) / 1000 for f in middle if f in shown)
    lo, hi = lists[middle[0]], lists[middle[-1]]
    result['gaps'] = sorted((b - a) / 1000 for a, b in zip(times, times[1:]) if lo <= a <= hi)
    result['seconds'] = (hi - lo) / 1e6
    return result


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    lists = read_lists(sys.argv[1] + '.lists')
    if len(lists) < 8:
        sys.exit('Too few lists in ' + sys.argv[1] + '.lists')
    s = summary(lists, *read_presents(sys.argv[2], lists))
    for label, name in (('sent to first picture', 'first'), ('sent to own picture  ', 'own')):
        v = s[name]
        if not v:
            print(label + ': none')
            continue
        print(f'{label}: {len(v)} lists, median {percentile(v, .5):.1f} ms, p10 {percentile(v, .1):.1f}, '
              f'p90 {percentile(v, .9):.1f}, p99 {percentile(v, .99):.1f}')
    gaps = s['gaps']
    if gaps:
        print(f'gaps between presents: {len(gaps)}, {len(gaps) / s["seconds"]:.1f} a second, median '
              f'{percentile(gaps, .5):.2f} ms, p90 {percentile(gaps, .9):.2f}, p99 {percentile(gaps, .99):.2f}, '
              f'over 25 ms {sum(g > 25 for g in gaps)}')


if __name__ == '__main__':
    main()
