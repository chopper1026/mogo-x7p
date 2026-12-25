"""Run the C receiver against a fresh loopback X7P lab using a TLS transport adapter."""
from hashlib import sha256
import hmac
from http.client import HTTPSConnection
import socket
import ssl
import subprocess
import sys
from threading import Thread
import time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tools'))
from x7p_lab import IDENTITY, Lab, setup


def run(executable, work):
    root=work/'test-lab'
    host='127.0.0.1'
    with socket.socket() as sock:
        sock.bind((host,0))
        port=sock.getsockname()[1]
    setup(root,host,port,local_test=True)
    with Lab(root,None,local_test=True) as server:
        cfg=server.cfg
        chip='bc'*16
        code,reply=server.enroll(dict(IDENTITY,fw_code=10107,chip_id=chip,build_attest=cfg['join']))
        assert code==200
        ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        ctx.maximum_version=ssl.TLSVersion.TLSv1_2
        ctx.load_verify_locations(cadata=bytes.fromhex(cfg['ca']))
        source=work/'山间 春日.txt'
        data=('第一章 流水\n青山 白云\n'*11317).encode()
        source.write_bytes(data)
        token=server.inbox.stage(source)
        thread=Thread(target=server.serve_forever,daemon=True)
        thread.start()
        proc=subprocess.Popen([executable,'--loopback'],cwd=work,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
        try:
            for suffix in ('list','data/'+token,'ack/'+token):
                method,path,size=proc.stdout.readline().decode('ascii').split()
                assert path=='/api/v1/inbox/'+suffix and int(size)<=1024
                body=proc.stdout.read(int(size))
                ts=str(int(time.time()))
                message='\n'.join([method,path,ts,sha256(body).hexdigest()])
                mac=hmac.digest(reply['device_secret'].encode(),message.encode(),'sha256').hex()
                headers={'X-EPD-Chip-ID':chip,'X-EPD-Timestamp':ts,'X-EPD-Signature':mac}
                conn=HTTPSConnection(host,port,context=ctx,timeout=5)
                try:
                    conn.request(method,path,body,headers)
                    resp=conn.getresponse()
                    assert resp.status==200
                    proc.stdin.write((resp.getheader('Content-Length')+'\n').encode())
                    while chunk:=resp.read(7013):
                        proc.stdin.write(chunk)
                    proc.stdin.flush()
                finally:
                    conn.close()
            assert proc.wait(timeout=10)==0
            assert (work/'inbox-card/books'/source.name).read_bytes()==data
            assert not server.inbox.pending()
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            server.shutdown()
            thread.join()
    print('PASS C inbox receiver to isolated TLS lab, TF content and acknowledgement',len(data))
