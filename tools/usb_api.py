#!/usr/bin/env python3
"""USC USB API client. Requires pyserial; opening the port does not reset the board."""
import argparse,hashlib,json,sys,time,uuid
from pathlib import Path

PREFIX=b'@USC '
HEADER_LIMIT=132096
BINARY_LIMIT=16*1024*1024
class UsbError(RuntimeError):pass
class UsbClient:
    def __init__(self,port='/dev/ttyACM0',timeout=15,serial_port=None):
        self.timeout=timeout
        if serial_port is not None:self.serial=serial_port;return
        try:import serial
        except ImportError:raise UsbError('Install pyserial: python3 -m pip install pyserial') from None
        self.serial=serial.Serial(port=None,baudrate=115200,timeout=.2,write_timeout=5,exclusive=True)
        self.serial.dtr=True;self.serial.rts=False;self.serial.port=port;self.serial.open()
        # DTR advertises a ready CDC host; RTS stays inactive, with no reset pulse.
        # Drain only pre-session output before issuing this client's first request.
        deadline=time.monotonic()+2;quiet=time.monotonic()
        while time.monotonic()<deadline:
            n=self.serial.in_waiting
            if n:self.serial.read(n);quiet=time.monotonic()
            elif time.monotonic()-quiet>.2:break
            time.sleep(.01)
        # Establish a read-only session before exposing writes to the caller.
        # A previous upload may still be waiting for its inactivity timeout.
        for attempt in range(2):
            try:
                response,_=self.request('GET','/api/v1/state')
                if response['status']==200:break
            except (UsbError,OSError):
                if attempt: self.serial.close();raise
            if attempt:
                self.serial.close();raise UsbError('USB session handshake failed')
            time.sleep(2.2)
            self.serial.write(b'\n');self.serial.flush()
            until=time.monotonic()+.25
            while time.monotonic()<until:
                n=self.serial.in_waiting
                if n:self.serial.read(n)
                time.sleep(.01)
    def close(self):self.serial.close()
    def __enter__(self):return self
    def __exit__(self,*args):self.close()
    def _read(self,count,deadline):
        out=bytearray()
        while len(out)<count:
            if time.monotonic()>deadline:raise UsbError('USB response timeout; reconnect before retrying a write')
            chunk=self.serial.read(min(count-len(out),65536))
            if chunk:out.extend(chunk)
        return bytes(out)
    def request(self,method,path,body=None,binary=None,request_id=None):
        ident=request_id or uuid.uuid4().hex
        header={'v':1,'id':ident,'method':method,'path':path}
        if body is not None:header['body']=body
        if binary is not None:
            if not 1024<=len(binary)<=BINARY_LIMIT:raise UsbError('Invalid firmware size')
            header.update(bytes=len(binary),sha256=hashlib.sha256(binary).hexdigest())
        wire=PREFIX+json.dumps(header,separators=(',',':'),ensure_ascii=False).encode()+b'\n'
        if len(wire)>HEADER_LIMIT+1:raise UsbError('Request JSON too large')
        # Bound incoming bursts even for a maximum-size JSON configuration.
        for i in range(0,len(wire),256):
            self.serial.write(wire[i:i+256])
            if len(wire)>256:time.sleep(.002)
        self.serial.flush()
        if binary is not None:
            response,payload=self._response(ident,time.monotonic()+self.timeout)
            if response['status']!=100:return response,payload
            if response.get('body',{}).get('upload')!='ready' or response['body'].get('received')!=0:raise UsbError('Invalid upload readiness')
            chunk=response.get('body',{}).get('chunkBytes')
            if not isinstance(chunk,int) or not 1<=chunk<=4096:raise UsbError('Invalid upload window')
            for i in range(0,len(binary),chunk):
                self.serial.write(binary[i:i+chunk])
                if i+chunk>=len(binary):self.serial.write(b'\n')
                self.serial.flush()
                response,payload=self._response(ident,time.monotonic()+self.timeout)
                if response['status']!=100:return response,payload
                if response.get('body',{}).get('received')!=min(i+chunk,len(binary)):raise UsbError('Upload acknowledgement mismatch')
            raise UsbError('Missing final upload result')
        return self._response(ident,time.monotonic()+self.timeout)
    def _response(self,ident,deadline):
        line=bytearray()
        while True:
            c=self._read(1,deadline)
            if c!=b'\n':
                line.extend(c)
                if len(line)>HEADER_LIMIT:raise UsbError('USB header too large')
                continue
            raw=bytes(line).strip();line.clear()
            if not raw.startswith(PREFIX):continue # startup log before the first framed session
            try:response=json.loads(raw[len(PREFIX):])
            except (ValueError,UnicodeError):raise UsbError('Corrupt USB response header') from None
            if response.get('v')!=1:raise UsbError('Unsupported USB response version')
            count=response.get('bytes',0)
            if not isinstance(count,int) or isinstance(count,bool) or not 0<=count<=BINARY_LIMIT:raise UsbError('Invalid response size')
            payload=self._read(count,deadline) if count else b''
            if count:
                if self._read(1,deadline)!=b'\n':raise UsbError('Invalid binary terminator')
                if hashlib.sha256(payload).hexdigest()!=response.get('sha256'):raise UsbError('Binary SHA-256 mismatch')
            if response.get('id') not in [ident,'']:continue
            if not isinstance(response.get('status'),int):raise UsbError('Missing USB response status')
            return response,payload

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--port',default='/dev/ttyACM0');p.add_argument('--timeout',type=float,default=30)
    p.add_argument('--json',help='JSON body; use --body-file for credentials or long configuration')
    p.add_argument('--body-file',type=Path);p.add_argument('--output',type=Path,help='Save binary response')
    p.add_argument('--upload',type=Path,help='Upload an application BIN to POST /api/v1/ota')
    p.add_argument('method',choices=['GET','POST']);p.add_argument('path')
    a=p.parse_args()
    if a.json and a.body_file:p.error('Choose --json or --body-file')
    body=json.loads(a.body_file.read_text() if a.body_file else a.json) if a.json or a.body_file else None
    binary=a.upload.read_bytes() if a.upload else None
    with UsbClient(a.port,a.timeout) as c:response,data=c.request(a.method,a.path,body,binary)
    if data:
        if not a.output:p.error('Binary response requires --output')
        a.output.write_bytes(data)
    print(json.dumps(response,ensure_ascii=False,indent=2))
    return 0 if 200<=response['status']<300 else 1
if __name__=='__main__':
    try:sys.exit(main())
    except (UsbError,OSError,ValueError) as e:print(str(e),file=sys.stderr);sys.exit(1)
