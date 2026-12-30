"""Send Wi-Fi, worker address, device key and time to a running Farfara over USB (macOS and Linux)."""
import datetime
import getpass
import json
import os
import re
import select
import sys
import termios
import time
import tty
from pathlib import Path


def reply(fd, expected, seconds=6):
    end, buffer = time.monotonic() + seconds, b''
    while (left := end - time.monotonic()) > 0:
        if not select.select([fd], [], [], left)[0]:
            break
        buffer = (buffer + os.read(fd, 1024))[-2048:]
        if expected in buffer:
            return
        if b'ERROR\n' in buffer:
            raise ValueError('The device refused these settings.')
    raise ValueError('No answer. Start the device normally and close other serial monitors.')


def send(fd, data):
    while data:
        if not select.select([], [fd], [], 3)[1]:
            raise ValueError('USB connection lost.')
        data = data[os.write(fd, data):]


def network(label, optional=False):
    name = input(label)
    if optional and not name:
        return '', ''
    password = getpass.getpass('Password (hidden): ')
    if not 1 <= len(name.encode()) <= 32 or not 8 <= len(password.encode()) <= 63:
        raise ValueError('Network name or WPA2 password has an invalid length.')
    return name, password


def configure(fd, settings):
    previous = termios.tcgetattr(fd)
    try:
        tty.setraw(fd)
        termios.tcflush(fd, termios.TCIFLUSH)
        send(fd, b'\nFAR1?\n')
        reply(fd, b'FAR1 READY\n')
        send(fd, b'FAR1 ' + json.dumps(settings, ensure_ascii=False).encode() + b'\n')
        reply(fd, b'FAR1 OK\n')
        send(fd, f'FAR1 TIME {datetime.datetime.now():%Y-%m-%d %H:%M}\n'.encode())
        reply(fd, b'FAR1 CLOCK OK\n')
    finally:
        termios.tcsetattr(fd, termios.TCSANOW, previous)


def main():
    ports = [*Path('/dev').glob('cu.usbmodem*'), *Path('/dev').glob('ttyACM*')]
    if len(ports) != 1:
        raise ValueError('Connect exactly one device and start it normally.')
    host = re.sub(r'^https://|/.*$', '', input('Worker address (farfara.….workers.dev): ').strip())
    if not re.fullmatch(r'[a-z0-9-]+(\.[a-z0-9-]+)+', host) or len(host) >= 200:
        raise ValueError('This is not a worker address.')
    token = getpass.getpass('DEVICE_TOKEN (hidden): ').strip()
    if not re.fullmatch('[0-9a-f]{64}', token):
        raise ValueError('DEVICE_TOKEN must be 64 characters from 0-9 and a-f.')
    ssid, password = network('Wi-Fi name (2.4 GHz): ')
    ssid2, password2 = network('Second Wi-Fi (optional): ', True)
    settings = {'host': host, 'token': token, 'ssid': ssid, 'pass': password, 'ssid2': ssid2, 'pass2': password2}
    fd = os.open(ports[0], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        configure(fd, settings)
    finally:
        os.close(fd)
    print('Saved on the device. Nothing was stored on this computer.')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, EOFError, KeyboardInterrupt) as error:
        sys.exit(f'Setup stopped. {error}')
