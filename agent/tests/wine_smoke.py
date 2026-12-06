"""Run the Windows executable under Wine against an isolated virtual COM99."""
import json
import os
import pty
import select
import subprocess as sp
import sys
import time
import tty
from pathlib import Path


def main():
    binary = Path(sys.argv[1]).resolve(strict=True)
    prefix = Path(os.environ['WINEPREFIX']).resolve(strict=True)
    assert prefix != (Path.home() / '.wine').resolve(), 'use an isolated test prefix'
    env = {**os.environ, 'WINEPREFIX': str(prefix), 'WINEDEBUG': '-all'}
    device = prefix / 'dosdevices/com99'
    assert not os.path.lexists(device)
    master, slave = pty.openpty()
    tty.setraw(slave)
    device.symlink_to(os.ttyname(slave))
    try:
        with sp.Popen(['wine', binary, 'COM99', '--no-media', '--no-gpu'], env=env,
                      stdout=sp.DEVNULL, stderr=sp.PIPE) as agent:
            def read_until(token, seconds):
                data = b''
                until = time.monotonic() + seconds
                while token not in data and time.monotonic() < until and agent.poll() is None:
                    if select.select([master], [], [], 0.25)[0]:
                        data += os.read(master, 8192)
                assert token in data, f'COM99: no {token!r} in {data!r}'
                return data

            try:
                first = json.loads(read_until(b'\n', 30).splitlines()[0])
                assert 'cpu' in first and 'ram' in first and first['disk'] is not None
                assert first.get('os') == 'windows', first
                command = sp.run(['wine', binary, 'ctl', 'brightness', '71'], env=env,
                                 capture_output=True, text=True, timeout=12)
                assert command.returncode == 0, command.stderr
                read_until(b'"brightness":71', 7)
                print('PASS: Windows executable in Wine, COM99 telemetry and named-pipe command')
            finally:
                agent.terminate()
                sp.run(['wineserver', '-k'], env=env, timeout=8)
                _, output = agent.communicate(timeout=6)
                print(output.decode(errors='replace')[-2400:])
    finally:
        device.unlink()
        os.close(master)
        os.close(slave)


if __name__ == '__main__':
    main()
