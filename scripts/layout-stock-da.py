"""Validate and install the TB375FC 256 GB GPT via an already connected stock download agent."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("client", type=Path, help="mtkclient v2.1.4 checkout with .venv and an active stock DA")
p.add_argument("agent", type=Path)
p.add_argument("original", type=Path, help="Original GPT pair previously verified in recovery")
p.add_argument("--session", type=Path, help="Directory holding the current DA connection state")
p.add_argument("--apply", action="store_true")
a = p.parse_args()
client = a.client.resolve()
session = a.session.resolve() if a.session else client
agent = a.agent.resolve()
original = a.original.resolve()
stock_sha = "0710fe6224926d46dc4653475b6f3f9562e3230250e34fb22a59e892d044311f"
if hashlib.sha256(agent.read_bytes()).hexdigest() != stock_sha:
    sys.exit("Unrecognized download agent")
state = json.loads((session / ".state").read_text())
if not (state.get("patched") is False and state.get("flashmode") == "XML"
        and state.get("hwcode") == 0x1203 and state.get("flashsize") == 62480384 * 4096):
    sys.exit("Expected an active unmodified stock DA for MT6897 with the 256 GB geometry")


def transfer(op, offset, path):
    command = [client / ".venv/bin/python", client / "mtk.py", op, str(offset), "32768", path,
               "--parttype", "user", "--loader", agent, "--stock"]
    subprocess.run(command, cwd=session, check=True, timeout=40)


def read(offset, path):
    path.unlink(missing_ok=True)
    transfer("ro", offset, path)
    data = path.read_bytes()
    if len(data) != 32768:
        sys.exit("Incomplete GPT readback")
    return data


with TemporaryDirectory() as tmp:
    work = Path(tmp)
    new = work / "new"
    subprocess.run([sys.executable, Path(__file__).with_name("layout.py"), original, "--emit", new], check=True)
    regions = [("secondary", 62480376 * 4096), ("primary", 0)]
    for name, offset in regions:
        filename = name + "-gpt.bin"
        data = read(offset, work / filename)
        if data not in ((original / filename).read_bytes(), (new / filename).read_bytes()):
            sys.exit("Unexpected live " + name + " GPT")
    if a.apply:
        for name, offset in regions:
            file = name + "-gpt.bin"
            desired = (new / file).read_bytes()
            if read(offset, work / file) != desired:
                transfer("wo", offset, new / file)
            if read(offset, work / file) != desired:
                sys.exit(name + " GPT write verification failed")
            print(name + " GPT installed and verified", flush=True)
    else:
        print("Preflight passed", flush=True)
