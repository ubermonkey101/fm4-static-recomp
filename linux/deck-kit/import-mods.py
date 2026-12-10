#!/usr/bin/env python3
"""Bring a Windows install's mod settings, FH2 music, tuned camera file and saves into this
Linux install's game data. Started by import-mods.sh inside the Flatpak; also works for the
tarball launcher with --data.

    python3 import-mods.py <kit>/mods-data [--data <launcher data folder>] [--dry-run]

What it does, each step logged:
  launcher.toml  the MODS page switches and their settings, the profile choice and the general
                 options are copied over this install's values. Windows-only and per-PC keys
                 are left alone; the race music folder is pointed at the copied FH2 music.
  graphics.toml  only the tonemap mod's EXPOSURE and CONTRAST. The rest of the Windows file
                 is tuned for a desktop GPU (DLSS, 3x resolution), so it is not copied.
  head_motion.ini  the head motion mod's per-view settings.
  music/         the FH2 radio mod's tracks, already copied from the FH2 disc on Windows.
  game/Media/Camera/CameraPhysics.xml  the head motion preset's tuned camera file, only if this
                 install's file is still the game's own (its original is kept beside it, as the
                 Windows installer does).
  profiles/      each profile folder (saves, achievements, AI drivers' memory), copied over
                 this install's folder of the same name.

Every file it replaces is first copied to data/backups/import-mods-<time>/.
"""
import argparse
import datetime
import hashlib
import os
from pathlib import Path
import shutil
import sys

# The game's own CameraPhysics.xml (Rev 1 and 1.0 discs), as in mods/head-motion/Install-HeadMotion.ps1.
CAMERA_ORIGINAL_SHA256 = '420C98C461C521B049104554ADAB948F442A5975C3B44F52BA9232665A306C5D'
# launcher.toml keys that describe the Windows PC, not the player's choices.
LAUNCHER_SKIP = {
    'active_version', 'previous_version', 'accepted_microsoft_licence', 'toolchain_source',
    'present_via_dxgi', 'build_jobs', 'saves_folder', 'menu_music_folder', 'race_music_folder',
    'window_size', 'windowed', 'command_line_options',
}
GRAPHICS_KEYS = ('fm4_exposure_offset', 'fm4_contrast_offset')

STAMP = datetime.datetime.now().strftime('%Y%m%d-%H%M%S')


