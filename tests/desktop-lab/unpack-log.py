#!/usr/bin/env python3
"""Writes the pictures and logs that lab.ps1 -ToLog put into a job's log: unpack-log.py job.log out-dir"""
import base64, pathlib, sys

log, out = sys.argv[1], pathlib.Path(sys.argv[2])
name, parts = None, []
for line in open(log, encoding="utf-8", errors="replace"):
    at = line.find("@@")
    if at < 0:
        continue
    body = line[at + 2:].strip()
    if body.startswith("FILE "):
        name, parts = body[5:].replace("\\", "/"), []
    elif body == "END" and name:
        target = (out / name).resolve()
        if out.resolve() in target.parents:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(base64.b64decode("".join(parts)))
        name = None
    elif name:
        parts.append(body)
