"""The paraLLEl-GS replacement shader headers match the patched sources (build_parallel_gs_shaders.py --check)."""
import json
import pathlib
import subprocess
import sys
import unittest

from test_build_native_shaders import has_glslc

TOOL = pathlib.Path(__file__).with_name('build_parallel_gs_shaders.py')
ROOT = pathlib.Path(__file__).resolve().parents[3]


def has_checkout():
    lock = json.loads((ROOT / 'config' / 'parallel_gs.lock.json').read_text(encoding='utf-8'))
    folder = ROOT / 'work' / 'dependencies' / f"parallel-gs-{lock['parallel-gs']['revision'][:12]}"
    return (folder / 'gs' / 'shaders' / 'ubershader_replacement.hpp').exists()


class ParallelGsShaderHeaders(unittest.TestCase):
    @unittest.skipUnless(has_glslc(), 'glslc (Vulkan SDK) not installed')
    @unittest.skipUnless(has_checkout(), 'no patched paraLLEl-GS checkout (tools/graphics/gpu/fetch_parallel_gs.py)')
    def test_headers_current(self):
        result = subprocess.run([sys.executable, str(TOOL), '--check'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr or result.stdout)


if __name__ == '__main__':
    unittest.main()