class Importer:
    def __init__(self, kit, data, dry_run):
        self.kit = kit
        self.data = data
        self.dry_run = dry_run
        self.backups = data / 'backups' / f'import-mods-{STAMP}'
        self.log_file = None
        self.failures = 0

    def log(self, text):
        line = f'{datetime.datetime.now():%Y-%m-%d %H:%M:%S} {text}'
        print(line, flush=True)
        if self.log_file:
            self.log_file.write(line + '\n')
            self.log_file.flush()

    def fail(self, text):
        self.failures += 1
        self.log('FAIL: ' + text)

    def back_up(self, path):
        """Copies a file or folder of the data folder into this run's backup folder."""
        if not path.exists():
            return
        target = self.backups / path.relative_to(self.data)
        self.log(f'  backup {path.relative_to(self.data)} -> {target.relative_to(self.data)}')
        if self.dry_run:
            return
        target.parent.mkdir(parents=True, exist_ok=True)
        if path.is_dir():
            shutil.copytree(path, target, symlinks=True)  # never follow the Disc 2 link
        else:
            shutil.copy2(path, target)

    def copy_file(self, source, target):
        self.log(f'  copy {source.relative_to(self.kit)} -> {target.relative_to(self.data)} ({source.stat().st_size} bytes)')
        if not self.dry_run:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)

    # --- launcher.toml and graphics.toml: flat "key = value" files -------------------------------

    @staticmethod
    def read_keys(path):
        keys = {}
        if path.exists():
            for line in path.read_text(encoding='utf-8').splitlines():
                key, sep, value = line.partition('=')
                if sep and not line.lstrip().startswith('#'):
                    keys[key.strip()] = value.strip()
        return keys

    def merge_keys(self, path, updates):
        """Sets keys in a flat TOML file in place, keeping its other lines and their order."""
        lines = path.read_text(encoding='utf-8').splitlines() if path.exists() else []
        left = dict(updates)
        for i, line in enumerate(lines):
            key, sep, value = line.partition('=')
            key = key.strip()
            if sep and key in left:
                if value.strip() != left[key]:
                    self.log(f'  {key}: {value.strip()} -> {left[key]}')
                lines[i] = f'{key} = {left.pop(key)}'
        for key, value in left.items():
            self.log(f'  {key}: (unset) -> {value}')
            lines.append(f'{key} = {value}')
        if not self.dry_run:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('\n'.join(lines) + '\n', encoding='utf-8')

    def launcher_settings(self):
        self.log('launcher.toml')
        source = self.kit / 'config/launcher.toml'
        if not source.exists():
            self.log('  none in the kit: skipped')
            return
        updates = {k: v for k, v in self.read_keys(source).items() if k not in LAUNCHER_SKIP}
        race = self.kit / 'music/fh2/race'
        if race.is_dir():
            updates['race_music_folder'] = toml_string(self.data / 'music/fh2/race')
        target = self.data / 'config/launcher.toml'
        self.back_up(target)
        self.merge_keys(target, updates)

    def graphics_settings(self):
        self.log('graphics.toml (tonemap EXPOSURE and CONTRAST only)')
        values = self.read_keys(self.kit / 'config/graphics.toml')
        updates = {k: values[k] for k in GRAPHICS_KEYS if k in values}
        if not updates:
            self.log('  no tonemap values in the kit: skipped')
            return
        target = self.data / 'config/graphics.toml'
        self.back_up(target)
        self.merge_keys(target, updates)

    def head_motion(self):
        self.log('head_motion.ini')
        source = self.kit / 'config/head_motion.ini'
        if not source.exists():
            self.log('  none in the kit: skipped')
            return
        target = self.data / 'config/head_motion.ini'
        self.back_up(target)
        self.copy_file(source, target)

    def music(self):
        self.log('music (FH2 radio)')
        source = self.kit / 'music'
        if not source.is_dir():
            self.log('  none in the kit: skipped')
            return
        copied = same = 0
        for path in sorted(source.rglob('*')):
            if not path.is_file():
                continue
            target = self.data / 'music' / path.relative_to(source)
            if target.exists() and target.stat().st_size == path.stat().st_size:
                same += 1
                continue
            copied += 1
            if not self.dry_run:
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(path, target)
        self.log(f'  {copied} files copied, {same} already there')

    def camera(self):
        self.log('CameraPhysics.xml (head motion preset)')
        source = self.kit / 'game/Media/Camera/CameraPhysics.xml'
        if not source.exists():
            self.log('  none in the kit: skipped')
            return
        camera = self.data / 'game/Media/Camera'
        target = camera / 'CameraPhysics.xml'
        original = camera / 'CameraPhysics.xml.head-motion-original'
        if not target.exists():
            self.fail(f'{target} is missing: build the game in the launcher first, then run this again')
            return
        current = sha256(target)
        wanted = sha256(source)
        self.log(f'  this install {current[:16]}, kit {wanted[:16]}, game original {CAMERA_ORIGINAL_SHA256[:16]}')
        if current == wanted:
            self.log('  already the tuned file')
            return
        if current != CAMERA_ORIGINAL_SHA256:
            self.fail(f'{target} is neither the game\'s own file nor the kit\'s: left alone '
                      '(another camera mod? restore the original, then run this again)')
            return
        if not original.exists():
            self.log(f'  keep the game\'s own file as {original.name}')
            if not self.dry_run:
                shutil.copy2(target, original)
        self.copy_file(source, target)

    def profiles(self):
        self.log('profiles (saves)')
        source = self.kit / 'profiles'
        if not source.is_dir():
            self.log('  none in the kit: skipped')
            return
        for profile in sorted(p for p in source.iterdir() if p.is_dir()):
            target = self.data / 'profiles' / profile.name
            files = sum(1 for p in profile.rglob('*') if p.is_file())
            self.log(f'  {profile.name}: {files} files')
            # Copied over this install's folder, not in place of it: what only this install has,
            # such as its link to the Disc 2 install, stays.
            if target.exists():
                self.back_up(target)
            if not self.dry_run:
                shutil.copytree(profile, target, symlinks=True, dirs_exist_ok=True)

    def run(self):
        steps = (self.launcher_settings, self.graphics_settings, self.head_motion, self.music,
                 self.camera, self.profiles)
        for step in steps:
            try:
                step()
            except Exception as error:  # one step failing still lets the others run
                self.fail(f'{step.__name__}: {type(error).__name__}: {error}')


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def toml_string(path):
    return '"' + str(path).replace('\\', '\\\\').replace('"', '\\"') + '"'


def default_data():
    if os.environ.get('FLATPAK_ID'):
        return Path(os.environ.get('XDG_DATA_HOME', Path.home() / '.local/share')) / 'data'
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('kit', type=Path, help="the kit's mods-data folder")
    parser.add_argument('--data', type=Path, default=default_data(),
                        help='the launcher data folder (default: the Flatpak\'s)')
    parser.add_argument('--dry-run', action='store_true', help='log what would change, change nothing')
    args = parser.parse_args()
    if args.data is None:
        parser.error('--data is needed outside the Flatpak')
    kit, data = args.kit.resolve(), args.data.resolve()
    if not kit.is_dir():
        parser.error(f'{kit} is not a folder')

    importer = Importer(kit, data, args.dry_run)
    if not args.dry_run:
        (data / 'logs').mkdir(parents=True, exist_ok=True)
        importer.log_file = open(data / 'logs/import-mods.log', 'a', encoding='utf-8')
    importer.log(f'=== import-mods {"(dry run) " if args.dry_run else ""}kit {kit} -> data {data}')
    source_info = kit / 'SOURCE.txt'
    if source_info.exists():
        importer.log('kit made from: ' + source_info.read_text(encoding='utf-8').strip().replace('\n', '; '))
    if not (data / 'setup-state.json').exists():
        importer.fail(f'{data} has no setup-state.json: start the launcher and build the game first')
        return 1
    importer.run()
    if importer.failures:
        importer.log(f'FAIL: {importer.failures} step(s) failed (see above); the rest was imported')
        return 1
    importer.log('PASS: everything imported' + (' (dry run: nothing changed)' if args.dry_run else ''))
    if not args.dry_run:
        importer.log(f'replaced files are in {importer.backups}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
