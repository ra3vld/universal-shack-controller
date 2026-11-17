#!/usr/bin/env python3
"""Serve the same application core and LVGL framebuffer on localhost."""
import argparse
import http.server
import json
from pathlib import Path
import subprocess
import threading
import time
import struct
import urllib.parse
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--port',type=int,default=8080);p.add_argument('--state',default='build-host/state');p.add_argument('--onboarding',action='store_true');a=p.parse_args()
core=subprocess.Popen([str(ROOT/'build-host/desktop/usc-desktop'),a.state]+(['--onboarding'] if a.onboarding else []),cwd=ROOT,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,bufsize=1)
lock=threading.Lock()
def core_request(method,path,body=''):
    with lock:
        core.stdin.write(json.dumps({'method':method,'path':path,'body':body})+'\n');core.stdin.flush()
        line=core.stdout.readline()
    return json.loads(line) if line else None
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self): self.handle_request('GET')
    def do_POST(self): self.handle_request('POST')
    def handle_request(self,method):
        path=urllib.parse.urlsplit(self.path).path
        if path=='/api/v1/frame/stream' and method=='GET':
            self.send_response(200);self.send_header('Content-Type','application/octet-stream');self.send_header('Cache-Control','no-store');self.end_headers()
            self.connection.settimeout(5);base=0
            try:
                while core.poll() is None:
                    started=time.monotonic();r=core_request('GET','/api/v1/frame?base='+str(base))
                    if not r:break
                    if r['status']==200 and 'hex' in r:
                        data=bytes.fromhex(r['hex'])
                        self.wfile.write(struct.pack('<I',len(data))+data);self.wfile.flush()
                        if data[16]==1:base=struct.unpack_from('<I',data,8)[0]
                    time.sleep(max(0,.033-(time.monotonic()-started)))
            except (OSError,ValueError):pass
            return
        if method=='POST' and self.headers.get('X-USC-Request')!='1':
            self.send_error(403,'X-USC-Request required');return
        if path.startswith('/api/'):
            size=int(self.headers.get('Content-Length','0'))
            if size>131072:self.send_error(413);return
            if core.poll() is not None:self.send_error(503,'Runtime stopped');return
            r=core_request(method,self.path if path=='/api/v1/frame' else path,self.rfile.read(size).decode())
            if not r:self.send_error(503,'Runtime stopped');return
            data=bytes.fromhex(r['hex']) if 'hex' in r else r['body'].encode();kind='application/octet-stream' if 'hex' in r else 'application/json'
            status=r['status']
        elif path in ('/','/app.js','/style.css','/controls.js','/peripherals.js') and method=='GET':
            name={'/':'index.html','/app.js':'app.js','/style.css':'style.css','/controls.js':'controls.js','/peripherals.js':'peripherals.js'}[path];data=(ROOT/'web'/name).read_bytes();kind={'/':'text/html; charset=utf-8','/app.js':'text/javascript','/style.css':'text/css','/controls.js':'text/javascript','/peripherals.js':'text/javascript'}[path];status=200
        else:self.send_error(404);return
        self.send_response(status);self.send_header('Content-Type',kind);self.send_header('Content-Length',str(len(data)));self.send_header('Cache-Control','no-store');self.send_header('X-Content-Type-Options','nosniff');self.end_headers();self.wfile.write(data)
    def log_message(self,*args):pass
try:
    print(f'http://127.0.0.1:{a.port}',flush=True)
    http.server.ThreadingHTTPServer(('127.0.0.1',a.port),Handler).serve_forever()
finally:
    core.stdin.close();core.wait(timeout=5)
