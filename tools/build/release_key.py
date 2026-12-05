"""The release signing key (docs/plans/launcher/LINUX_RELEASE_PLAN.md, Phase 3): the updater installs only an archive
signed with it (runtime/host/release_check.h).

    python3 tools/build/release_key.py --create          make the key (once): the private half in
                                                          ~/.config/bt2-recomp/release-signing-key.pem, the public half
                                                          written into runtime/host/release_key.h (commit that file)
    python3 tools/build/release_key.py --sign <file>     write <file>.sig (Ed25519, 64 bytes)
    python3 tools/build/release_key.py --verify <file>   check <file>.sig against the public half

Keep the private half safe and out of the repository: whoever has it can make the programs install anything. Losing it
means a new key, and releases made before it cannot update to ones made after it. Uses OpenSSL (3.0 or newer).
"""
import argparse,os,re,subprocess,sys,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
HEADER=ROOT/'runtime/host/release_key.h'
KEY=Path(os.environ.get('BT2_RELEASE_KEY',Path.home()/'.config/bt2-recomp/release-signing-key.pem'))

def public_key(private=KEY):
    der=subprocess.run(['openssl','pkey','-in',str(private),'-pubout','-outform','DER'],capture_output=True,check=True).stdout
    return der[-32:]

def header_key():
    """The public key in runtime/host/release_key.h (32 bytes; all zero when none was made)."""
    text=HEADER.read_text(encoding='utf-8')
    values=re.search(r'release_public_key\{([^}]*)\}',text).group(1)
    numbers=[int(v,16) for v in re.findall(r'0x([0-9a-fA-F]{2})',values)]
    return bytes(numbers) if numbers else bytes(32)

def write_header(key):
    body=','.join(f'0x{b:02x}' for b in key)
    HEADER.write_text('''// The public half of the key this port's releases are signed with (host/release_check.h). Written by
// tools/build/release_key.py --create, which keeps the private half outside the repository. All zero: no key yet, and
// the programs check for no updates.
#pragma once
#include <array>
#include <cstdint>

inline constexpr std::array<std::uint8_t,32> release_public_key{'''+body+'''};
''',encoding='utf-8')

def sign(path):
    signature=Path(str(path)+'.sig')
    subprocess.run(['openssl','pkeyutl','-sign','-rawin','-inkey',str(KEY),'-in',str(path),'-out',str(signature)],check=True)
    if signature.stat().st_size!=64:raise SystemExit(f'{signature} is not an Ed25519 signature')
    return signature

def verify(path):
    key=header_key()
    if key==bytes(32):raise SystemExit('No release key in runtime/host/release_key.h (release_key.py --create)')
    with tempfile.TemporaryDirectory() as folder:
        # The public key as OpenSSL reads it: Ed25519's DER prefix and the 32 bytes.
        pem=Path(folder)/'public.der';pem.write_bytes(bytes.fromhex('302a300506032b6570032100')+key)
        done=subprocess.run(['openssl','pkeyutl','-verify','-rawin','-pubin','-keyform','DER','-inkey',str(pem),
                             '-in',str(path),'-sigfile',str(path)+'.sig'],capture_output=True,text=True)
    return done.returncode==0

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    g=p.add_mutually_exclusive_group(required=True)
    g.add_argument('--create',action='store_true');g.add_argument('--sign',type=Path);g.add_argument('--verify',type=Path)
    a=p.parse_args()
    if a.create:
        if KEY.exists():raise SystemExit(f'A key is already at {KEY}; it is kept (delete it yourself to make another).')
        KEY.parent.mkdir(parents=True,exist_ok=True)
        old=os.umask(0o077)
        try:subprocess.run(['openssl','genpkey','-algorithm','ed25519','-out',str(KEY)],check=True)
        finally:os.umask(old)
        write_header(public_key())
        print(f'The private key is at {KEY}: keep it safe and out of the repository.\n'
              f'The public key is written into {HEADER.relative_to(ROOT)}: commit it, and build the release with it.')
    elif a.sign:
        if not KEY.exists():raise SystemExit(f'No release key at {KEY} (release_key.py --create)')
        if public_key()!=header_key():raise SystemExit('The key does not match runtime/host/release_key.h: releases signed with it would not install.')
        print(sign(a.sign))
    else:
        ok=verify(a.verify);print('signature valid' if ok else 'signature NOT valid');sys.exit(0 if ok else 1)

if __name__=='__main__':main()
