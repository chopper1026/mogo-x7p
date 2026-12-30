"""Bounded diagnostic staging for one registered reader. No network read-back API."""
import os
from pathlib import Path
import re
import secrets
import time

LIMIT = 8 * 1024 * 1024
BLOCK = 65536
ALPHABET = '23456789ABCDEFGHJKLMNPQRSTUVWXYZ'
HEADER = re.compile(rb'# syslog fmt=1 tz=UTC\+8 session=\d{1,10} product=mogo-x7p fw=[a-zA-Z0-9.+-]{1,64}')
EVENT = re.compile(
    rb'(?:----|\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) \+\d{1,12}ms '
    rb'(?:boot=\d+ crashes=\d+ reset=\d+|page=-?\d+ from=-?\d+|display_failed full=-?\d+ page=-?\d+|'
    rb'(?:font_failed|preparing_sleep|shutdown|card_ready) page=-?\d+|resume user=-?\d+|'
    rb'wireless page=\d{1,10} phase=\d{1,10} rc=-?\d{1,10}|'
    rb'sleep elapsed_s=\d{1,10} deep_returns=\d{1,10} timer_wakes=\d{1,10}|'
    rb'sleep before_mv=-?\d{1,10} wake_mv=-?\d{1,10}|'
    rb'awake battery=-?\d+ charging=-?\d+ page=-?\d+)')


def valid(data):
    header = event = False
    if not data.endswith(b'\n'):
        return False
    offset = 0
    while offset < len(data):
        stop = data.find(b'\n', offset, offset+224)
        if stop < 0:
            return False
        line = data[offset:stop]
        offset = stop+1
        if not line:
            continue
        if HEADER.fullmatch(line):
            header = True
        elif header and EVENT.fullmatch(line):
            event = True
        else:
            return False
    return header and event


class LogInbox:
    def __init__(self, root):
        self.root = Path(root)/'logs'
        self.job = None

    def expire(self):
        if self.job and self.job['until'] <= time.monotonic():
            self.job = None

    def post(self, path, body, obj):
        self.expire()
        if path == 'start':
            size = obj.get('size')
            if type(size) is not int or not 0 < size <= LIMIT:
                return 413, {}
            self.root.mkdir(mode=0o700, exist_ok=True)
            if len(list(self.root.glob('*.log'))) >= 8:
                return 429, {}
            ticket = secrets.token_hex(12)
            self.job = dict(ticket=ticket, size=size, data=bytearray(), until=time.monotonic()+120)
            return 200, dict(ticket=ticket)
        ticket, sep, part = path.partition('/')
        if not sep or not self.job or ticket != self.job['ticket']:
            return 409, {}
        job = self.job
        data = job['data']
        if part == 'cancel':
            self.job = None
            return 200, {}
        if part != 'finish':
            if part != str(len(data)) or not 0 < len(body) <= BLOCK or len(data)+len(body) > job['size']:
                return 409, {}
            data.extend(body)
            job['until'] = time.monotonic()+120
            return 200, dict(received=len(data))
        self.job = None
        if len(data) != job['size'] or not valid(data):
            return 400, {}
        code = '-'.join(''.join(secrets.choice(ALPHABET) for _ in range(4)) for _ in range(2))
        destination = self.root/(code+'.log')
        tmp = self.root/(code+'.partial')
        try:
            with tmp.open('xb') as stream:
                os.fchmod(stream.fileno(), 0o600)
                stream.write(data)
                stream.flush()
                os.fsync(stream.fileno())
            os.link(tmp, destination)
        except OSError:
            return 507, {}
        finally:
            tmp.unlink(missing_ok=True)
        return 200, dict(code=code, createdEpoch=int(time.time()), size=len(data))
