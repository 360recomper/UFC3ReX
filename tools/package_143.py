"""Package the verified Windows x64 program, with no player files or mod pack."""
import argparse
import hashlib
import json
import re
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PREFIX = "UFC3-Recomp-v1.4.3/"

def digest(data):
    return hashlib.sha256(data).hexdigest()

def package(runtime, launcher, output):
    support = (ROOT / 'launcher/Support.cs').read_text(encoding='utf-8-sig')
    required = dict(re.findall(r'\["([^"]+)"\]="([A-F0-9]{64})"', support))
    required['recomplauncher.json'] = re.search(r'\[Descriptor\]="([A-F0-9]{64})"', support)[1]
    required['ufc3.exe'] = re.search(r'Resolve\("ufc3.exe"\)\) != "([A-F0-9]{64})"', support)[1]
    if len(required) != 20:
        raise ValueError("Unexpected support manifest. Check launcher source.")
    runtime_hashes = json.loads((ROOT/'tools/release/runtime.json').read_bytes())
    files = {name:runtime/name for name in runtime_hashes}
    files.update({name:ROOT/'launcher/Release'/name for name in required})
    files['recomplauncher.json'] = ROOT/'recomplauncher.json'
    files['ufc3.exe'] = runtime/'ufc3.exe'
    files['UFC3 Launcher.exe'] = launcher
    for name in ['README.md','LICENSE.txt','CREDITS.md']:
        files[name] = ROOT/'tools/release'/name
    expected = {**runtime_hashes, **required}
    if len(files) != 37:
        raise ValueError("Unexpected package size")
    for name, path in files.items():
        if name in expected and digest(path.read_bytes()).upper() != expected[name].upper():
            raise ValueError(f"Incorrect {name}. Check engine and launcher pins before packaging.")
    with zipfile.ZipFile(output, 'x', zipfile.ZIP_DEFLATED, compresslevel=1) as archive:
        archive.writestr(PREFIX+'mods/', b'')
        for name,path in files.items():
            archive.writestr(PREFIX+name, path.read_bytes())
    with zipfile.ZipFile(output) as archive:
        for name,path in files.items():
            if digest(archive.read(PREFIX+name)) != digest(path.read_bytes()):
                raise ValueError(name)
    print(digest(output.read_bytes()),output)

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ['runtime','launcher','output']:
        parser.add_argument('--'+key, type=Path, required=True)
    package(**vars(parser.parse_args()))
