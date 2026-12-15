#!/usr/bin/env python3
"""Safely deploy and SHA-256 verify Artemis-444.nro on a Nintendo Switch over FTP. Python 3.9+."""
import argparse
from datetime import datetime, timezone
from ftplib import FTP
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from secrets import token_hex
import re


def ftp_get(ftp: FTP, path: str) -> bytes:
    buf = BytesIO()
    ftp.retrbinary("RETR " + path, buf.write, 262144)
    return buf.getvalue()


def validate_nro(data: bytes) -> str:
    if len(data) < 64 or data[16:20] != b"NRO0":
        raise ValueError("Input file is not a valid Switch NRO binary")
    offset = int.from_bytes(data[24:28], "little")
    if data[offset : offset + 4] != b"ASET":
        raise ValueError("NRO is missing embedded ASET/RomFS assets")
    return sha256(data).hexdigest()


def deploy(ftp: FTP, app_name: str, data: bytes) -> None:
    digest = validate_nro(data)
    existing = []
    ftp.retrlines("NLST", existing.append)

    if app_name in existing:
        live = ftp_get(ftp, app_name)
        previous = validate_nro(live)
        print("Installed SHA-256:", previous, flush=True)
        if digest == previous:
            print("Already installed and verified.")
            return

    tag = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + "-" + token_hex(3)
    tmp = f"upload-{tag}.tmp"
    backup = f"{app_name}.{tag}.bak"

    ftp.storbinary("STOR " + tmp, BytesIO(data), 262144)
    if ftp_get(ftp, tmp) != data:
        raise IOError("Staged upload differs from local file. Original left untouched.")

    if app_name in existing:
        ftp.rename(app_name, backup)
        print("Created rollback backup:", backup, flush=True)
    try:
        ftp.rename(tmp, app_name)
    except Exception:
        if app_name in existing:
            ftp.rename(backup, app_name)
        raise

    if ftp_get(ftp, app_name) != data:
        ftp.rename(app_name, tmp)
        if app_name in existing:
            ftp.rename(backup, app_name)
        raise IOError("Final verification failed. Original restored.")

    print("Verified", app_name, digest, flush=True)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--host", required=True, help="Nintendo Switch LAN IP address")
    ap.add_argument("--port", type=int, default=5000, help="FTP port (default: 5000)")
    ap.add_argument("--dir", default="/switch/Artemis-444", help="Target SD directory")
    ap.add_argument("--app", default="Artemis-444.nro", help="Target NRO filename")
    group = ap.add_mutually_exclusive_group(required=True)
    group.add_argument("--install", type=Path, help="Local NRO file to install")
    group.add_argument("--rollback", help="Exact .bak filename from --list to restore")
    group.add_argument("--list", action="store_true", help="List NRO and backup files")
    args = ap.parse_args()

    with FTP(timeout=30) as ftp:
        ftp.connect(args.host, args.port)
        ftp.login()
        ftp.cwd(args.dir)
        if args.list:
            ftp.retrlines("LIST", lambda row: print(row) if args.app in row or "upload-" in row else None)
            return
        if args.rollback:
            if not re.fullmatch(re.escape(args.app) + r"\.[0-9]{8}T[0-9]{6}Z-[a-f0-9]{6}\.bak", args.rollback):
                ap.error("Use an exact .bak filename from --list")
            data = ftp_get(ftp, args.rollback)
        else:
            data = args.install.read_bytes()
        deploy(ftp, args.app, data)


if __name__ == "__main__":
    main()
