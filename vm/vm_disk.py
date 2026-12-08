#!/usr/bin/env python3
"""Backs up a VM's folder before a test run, and puts it back after, for a VM
that other work shares (vm/run-vm.sh with VM_BACKUP=1).

    python3 -I vm/vm_disk.py backup     copy VM_DIR to BACKUP, with a manifest
    python3 -I vm/vm_disk.py verify     check BACKUP against its manifest
    python3 -I vm/vm_disk.py restore    make VM_DIR the same as BACKUP again, and check it
    python3 -I vm/vm_disk.py status     say whether VM_DIR is the same as BACKUP

VM_DIR comes from the environment (default ~/qnx-vm). BACKUP is the folder
VM_DIR.mavlink-qnx-backup next to it, and the manifest (every file's path,
size, mode and sha256, every symbolic link's target) is
VM_DIR.mavlink-qnx-backup.manifest, with a copy in vm/vm-backup-manifest.txt.
Nothing is done while a QEMU runs from VM_DIR, and an existing backup is
never overwritten.
"""
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys

SPARE = pathlib.Path(os.environ.get("VM_DIR", str(pathlib.Path.home() / "qnx-vm"))).resolve()
BACKUP = SPARE.with_name(SPARE.name + ".mavlink-qnx-backup")
MANIFEST = SPARE.with_name(SPARE.name + ".mavlink-qnx-backup.manifest")
COPY = pathlib.Path(__file__).resolve().parent / "vm-backup-manifest.txt"


def qemu_of_spare():
    out = []
    for p in pathlib.Path("/proc").iterdir():
        if not p.name.isdigit():
            continue
        try:
            if "qemu-system" in (p / "cmdline").read_bytes().decode(errors="replace") and \
                    os.readlink(p / "cwd") == str(SPARE):
                out.append(int(p.name))
        except OSError:
            pass
    return out


def manifest(root):
    lines = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        for name in sorted(dirnames + filenames):
            p = pathlib.Path(dirpath) / name
            rel = p.relative_to(root)
            st = p.lstat()
            if p.is_symlink():
                lines.append(f"link {oct(st.st_mode & 0o7777)} {rel} -> {os.readlink(p)}")
            elif p.is_dir():
                lines.append(f"dir  {oct(st.st_mode & 0o7777)} {rel}")
            else:
                h = hashlib.sha256()
                with open(p, "rb") as f:
                    for chunk in iter(lambda: f.read(1 << 20), b""):
                        h.update(chunk)
                lines.append(f"file {oct(st.st_mode & 0o7777)} {rel} {st.st_size} {h.hexdigest()}")
    return "\n".join(lines) + "\n"


def no_vm():
    if qemu_of_spare():
        sys.exit(f"a VM runs from {SPARE} (QEMU pids {qemu_of_spare()}): stop it first; nothing done")


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what == "backup":
        no_vm()
        if BACKUP.exists() or MANIFEST.exists():
            sys.exit(f"{BACKUP} or its manifest exists already: never overwritten; nothing done")
        m = manifest(SPARE)
        subprocess.run(["cp", "-a", "--sparse=always", str(SPARE), str(BACKUP)], check=True)
        if manifest(BACKUP) != m:
            sys.exit(f"{BACKUP} is not the same as {SPARE} after the copy")
        MANIFEST.write_text(m)
        COPY.write_text(m)
        print(f"backed up {SPARE} to {BACKUP}: {m.count(chr(10))} entries, the same; manifest {MANIFEST}")
    elif what == "verify":
        if not BACKUP.is_dir() or not MANIFEST.is_file():
            sys.exit(f"no backup: {BACKUP} or {MANIFEST} is missing")
        if manifest(BACKUP) != MANIFEST.read_text():
            sys.exit(f"{BACKUP} does not match its manifest")
        print(f"{BACKUP} matches its manifest ({MANIFEST.read_text().count(chr(10))} entries)")
    elif what == "restore":
        no_vm()
        if not BACKUP.is_dir() or manifest(BACKUP) != MANIFEST.read_text():
            sys.exit(f"{BACKUP} is missing or does not match its manifest; nothing done")
        for p in SPARE.iterdir():
            if p.is_dir() and not p.is_symlink():
                shutil.rmtree(p)
            else:
                p.unlink()
        subprocess.run(["cp", "-a", "--sparse=always", str(BACKUP) + "/.", str(SPARE)], check=True)
        if manifest(SPARE) != MANIFEST.read_text():
            sys.exit(f"{SPARE} is NOT the same as the backup after the restore")
        print(f"restored {SPARE} from {BACKUP}: the same as the manifest")
    elif what == "status":
        same = SPARE.is_dir() and MANIFEST.is_file() and manifest(SPARE) == MANIFEST.read_text()
        print(f"{SPARE} is {'the same as' if same else 'NOT the same as'} the backup's manifest")
        sys.exit(0 if same else 1)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
