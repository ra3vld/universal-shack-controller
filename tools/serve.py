#!/usr/bin/env python3
"""Serve the same application core and LVGL framebuffer on localhost."""
import argparse
import http.server
import json
from pathlib import Path
import subprocess
import threading
import urllib.parse
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--port',type=int,default=8080);p.add_argument('--state',default='build-host/state');p.add_argument('--onboarding',action='store_true');a=p.parse_args()
core=subprocess.Popen([str(ROOT/'build-host/desktop/usc-desktop'),a.state]+(['--onboarding'] if a.onboarding else []),cwd=ROOT,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,bufsize=1)
lock=threading.Lock()
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self): self.handle_request('GET')
    def do_POST(self): self.handle_request('POST')
    def handle_request(self,method):
        path=urllib.parse.urlsplit(self.path).path
        if method=='POST' and self.headers.get('X-USC-Request')!='1':
            self.send_error(403,'X-USC-Request required');return
        if path.startswith('/api/'):
            size=int(self.headers.get('Content-Length','0'))
            if size>131072:self.send_error(413);return
            if core.poll() is not None:self.send_error(503,'Runtime stopped');return
            with lock:
                core.stdin.write(json.dumps({'method':method,'path':self.path if path=='/api/v1/frame' else path,'body':self.rfile.read(size).decode()})+'\n');core.stdin.flush()
                line=core.stdout.readline()
            if not line:self.send_error(503,'Runtime stopped');return
            r=json.loads(line);data=bytes.fromhex(r['hex']) if 'hex' in r else r['body'].encode();kind='application/octet-stream' if 'hex' in r else 'application/json'
            status=r['status']
        elif path in ('/','/app.js','/style.css') and method=='GET':
            name={'/':'index.html','/app.js':'app.js','/style.css':'style.css'}[path];data=(ROOT/'web'/name).read_bytes();kind={'/':'text/html; charset=utf-8','/app.js':'text/javascript','/style.css':'text/css'}[path];status=200
        else:self.send_error(404);return
        self.send_response(status);self.send_header('Content-Type',kind);self.send_header('Content-Length',str(len(data)));self.send_header('Cache-Control','no-store');self.send_header('X-Content-Type-Options','nosniff');self.end_headers();self.wfile.write(data)
    def log_message(self,*args):pass
try:
    print(f'http://127.0.0.1:{a.port}',flush=True)
    http.server.ThreadingHTTPServer(('127.0.0.1',a.port),Handler).serve_forever()
finally:
    core.stdin.close();core.wait(timeout=5)
