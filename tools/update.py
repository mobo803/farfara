"""Install build/farfara.bin over Wi-Fi. Open Einstellungen > Gerät und WLAN > WLAN-Update on the device first."""
import hashlib
import re
import socket
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
KEY = ROOT / '.farfara-local/ota-signing.pem'


def expect(reply, wanted):
    line = reply.readline(200)
    if line != wanted:
        raise ValueError('Device says: ' + (line.decode('utf-8', 'replace').strip() or 'nothing, connection closed'))


def upload(sock, data):
    digest = hashlib.sha256(data).digest()
    sock.settimeout(60)
    with sock.makefile('rb') as reply:
        challenge = reply.readline(90)
        if not re.fullmatch(rb'FARFARA-33970-OTA1 [0-9a-f]{32}\n', challenge):
            raise ValueError('No Farfara update window at this address.')
        statement = challenge + f'{len(data)} {digest.hex()}\n'.encode()
        signature = subprocess.check_output(['openssl', 'dgst', '-sha256', '-sign', str(KEY)], input=statement)
        sock.sendall(struct.pack('!I32sB', len(data), digest, len(signature)) + signature)
        expect(reply, b'READY\n')
        for start in range(0, len(data), 16384):
            sock.sendall(data[start:start+16384])
            print(f'\r{min(100, 100*(start+16384)//len(data))} %', end='', flush=True)
        print()
        sock.settimeout(120)
        expect(reply, b'INSTALLED\n')


def main():
    if len(sys.argv) != 2:
        raise ValueError('Usage: python3 tools/update.py <address shown on the device>')
    data = (ROOT/'build/farfara.bin').read_bytes()
    with socket.create_connection((sys.argv[1], 3232), timeout=15) as sock:
        upload(sock, data)
    print('Installed. The device restarts.')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, KeyboardInterrupt, subprocess.CalledProcessError) as error:
        sys.exit(f'Update stopped. {error}')
