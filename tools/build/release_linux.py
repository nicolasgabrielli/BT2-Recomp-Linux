"""The Linux release, start to finish (docs/plans/launcher/LINUX_RELEASE_PLAN.md):

    python3 tools/build/release_linux.py --disc rom/BT2-USA.iso [--skip-build]

1. builds the programs in the release container (tools/build/linux-release/Containerfile: Ubuntu 22.04, so they run on
   glibc 2.35 and newer) into build/release-linux, with libstdc++ linked in and SDL3 shipped in lib/;
2. runs the unit tests there, and the gate's battle run with the result on this PC: its VU1 hash must equal the
   recorded baseline, so the release plays exactly as the developer's build does;
3. packages it (tools/build/package.py --build build/release-linux): dist/BT2-Recomp-<version>-linux-x64.tar.gz;
4. signs it with the release key (tools/build/release_key.py) into <archive>.sig, which the updater checks.

Build a release from a tagged commit (git tag v0.3.0-linux): the version the programs report and the archive's name are
the tag, and only such builds update themselves. Publishing is a separate, deliberate step: the command is printed.

Needs Podman (rootless) and the game's code generated in this checkout (docs/guides/BUILDING.md, step 5). The image is
built once and named by its Containerfile's hash. Progress goes to work/logs/release-linux-<time>.log.
"""
import argparse,hashlib,os,shutil,subprocess,sys,time
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
BUILD='build/release-linux'
CONTAINERFILE=ROOT/'tools/build/linux-release/Containerfile'
CONFIGURE=['cmake','-S','.','-B',BUILD,'-G','Ninja Multi-Config','-DCMAKE_C_COMPILER=gcc-12','-DCMAKE_CXX_COMPILER=g++-12',
           '-DCMAKE_PREFIX_PATH=/opt/sdl3','-DBT2_PORTABLE_LINUX=ON','-DBT2_GPU_GS=ON','-DBT2_BUILD_GENERATED_PROBE=ON',
           '-DBT2_BUILD_KERNEL_PAYLOAD=ON','-DBT2_BUILD_STARTUP_KERNEL_PAYLOAD=ON']

def image():
    return 'bt2-recomp-linux-build:'+hashlib.sha256(CONTAINERFILE.read_bytes()).hexdigest()[:12]

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--disc',type=Path,required=True,help='Your disc image, for the battle run that checks the build.')
    p.add_argument('--skip-build',action='store_true',help='Package the last container build again (after the checks).')
    a=p.parse_args()
    if not shutil.which('podman'):raise SystemExit('Podman is needed for the release build: install it (Arch: sudo pacman -S podman).')
    if not (ROOT/'game/generated/bt2').is_dir():raise SystemExit("The game's code is not generated in this checkout (docs/guides/BUILDING.md, step 5).")
    log_path=ROOT/'work/logs'/time.strftime('release-linux-%Y%m%d-%H%M%S.log');log_path.parent.mkdir(parents=True,exist_ok=True)
    print(f'Log: {log_path}\n  follow it: tail -f "{log_path}"',flush=True)
    with log_path.open('w',encoding='utf-8') as log:
        def run(label,cmd,**kw):
            print(f'{time.strftime("%H:%M:%S")} {label}',flush=True);log.write(f'\n=== {label}\n$ {" ".join(map(str,cmd))}\n');log.flush()
            if subprocess.run(cmd,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,**kw).returncode:
                raise SystemExit(f'Failed: {label} (see {log_path})')
        tag=image()
        if subprocess.run(['podman','image','exists',tag]).returncode:
            run('building the release container (once)',['podman','build','-t',tag,'-f',str(CONTAINERFILE),str(CONTAINERFILE.parent)])
        if not a.skip_build:
            inside=' && '.join([' '.join(f"'{c}'" if ' ' in c else c for c in CONFIGURE),
                                f'cmake --build {BUILD} --config Release',
                                f'mkdir -p {BUILD}/Release/lib && cp -L /opt/sdl3/lib/libSDL3.so.0 {BUILD}/Release/lib/ && cp /opt/sdl3/LICENSE.txt {BUILD}/Release/lib/SDL3-LICENSE.txt',
                                f'ctest --test-dir {BUILD} -C Release -j 6 --output-on-failure'])
            run('building the programs in the container (the first build takes a while)',
                ['podman','run','--rm','--userns=keep-id','-v',f'{ROOT}:{ROOT}:z','-w',str(ROOT),tag,'bash','-c',inside])
        run('the battle run with the release build (it must equal the recorded result)',
            [sys.executable,str(ROOT/'tools/gate/battle_run.py'),'--disc',str(a.disc.resolve()),'--build',BUILD,
             '--report',str(ROOT/'work/bt2-generation/release-battle.json')])
        run('packaging',[sys.executable,str(ROOT/'tools/build/package.py'),'--build',BUILD])
        version=subprocess.run(['git','describe','--tags','--always','--dirty'],cwd=ROOT,capture_output=True,text=True,check=True).stdout.strip()
        archive=ROOT/'dist'/(f'BT2-Recomp-{version}'+('-x64' if version.endswith('-linux') else '-linux-x64')+'.tar.gz')
        sys.path.insert(0,str(ROOT/'tools/build'));import release_key
        if release_key.KEY.exists() and release_key.header_key()!=bytes(32):
            run('signing',[sys.executable,str(ROOT/'tools/build/release_key.py'),'--sign',str(archive)])
            signed=True
        else:signed=False
    print(f'{archive}' + (f'\n{archive}.sig' if signed else '\nNot signed (no release key: tools/build/release_key.py --create); the updater will not offer it.'))
    if '-g' in version or version.endswith('-dirty'):print('This is a development build (not a tag): it will not update itself.')
    elif signed:print(f'To publish: gh release create {version} "{archive}" "{archive}.sig" --title "{version}" --notes-file <notes>')

if __name__=='__main__':main()
