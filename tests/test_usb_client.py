#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
import hashlib,importlib.util,json,unittest
from pathlib import Path
spec=importlib.util.spec_from_file_location('usb',Path(__file__).resolve().parents[1]/'tools/usb_api.py');usb=importlib.util.module_from_spec(spec);spec.loader.exec_module(usb)
class Serial:
 def __init__(self,data):self.data=bytearray(data);self.written=bytearray()
 def read(self,n):n=min(n,3);v=bytes(self.data[:n]);del self.data[:n];return v
 def write(self,b):self.written.extend(b);return len(b)
 def flush(self):pass
 def close(self):pass
def packet(id='test',payload=b'',**fields):
 d=dict(v=1,id=id,status=200,body={'devices':[]},bytes=len(payload),**fields)
 if payload:d['sha256']=hashlib.sha256(payload).hexdigest()
 return b'@USC '+json.dumps(d).encode()+b'\n'+payload+(b'\n' if payload else b'')
class Tests(unittest.TestCase):
 def test_fragmented_and_boot_log(self):
  s=Serial(b'I (100) boot ready\r\n'+packet('old')+packet());c=usb.UsbClient(serial_port=s)
  r,b=c.request('GET','/api/v1/state',request_id='test');self.assertEqual(r['body'],{'devices':[]});self.assertFalse(b)
 def test_binary_and_upload(self):
  image=bytes(range(256))*8;s=Serial(packet(payload=image));c=usb.UsbClient(serial_port=s)
  r,b=c.request('GET','/api/v1/frame',request_id='test');self.assertEqual(b,image)
  def ack(received):
   return b'@USC '+json.dumps(dict(v=1,id='test',status=100,body=dict(chunkBytes=1024,received=received,upload='ready' if received==0 else 'continue'),bytes=0)).encode()+b'\n'
  s=Serial(ack(0)+ack(1024)+packet());c=usb.UsbClient(serial_port=s)
  r,b=c.request('POST','/api/v1/ota',binary=image,request_id='test');self.assertEqual(r['status'],200)
  line,body=bytes(s.written).split(b'\n',1);h=json.loads(line[5:]);self.assertEqual(h['sha256'],hashlib.sha256(image).hexdigest());self.assertEqual(body,image+b'\n')
 def test_upload_rejected_before_data(self):
  s=Serial(b'@USC '+json.dumps(dict(v=1,id='test',status=400,body=dict(error='image_size'),bytes=0)).encode()+b'\n')
  r,b=usb.UsbClient(serial_port=s).request('POST','/api/v1/ota',binary=bytes(2048),request_id='test')
  self.assertEqual(r['status'],400);self.assertNotIn(bytes(2048),s.written)
 def test_checksum(self):
  s=Serial(packet(payload=b'abc').replace(b'abc\n',b'abd\n'));c=usb.UsbClient(serial_port=s)
  with self.assertRaisesRegex(usb.UsbError,'SHA-256'):c.request('GET','/api/v1/frame',request_id='test')
 def test_invalid_length(self):
  for n in [-1,True,usb.BINARY_LIMIT+1,'100']:
   d=dict(v=1,id='test',status=200,bytes=n);s=Serial(b'@USC '+json.dumps(d).encode()+b'\n')
   with self.assertRaises(usb.UsbError):usb.UsbClient(serial_port=s).request('GET','/api/v1/frame',request_id='test')
 def test_error_and_size(self):
  s=Serial(packet(id='',error='bad'));r,b=usb.UsbClient(serial_port=s).request('GET','/api/v1/state');self.assertEqual(r['id'],'')
  s=Serial(b'');c=usb.UsbClient(serial_port=s,timeout=.002)
  with self.assertRaises(usb.UsbError):c.request('GET','/api/v1/state')
  with self.assertRaises(usb.UsbError):c.request('POST','/api/v1/ota',binary=b'short')
if __name__=='__main__':unittest.main()
