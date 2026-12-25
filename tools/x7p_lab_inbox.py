"""Local X7P delivery queue. Only locally staged immutable copies are addressable."""
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import secrets
from tempfile import TemporaryDirectory

LIMIT = {'.epub':100, '.txt':100, '.png':20, '.ttf':32}
MAX_FILES = 32
TOKEN = re.compile('[a-f0-9]{32}')


def validate(name, size):
    ext = Path(name).suffix.lower()
    if (len(name.encode()) > 120 or name.startswith(('.', ' ')) or
            re.search(r'[\x00-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069<>:"/\\|?*]',name) or
            re.fullmatch(r'con|prn|aux|nul|com[1-9]|lpt[1-9]',name.split('.')[0].rstrip(),re.I)
            or type(size) is not int or not 0 < size <= LIMIT.get(ext,0)*1024*1024):
        raise ValueError('Unsupported delivery name, format or size')


class Deliveries:
    def __init__(self, root):
        self.folder = Path(root)/'deliveries'

    def stage(self, source):
        if source.is_symlink() or not source.is_file():
            raise ValueError('Only regular files are accepted')
        size = source.stat().st_size
        validate(source.name, size)
        self.folder.mkdir(mode=0o700, exist_ok=True)
        token = secrets.token_hex(16)
        digest = sha256()
        with TemporaryDirectory(dir=self.folder, prefix='.part-') as tmp:
            path = Path(tmp)
            with source.open('rb') as src, (path/'data').open('xb') as dst:
                os.fchmod(dst.fileno(),0o600)
                while chunk := src.read(65536):
                    if dst.tell()+len(chunk)>size:
                        raise ValueError('Input changed')
                    digest.update(chunk)
                    dst.write(chunk)
                if dst.tell()!=size:
                    raise ValueError('Input changed')
                dst.flush()
                os.fsync(dst.fileno())
            item = dict(id=token,name=source.name,size=size,sha256=digest.hexdigest())
            with (path/'item').open('x') as out:
                os.fchmod(out.fileno(),0o600)
                json.dump(item,out)
                out.flush()
                os.fsync(out.fileno())
            path.rename(self.folder/token)
        return token

    def lookup(self, token):
        if not TOKEN.fullmatch(token):
            return None
        path = self.folder/token
        try:
            if path.is_symlink() or (path/'item').is_symlink() or (path/'data').is_symlink():
                return None
            item = json.loads((path/'item').read_bytes())
            validate(item['name'],item['size'])
            if (item['id']==token and re.fullmatch('[a-f0-9]{64}',item['sha256'])
                    and (path/'data').is_file() and (path/'data').stat().st_size==item['size']):
                return item
        except (OSError, KeyError, ValueError, TypeError, AttributeError):
            pass
        return None

    def pending(self):
        rows=[]
        for path in sorted(self.folder.glob('*')):
            if (path/'received').exists():
                continue
            item=self.lookup(path.name)
            if item:
                rows.append(item)
                if len(rows)==MAX_FILES:
                    break
        return rows

    def open(self, token):
        if not self.lookup(token) or (self.folder/token/'received').exists():
            return None
        return (self.folder/token/'data').open('rb')

    def acknowledge(self, token, obj):
        item = self.lookup(token)
        if not item or obj!={'sha256':item['sha256']}:
            return False
        # Retain the staged copy. A lost response can be retried.
        (self.folder/token/'received').touch(mode=0o600, exist_ok=True)
        return True
