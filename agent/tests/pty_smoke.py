"""Linux integration check; never opens the physical controller. stdlib only."""
import json
import os
import pty
import select
import socket
import subprocess
import sys
import tempfile
import time
import tty
from pathlib import Path


TITLE = 'Кино — 音楽 한글'


def check_control_paths(binary, port, runtime, env):
    directory = runtime / '.sysboy-agent'
    directory.mkdir(mode=0o700)
    lock = directory / 'agent.lock'
    addr = directory / 'control.sock'
    target = runtime / 'unrelated'
    target.write_text('leave me alone', encoding='utf-8')

    def reject_start(reason, test_env=env):
        result = subprocess.run([binary, port, '--no-gpu', '--no-media'],
                                cwd=runtime, env=test_env, capture_output=True, timeout=3)
        assert result.returncode and reason in result.stderr, result.stderr

    reject_start(b'must be an absolute path', {**env, 'XDG_RUNTIME_DIR': '.'})
    lock.symlink_to(target)
    reject_start(b'lock path is not a regular file')
    assert lock.is_symlink() and target.read_text(encoding='utf-8') == 'leave me alone'
    lock.unlink()
    addr.write_text('not a socket', encoding='utf-8')
    reject_start(b'control path is not a socket')
    assert addr.read_text(encoding='utf-8') == 'not a socket'
    addr.unlink()
    addr.symlink_to(target)
    reject_start(b'control path is not a socket')
    assert addr.is_symlink()
    addr.unlink()
    with socket.socket(socket.AF_UNIX) as other:
        other.bind(str(addr))
        other.listen()
        before = addr.stat().st_ino
        reject_start(b'control socket is active')
        assert addr.stat().st_ino == before, 'active control endpoint was replaced'
    # Leave behind a stale socket for the real agent startup to reclaim.


def main():
    binary = Path(sys.argv[1] if len(sys.argv) > 1 else 'target/release/sysboy-agent').resolve()
    with tempfile.TemporaryDirectory(prefix='sysboy-rust-') as tmp:
        runtime = Path(tmp)
        playerctl = runtime / 'playerctl'
        playerctl.write_text(f"#!/bin/sh\nif [ \"$1\" = status ]; then "+
                             f"if [ -f '{runtime / 'paused'}' ]; then echo Paused; else echo Playing; fi; exit; fi\nprintf '%s\\n' '{TITLE}'\n", encoding='utf-8')
        playerctl.chmod(0o700)
        # A launcher can exit successfully while a descendant still holds its stdout.
        # Hold the first result until UART traffic has been observed, then let it complete.
        nvidia = runtime / 'nvidia-smi'
        nvidia.write_text(f'''#!{sys.executable}
import os, time
from pathlib import Path
root = Path(__file__).parent
try:
    (root / 'gpu-started').touch(exist_ok=False)
except FileExistsError:
    raise SystemExit(1)
if os.fork() == 0:
    deadline = time.monotonic() + 10
    while not (root / 'gpu-release').exists() and time.monotonic() < deadline:
        time.sleep(0.02)
    os.write(1, b'42, 67, 1024, 4096, 1400, 36.2, 20\\n')
    os._exit(0)
os._exit(0)
''', encoding='utf-8')
        nvidia.chmod(0o700)
        env = {**os.environ, 'XDG_RUNTIME_DIR': tmp, 'PATH': f"{tmp}:{os.environ['PATH']}"}
        env.pop('HYPRLAND_INSTANCE_SIGNATURE', None)
        master, slave = pty.openpty()
        tty.setraw(slave)
        port = os.ttyname(slave)
        check_control_paths(binary, port, runtime, env)
        addr = runtime / '.sysboy-agent/control.sock'
        with subprocess.Popen([binary, port], env=env,
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE) as agent:
            try:
                deadline = time.monotonic() + 5
                while time.monotonic() < deadline and agent.poll() is None:
                    with socket.socket(socket.AF_UNIX) as client:
                        if client.connect_ex(str(addr)) == 0:
                            break
                    time.sleep(0.025)
                else:
                    raise AssertionError('agent did not reclaim its control socket')
                duplicate = subprocess.run([binary, port, '--no-gpu', '--no-media'],
                                           env=env, capture_output=True, timeout=4)
                assert duplicate.returncode and b'cannot lock the local agent' in duplicate.stderr
                # The CLI parser permits surrounding whitespace, but IPC is line-oriented.
                for command in (('brightness', '\n 73'), ('event', 'coffee')):
                    subprocess.run([binary, 'ctl', *command], env=env, check=True, timeout=4)
                buffer = bytearray()
                frames = []
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline and agent.poll() is None:
                    if select.select([master], [], [], 0.25)[0]:
                        buffer.extend(os.read(master, 8192))
                        while b'\n' in buffer:
                            line, _, rest = buffer.partition(b'\n')
                            buffer = rest
                            assert len(line) <= 4095
                            frames.append(json.loads(line))
                            if len(frames) == 3:
                                assert (runtime / 'gpu-started').exists()
                                assert all(f['gpu'] is None for f in frames)
                                (runtime / 'gpu-release').touch()
                    if any(f['gpu'] == 42 for f in frames):
                        break
                assert len(frames) >= 3, 'GPU helper blocked UART frames'
                assert any(f['gpu'] == 42 for f in frames), frames
                assert [f.get('brightness') for f in frames].count(73) == 1, frames
                assert [f.get('event') for f in frames].count('coffee') == 1, frames
                assert any(f.get('track') == TITLE for f in frames), frames
                assert all(isinstance(f['cpu'], (int, float)) and 0 <= f['ram'] <= 100 for f in frames)
                assert all(f.get('os') == 'linux' for f in frames)
                (runtime / 'paused').touch()
                deadline = time.monotonic() + 6
                while time.monotonic() < deadline:
                    if select.select([master], [], [], 0.25)[0]:
                        buffer.extend(os.read(master, 8192))
                        while b'\n' in buffer:
                            line, _, rest = buffer.partition(b'\n')
                            buffer = rest
                            if json.loads(line).get('track') == '':
                                break
                        else:
                            continue
                        break
                else:
                    raise AssertionError('paused playback still sends a track')
                print(f'PASS: {len(frames)} PTY frames; GPU isolation/recovery, Unicode metadata, '
                      'both local commands delivered once, control path guards and stale-socket recovery')
            finally:
                (runtime / 'gpu-release').touch()
                agent.terminate()
                try:
                    _, log = agent.communicate(timeout=4)
                except subprocess.TimeoutExpired:
                    agent.kill()
                    _, log = agent.communicate(timeout=4)
                print(log.decode(errors='replace'), end='')
                os.close(master)
                os.close(slave)


if __name__ == '__main__':
    main()
