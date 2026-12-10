#!/usr/bin/env python3
"""Make a Steam Deck kit: the Linux launcher (this checkout's source, mods included), the files
to build it into a Flatpak on the Deck, and a Windows install's mod data to import there.

    python linux/deck-kit/make-deck-kit.py --data <Windows launcher data folder> --output <folder>

Runs on Windows or Linux (needs dotnet 8 or newer, as linux/package-launcher-linux.py). Writes
<output>/FM4-Deck-Kit/ and <output>/FM4-Deck-Kit.tar.gz (the same, with Unix permissions kept).
On the Deck: unpack it, then ./install-deck.sh, build the game in the launcher, ./import-mods.sh.

From the data folder it takes only what the mods and saves need: config/launcher.toml,
config/graphics.toml (import-mods.py reads only the tonemap keys from it), config/head_motion.ini,
music/, game/Media/Camera/CameraPhysics.xml and profiles/ (without links: a profile's link to the
Disc 2 install is left out). No disc files beyond that camera file.
"""
import argparse
import datetime
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / 'linux/deck-kit'
FLATPAK = ROOT / 'linux/flatpak'
APP_ID = 'io.github.waterbiscuit5.FM4StaticRecomp'
LAUNCHER = 'FM4StaticRecomp-Launcher-linux-x64'
KIT = 'FM4-Deck-Kit'
MOD_DATA = ('config/launcher.toml', 'config/graphics.toml', 'config/head_motion.ini',
            'game/Media/Camera/CameraPhysics.xml', 'music', 'profiles')
EXECUTABLES = ('install-deck.sh', 'import-mods.sh', 'import-mods.py', 'fm4-launcher.sh')


def log(text):
    print(f'{datetime.datetime.now():%H:%M:%S} {text}', flush=True)


def git(*arguments):
    return subprocess.check_output(['git', '-C', str(ROOT), *arguments], text=True).strip()


def tar_permissions(member):
    member.uid = member.gid = 0
    member.uname = member.gname = ''
    member.mode = 0o755 if member.isdir() or Path(member.name).name in EXECUTABLES else 0o644
    return member


def skip_links(folder, names):
    """copytree ignore: links and junctions, such as a profile's link to the Disc 2 install
    (user/0000000000000000), which is disc content the Deck's launcher installs itself."""
    skipped = [n for n in names if (Path(folder) / n).is_symlink() or (Path(folder) / n).is_junction()]
    for name in skipped:
        log(f'  skip link {Path(folder) / name}')
    return skipped


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--data', type=Path, required=True, help="the Windows launcher's data folder")
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    data, output = args.data.resolve(), args.output.resolve()
    kit = output / KIT
    if not (data / 'setup-state.json').exists():
        parser.error(f'{data} is not a launcher data folder (no setup-state.json)')
    if kit.exists() or (output / f'{KIT}.tar.gz').exists():
        parser.error(f'{kit} already exists; use a fresh --output')
    kit.mkdir(parents=True)

    commit, branch = git('rev-parse', '--short', 'HEAD'), git('branch', '--show-current')
    dirty = bool(git('status', '--porcelain'))
    log(f'source {branch} {commit}{" (uncommitted changes)" if dirty else ""}')

    log('launcher: packaging for linux-x64')
    staging = output / '.launcher'
    subprocess.run([sys.executable, str(ROOT / 'linux/package-launcher-linux.py'), '--output-dir', str(staging)],
                   check=True)
    shutil.move(str(staging / f'{LAUNCHER}.tar.gz'), kit / f'{LAUNCHER}.tar.gz')
    shutil.rmtree(staging)

    log('flatpak: manifest and start script')
    (kit / 'flatpak').mkdir()
    manifest = (FLATPAK / f'{APP_ID}.yml').read_text(encoding='utf-8')
    old = f'path: ../../out/flatpak/launcher/{LAUNCHER}.tar.gz'
    if manifest.count(old) != 1:
        sys.exit(f'FAIL: the Flatpak manifest no longer names {old}')
    (kit / 'flatpak' / f'{APP_ID}.yml').write_text(
        manifest.replace(old, f'path: ../{LAUNCHER}.tar.gz'), encoding='utf-8', newline='\n')
    for name in ('fm4-launcher.sh', f'{APP_ID}.desktop'):
        shutil.copy2(FLATPAK / name, kit / 'flatpak' / name)
    for name in ('install-deck.sh', 'import-mods.sh', 'import-mods.py', 'README.txt'):
        shutil.copy2(HERE / name, kit / name)

    log(f'mod data from {data}')
    mods = kit / 'mods-data'
    for name in MOD_DATA:
        source = data / name
        if not source.exists():
            log(f'  {name}: not there, skipped')
            continue
        target = mods / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if source.is_dir():
            shutil.copytree(source, target, ignore=skip_links)
            size = sum(p.stat().st_size for p in target.rglob('*') if p.is_file())
        else:
            shutil.copy2(source, target)
            size = target.stat().st_size
        log(f'  {name}: {size / 1048576:.1f} MB')
    (mods / 'SOURCE.txt').write_text(f'{data}\n{datetime.datetime.now():%Y-%m-%d %H:%M}\n', encoding='utf-8')

    (kit / 'KIT-VERSION.txt').write_text(
        f'{branch} {commit}{" dirty" if dirty else ""}, made {datetime.datetime.now():%Y-%m-%d %H:%M}\n',
        encoding='utf-8', newline='\n')

    archive = output / f'{KIT}.tar.gz'
    log(f'packing {archive.name}')
    with tarfile.open(archive, 'w:gz') as packed:
        packed.add(kit, arcname=KIT, filter=tar_permissions)
    log(f'PASS: {archive} ({archive.stat().st_size / 1048576:.0f} MB)')


if __name__ == '__main__':
    main()
