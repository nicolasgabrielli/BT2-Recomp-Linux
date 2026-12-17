import sys, tempfile, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
import list_latency


class ListLatencyTest(unittest.TestCase):
    def test_lists_to_pictures(self):
        with tempfile.TemporaryDirectory() as folder:
            lists = Path(folder) / 'latency.txt.lists'
            presents = Path(folder) / 'presents.txt'
            # Sixteen lists 33 ms apart (fields 10, 12, ...); each is shown first by an in-between picture 5 ms after it was
            # sent and by its own picture 30 ms after it. A present without a tag (0) shows none of them.
            lists.write_text(''.join(f'{10 + 2 * n} {1000000 + 33000 * n}\n' for n in range(16)), encoding='utf-8')
            rows = []
            for n in range(16):
                sent = 1000000 + 33000 * n
                rows.append(f'{sent + 5000} 0 0 0 0 0 0 0 {10 + 2 * n}\n')
                rows.append(f'{sent + 30000} 1 0 0 0 0 0 0 {10 + 2 * n}\n')
            rows.append('2000000 1 0 0 0 0 0 0 0\n')
            presents.write_text(''.join(rows), encoding='utf-8')
            read = list_latency.read_lists(lists)
            s = list_latency.summary(read, *list_latency.read_presents(presents, read))
            # The middle three quarters: lists 2 to 13.
            self.assertEqual(s['first'], [5.0] * 12)
            self.assertEqual(s['own'], [30.0] * 12)
            self.assertEqual(set(s['gaps']), {25.0, 8.0})


if __name__ == '__main__':
    unittest.main()
