"""Package the player's programs as a release folder and zip under dist/ (docs/guides/release/).

    python tools/build/package.py [--config Release] [--out dist] [--build build/probe]

On Linux it packages a release build (tools/build/release_linux.py builds one in a container and calls this with
--build build/release-linux): the programs, SDL3 in lib/, install.sh, as BT2-Recomp-<version>-linux-x64.tar.gz. Its
programs are checked to need no glibc newer than 2.35.

The folder holds what a player needs besides their own game: the game program, the launcher and the runtime
(build/probe/<config>), the MSVC runtime DLLs they load (Visual Studio's redistributable files, shipped next to the
programs), the launcher's pictures, empty data folders with a note each (the player's disc image, HD texture packs),
the release readme, saves guide and online setup guide, the license, the third-party notices and where the source is. No disc
image, game executable, texture pack, save, setting or capture of the console goes in.

Releases follow BT3-Recomp's model (docs/project/LEGAL.md, docs/plans/launcher/RELEASE_PLAN.md): the runtime ships
with the game's code compiled in; the game's data stays on the player's disc.
"""
import argparse,json,os,re,shutil,subprocess,sys,tarfile,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools/build'));sys.path.insert(0,str(ROOT/'tools/ps2recomp'))
LINUX=os.name!='nt'
PROGRAMS=('bt2-game','bt2-launcher','bt2-entry-probe') if LINUX else ('bt2-game.exe','bt2-launcher.exe','bt2-entry-probe.exe')
GLIBC_BASELINE=(2,35) # Ubuntu 22.04's, the release container's (tools/build/linux-release/Containerfile).
# Left out: the launcher's logo is the game's own title logo (the publishers' artwork); without it the launcher shows its title.
LEFT_OUT={'logo.png'}
CRT=('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll') # What the programs import (dumpbin /dependents), beyond Windows' own.
FORBIDDEN=re.compile(r'(\.(iso|cue|chd|img|mdf|mds|nrg|bin|pdb|ilk|map)$)|(^SLUS[_-]?214\.?41)',re.I) # .bin: captures, dumps.
DATA_NOTE='Put your own disc image of the game here (Dragon Ball Z: Budokai Tenkaichi 2, USA, SLUS-21441), as an .iso file.\nThe launcher finds it here.\n'
TEXTURE_NOTE='HD textures (optional): put a PCSX2 texture pack for the game here, in a folder of its own:\n  data\\textures\\<pack name>\\replacements\\...\nThen switch on "HD textures" under Settings, Graphics in the launcher.\n'
if LINUX:
    DATA_NOTE=('Your disc image of the game (Dragon Ball Z: Budokai Tenkaichi 2, USA, SLUS-21441), as an .iso file, goes here.\n'
               'The launcher puts it here when you choose it the first time you press Play; you can also copy it here yourself.\n')
    TEXTURE_NOTE=TEXTURE_NOTE.replace('\\','/')

def redistributable(vs_root):
    """The x64 C runtime folder of Visual Studio's redistributable files (the newest version)."""
    folders=sorted((Path(vs_root)/'VC/Redist/MSVC').glob('*/x64/Microsoft.VC*.CRT'))
    if not folders:raise SystemExit('Visual Studio has no x64 C runtime redistributable files (VC/Redist/MSVC)')
    return folders[-1]

def header_license(path):
    """The license comment at the top of a source header: its lines from the copyright to "THE SOFTWARE.", without "// "."""
    lines=path.read_text(encoding='utf-8',errors='replace').splitlines()
    start=next((n for n,line in enumerate(lines) if 'Copyright' in line),None)
    end=next((n for n,line in enumerate(lines) if start is not None and n>start and line.strip()=='// THE SOFTWARE.'),None)
    if start is None or end is None:raise SystemExit(f'No license comment in {path}')
    return '\n'.join(line[3:] if line.startswith('// ') else line.lstrip('/') for line in lines[start:end+1])+'\n'

def notices(dependencies,build=None):
    """THIRD-PARTY-NOTICES.txt: each component the runtime links, with its license text."""
    lock=json.loads((ROOT/'config/parallel_gs.lock.json').read_text(encoding='utf-8'))['parallel-gs']
    gs=next(dependencies.glob('parallel-gs-*'));xx=next(dependencies.glob('xxhash-*'))
    parts=[('paraLLEl-GS',f"{lock['repository']} at {lock['revision']}, built with this project's patches (see SOURCE.txt). LGPL-3.0.",gs/'COPYING.LGPLv3'),
           ('Granite (part of paraLLEl-GS)','MIT.',gs/'Granite/LICENSE'),
           ('volk (part of Granite)','MIT.',gs/'Granite/third_party/volk/LICENSE.md'),
           ('Vulkan headers (part of Granite)','Apache-2.0 or MIT.',gs/'Granite/third_party/khronos/vulkan-headers/LICENSE.md'),
           ('AMD FidelityFX Super Resolution 1 (part of Granite)','MIT. Its shader headers (ffx_fsr1.h, ffx_a.h) are compiled into the window\'s "Upscaling: FSR 1" shaders.',
            header_license(gs/'Granite/assets/shaders/post/ffx-fsr/ffx_fsr1.h')),
           ('xxHash','BSD 2-Clause (the library), compiled into the runtime.',xx/'LICENSE'),
           ('Microsoft Visual C++ runtime (msvcp140.dll, vcruntime140.dll, vcruntime140_1.dll)','Distributed under the Visual Studio redistributable terms.',None)]
    if LINUX:
        parts[-1:]=[('SDL3 (lib/libSDL3.so.0)','Simple DirectMedia Layer, built from its release 3.4.22 (zlib license).',build/'lib/SDL3-LICENSE.txt'),
                    ('GNU C++ library and GCC runtime (linked into the programs)','GPL-3.0 with the GCC Runtime Library Exception, which allows this.',None)]
    text='Third-party components in this release\n=======================================\n'
    for name,about,path in parts:
        text+=f'\n\n{name}\n{"-"*len(name)}\n{about}\n'
        if isinstance(path,str):text+='\n'+path # The license text itself.
        elif path:
            if not path.is_file():raise SystemExit(f'License file missing: {path}')
            text+='\n'+path.read_text(encoding='utf-8',errors='replace')
    return text

def git(*args):return subprocess.run(['git',*args],cwd=ROOT,capture_output=True,text=True,check=True).stdout.strip()

def plan(build,crt):
    """(source, path in the package) for every file; text files as (str contents, path)."""
    files=[(build/name,name) for name in PROGRAMS]
    files+=[(build/'lib/libSDL3.so.0','lib/libSDL3.so.0'),(ROOT/'tools/build/linux-release/install.sh','install.sh')] if LINUX else [(crt/name,name) for name in CRT]
    files+=[(path,'assets/'+path.relative_to(build/'assets').as_posix()) for path in sorted((build/'assets').rglob('*')) if path.is_file() and path.name not in LEFT_OUT]
    files+=[(ROOT/'docs/guides/release/README.md','README.txt'),(ROOT/'docs/guides/release/ONLINE_SETUP.md','ONLINE-SETUP.txt'),(ROOT/'docs/guides/release/SAVES.md','SAVES.txt'),(ROOT/'LICENSE','LICENSE.txt')]
    files+=[(DATA_NOTE,'data/PUT YOUR GAME HERE.txt'),(TEXTURE_NOTE,'data/textures/PUT HD TEXTURE PACKS HERE.txt')]
    for source,target in files:
        if FORBIDDEN.search(Path(target).name):raise SystemExit(f'Refused: {target} looks like game content or a build leftover')
        if isinstance(source,Path) and not source.is_file():raise SystemExit(f'Missing: {source}')
    return files

def glibc_needed(program):
    """The newest glibc version a Linux program asks for (its dynamic symbols' versions)."""
    out=subprocess.run(['objdump','-T',str(program)],capture_output=True,text=True,check=True).stdout
    versions=[tuple(int(n) for n in v.split('.')) for v in re.findall(r'GLIBC_(\d+\.\d+(?:\.\d+)?)',out)]
    return max(versions,default=(0,))

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--config',choices=('Release','Debug'),default='Release');p.add_argument('--out',type=Path,default=ROOT/'dist')
    p.add_argument('--build',default='build/probe',help='The build folder (default: %(default)s).')
    a=p.parse_args()
    version=git('describe','--tags','--always','--dirty')
    # Linux: BT2-Recomp-<version>-linux-x64, the updater's suffix (runtime/host/updater.h); a tag that already ends in
    # "-linux" (this fork's) is not repeated.
    name=f'BT2-Recomp-{version}'+(('-x64' if version.endswith('-linux') else '-linux-x64') if LINUX else '')
    folder=a.out/name;zipped=a.out/(name+('.tar.gz' if LINUX else '.zip'))
    build=ROOT/a.build/a.config
    if LINUX:
        files=plan(build,None)
        for program in PROGRAMS:
            if glibc_needed(build/program)>GLIBC_BASELINE:
                raise SystemExit(f'{program} needs a glibc newer than {GLIBC_BASELINE}: build it with tools/build/release_linux.py')
    else:
        from msvc import installation
        files=plan(build,redistributable(installation()))
    extra=[(notices(ROOT/'work/dependencies',build),'THIRD-PARTY-NOTICES.txt'),
           (f"Source code: {git('remote','get-url','origin').removesuffix('.git')} at commit {git('rev-parse','HEAD')} (GPL-3.0, LICENSE.txt).\n"
            "paraLLEl-GS (LGPL-3.0) is built from its repository at the revision in config/parallel_gs.lock.json with the patches in\n"
            "tools/graphics/gpu/ of that source; the build scripts there rebuild it.\n",'SOURCE.txt')]
    if folder.exists():shutil.rmtree(folder)
    for source,target in files+extra:
        path=folder/target;path.parent.mkdir(parents=True,exist_ok=True)
        if isinstance(source,Path):shutil.copy2(source,path)
        else:path.write_text(source,encoding='utf-8',newline='\n' if LINUX else '\r\n')
    zipped.unlink(missing_ok=True)
    if LINUX: # A tar keeps the programs and install.sh executable.
        with tarfile.open(zipped,'w:gz',compresslevel=6) as z:z.add(folder,arcname=name)
    else:
        with zipfile.ZipFile(zipped,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
            for path in sorted(folder.rglob('*')):
                if path.is_file():z.write(path,Path(name)/path.relative_to(folder))
    size=sum(f.stat().st_size for f in folder.rglob('*') if f.is_file())
    print(f'{folder} ({len(files)+len(extra)} files, {size/2**20:.0f} MB)\n{zipped} ({zipped.stat().st_size/2**20:.0f} MB)')

if __name__=='__main__':main()
