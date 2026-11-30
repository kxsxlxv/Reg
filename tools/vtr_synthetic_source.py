#!/usr/bin/env python3
"""Independent, loopback-only RTSP/RTP + RGF1/KGT1 + VTR qualification source.

The H264 fixture is one synthetic 1920x1080 IDR with a white 200x150 rectangle.
Generated with ffmpeg/libx264 baseline, ultrafast, zerolatency, keyint=1,
from color=0x203040 and drawbox=x=500:y=300:w=200:h=150:color=white:t=fill.
Only SPS/PPS/IDR NALs are retained. No external binaries or media downloads.
This intentionally implements the wire format independently of Reg.
"""
import argparse
import base64
import json
import pathlib
import re
import socket
import struct
import subprocess
import threading
import time
import zlib

W, H, FPS = 1920, 1080, 60
SESSION, EPOCH = 42, 0x123456789ABCDEF
RGF_UUID = bytes.fromhex("7f533b8d1a914c2d9f6a524547464944")
KGT_UUID = bytes.fromhex("6242b358d30d484a9ef75e3f9c241b07")
FIXTURE = "eNpjYGBgTHc6oHWHvUGpLobFgYGBmQFIyCkf43nAAJTLOMd/AkSndrRYCXYxMGlsPMCwpIBBfYBAbOn1UTSKRtEoGiSoAVw6Mph0dDgvlFjAoNQtw8DlzsBUNDBgNEaIQDFhDBwMTEwHGA5UbC47MH1/3t/fkjx7zzTUHAk6bvEpXfrxZN1cOEi6wiDAwMJ6gLHhYdnb22Y5N3eXvZ1tzvBe+p3lydfrdlEVaR4WOSub8c1Grt0bAUQe3kry42tfvHE5lW3bVQVjzZtHZZNfIuyoonIgwUPh5UtqBz88FJaPBjWVgnoPpHSUDFISeOGmwcCx6DgD08QDDHPwgzTmBobWFwwcAQ0MzUBNl9U4HAoFNCYdU9kosLEjouMtoj0o2fCAQbGCgUlEgUHhBAPfMg5VoY9MRxw2CiepHeg/nvKEagCH/3bEOjAyMDN35247yPf7/b4zPNYGzQ0MDRIMHOKSBw8wOPAwsHD3wEX+n+toEntorX82sLN2LRys0VvA0MDIeNTkts+W275bTusafyhgEGBiYGT6bP/r8Dl9d6qnxlE0ikbRKMKFPkBKbc45o53+UTSKRtGQ7przrBgtxkbRKBpFowitgAQAhiUwKg=="
NAL = [n for n in re.split(b"\x00\x00\x00\x01", zlib.decompress(base64.b64decode(FIXTURE))) if n]
SPS, PPS = NAL[:2]
IDR = NAL[2:]
assert SPS[0] & 31 == 7 and PPS[0] & 31 == 8 and all(n[0] & 31 == 5 for n in IDR)
assert len(KGT_UUID) == len(RGF_UUID) == 16

def table_crc():
    table = []
    for value in range(256):
        for _ in range(8):
            value = (value >> 1) ^ (0x82F63B78 if value & 1 else 0)
        table.append(value)
    return table

CRC = table_crc()
def crc32c(data):
    value = 0xFFFFFFFF
    for b in data:
        value = (value >> 8) ^ CRC[(value ^ b) & 255]
    return value ^ 0xFFFFFFFF

assert crc32c(b"123456789") == 0xE3069283
def fnv(data):
    v = 14695981039346656037
    for b in data:
        v = ((v ^ b) * 1099511628211) & ((1 << 64) - 1)
    return v

def sei(uuid, payload):
    payload = uuid + payload
    rbsp = b"\x05" + b"\xff" * (len(payload) // 255) + bytes([len(payload) % 255]) + payload + b"\x80"
    out = bytearray(b"\x06")
    zeros = 0
    for b in rbsp:
        if zeros == 2 and b <= 3:
            out.append(3)
            zeros = 0
        out.append(b)
        zeros = zeros + 1 if b == 0 else 0
    return bytes(out)

def timestamp_ns(frame):
    return 1000000000 + frame * 1000000000 // FPS

def access_unit(frame):
    ns = timestamp_ns(frame)
    rgf = struct.pack("<4sHHQQQ", b"RGF1", 1, 32, EPOCH, frame, ns)
    gt = dict(type="KGT1", version=1, stream_epoch=EPOCH, frame_id=frame,
              source_time_ns=ns, status="ready", video_size=[W, H],
              surface_size=[W, H],
              objects=[dict(id="synthetic-01", visible=True, pixels=30000,
                            xyxy_video=[500, 300, 700, 450], range_m=1000-frame/2)])
    return [SPS, PPS, sei(RGF_UUID, rgf),
            sei(KGT_UUID, json.dumps(gt,separators=(",",":")).encode()), *IDR]

def fragments(frame, catalog_hash, items, magic):
    body = b"".join(items)
    ns = timestamp_ns(frame)
    payload = struct.pack("<4sHHIQQQIQQQIIHH", b"VTR1", 1, 76, 80+len(body),
                          SESSION, EPOCH, frame, frame & 0xFFFFFFFF,
                          catalog_hash, ns+1000, ns+2000, W, H, len(items), 0) + body
    payload += struct.pack("<I", crc32c(payload))
    count = (len(payload)+1151)//1152
    for i in range(count):
        datagram = struct.pack("<4sHHQQQIIHH",magic,1,44,SESSION,EPOCH,frame,
                               frame & 0xFFFFFFFF,len(payload),i,count)+payload[i*1152:(i+1)*1152]
        yield datagram + struct.pack("<I",crc32c(datagram))

def item(output_id, tag, body, observation=False):
    return struct.pack("<HBBI",output_id,tag,int(observation),len(body))+body

def core_items(frame):
    if frame % 13 == 0:
        return []
    label = b"synthetic"
    return [item(1,1,struct.pack("<QHBBBBHf4fH",1,0,1,2,0,1,0,.9,
                                  500,300,700,450,len(label))+label,True)]

# 1080 alternating horizontal rows, lossless U8 RLE, multiple UDP fragments.
RASTER = item(10,6,struct.pack("<IIB",W,H,1) +
              b"".join(struct.pack("<HB",W,255 if y%2==0 else 0) for y in range(H)))

def udp_pair():
    for _ in range(100):
        a,b = socket.socket(socket.AF_INET,socket.SOCK_DGRAM),socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        try:
            a.bind(("127.0.0.1",0))
            p=a.getsockname()[1]
            if p==65535: raise OSError("port")
            b.bind(("127.0.0.1",p+1))
            return a,b
        except OSError:
            a.close();b.close()
    raise RuntimeError("could not bind RTP/RTCP pair")

class Source:
    def __init__(self, catalog, vtr_port, frames=600, port=0):
        self.hash=fnv(pathlib.Path(catalog).read_bytes())
        self.vtr_port=vtr_port
        self.frames=frames
        self.listener=socket.socket()
        self.listener.bind(("127.0.0.1",port))
        self.listener.listen(1)
        self.listener.settimeout(.25)
        self.url=f"rtsp://127.0.0.1:{self.listener.getsockname()[1]}/synthetic"
        self.stop=threading.Event()
        self.sent=0
        self.error=None
        self.thread=threading.Thread(target=self.serve,daemon=True)
        self.thread.start()
    def close(self):
        self.stop.set()
        self.thread.join(3)
        self.listener.close()
        if self.thread.is_alive(): raise RuntimeError("RTSP fixture did not stop")
        if self.error: raise RuntimeError("RTSP fixture failed") from self.error
    def serve(self):
        try:
            while not self.stop.is_set():
                try: conn,_=self.listener.accept();break
                except socket.timeout: continue
            else: return
            with conn:
                conn.settimeout(.25)
                self.session(conn)
        except (BrokenPipeError,ConnectionResetError):
            pass
        except Exception as e:
            self.error=e
    def session(self, conn):
        rtp,rtcp=udp_pair()
        vtr=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        streaming=None
        client=None
        buf=b""
        try:
            while not self.stop.is_set():
                try:
                    part=conn.recv(8192)
                    if not part: break
                    buf+=part
                except socket.timeout: continue
                while b"\r\n\r\n" in buf:
                    request,buf=buf.split(b"\r\n\r\n",1)
                    lines=request.decode("ascii").split("\r\n")
                    method=lines[0].split()[0]
                    headers={k.lower():v.strip() for k,v in (line.split(":",1) for line in lines[1:] if ":" in line)}
                    fields={"CSeq":headers["cseq"]}
                    payload=b""
                    status="200 OK"
                    if method=="OPTIONS":
                        fields["Public"]="OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN, GET_PARAMETER"
                    elif method=="DESCRIBE":
                        sprop=base64.b64encode(SPS).decode()+","+base64.b64encode(PPS).decode()
                        payload=("\r\n".join(["v=0","o=- 1 1 IN IP4 127.0.0.1","s=Reg synthetic",
                            "c=IN IP4 127.0.0.1","t=0 0","a=control:*","m=video 0 RTP/AVP 96",
                            "a=rtpmap:96 H264/90000","a=framerate:60",
                            f"a=fmtp:96 packetization-mode=1;profile-level-id={SPS[1:4].hex()};sprop-parameter-sets={sprop}",
                            "a=control:trackID=0",""])).encode()
                        fields.update({"Content-Base":self.url+"/","Content-Type":"application/sdp"})
                    elif method=="SETUP":
                        m=re.search(r"client_port=(\d+)-(\d+)",headers.get("transport",""))
                        if not m: raise RuntimeError("fixture requires UDP RTP")
                        client=("127.0.0.1",int(m.group(1)))
                        port=rtp.getsockname()[1]
                        fields.update({"Session":"12345678;timeout=30","Transport":
                                       f"RTP/AVP/UDP;unicast;client_port={m.group(1)}-{m.group(2)};server_port={port}-{port+1};ssrc=1234ABCD"})
                    elif method=="PLAY":
                        if client is None: raise RuntimeError("PLAY before SETUP")
                        fields.update({"Session":"12345678","Range":"npt=0.000-",
                                       "RTP-Info":f"url={self.url}/trackID=0;seq=1000;rtptime=91500"})
                    elif method in ("TEARDOWN","GET_PARAMETER"):
                        fields["Session"]="12345678"
                    else:
                        status="405 Method Not Allowed"
                    if payload: fields["Content-Length"]=str(len(payload))
                    response=f"RTSP/1.0 {status}\r\n"+"".join(f"{k}: {v}\r\n" for k,v in fields.items())+"\r\n"
                    conn.sendall(response.encode()+payload)
                    if method=="PLAY" and streaming is None:
                        streaming=threading.Thread(target=self.stream,args=(rtp,vtr,client),daemon=True)
                        streaming.start()
                    if method=="TEARDOWN": return
        finally:
            self.stop.set()
            if streaming: streaming.join(2)
            rtp.close();rtcp.close();vtr.close()
    def stream(self,rtp,vtr,client):
        try:
            seq=1000
            start=time.perf_counter()
            for f in range(1,self.frames+1):
                if self.stop.wait(max(0,start+(f-1)/FPS-time.perf_counter())): break
                if f%17:
                    for p in fragments(f,self.hash,core_items(f),b"VTF1"):
                        vtr.sendto(p,("127.0.0.1",self.vtr_port))
                    packets=list(fragments(f,self.hash,[RASTER],b"VTA1"))
                    # Explicitly lose the middle chunk, not the whole scene.
                    for i,p in enumerate(packets):
                        if f%11==0 and i==1: continue
                        vtr.sendto(p,("127.0.0.1",self.vtr_port))
                # RFC6184 non-interleaved packetization, single NAL or FU-A.
                nalus=access_unit(f)
                for j,n in enumerate(nalus):
                    if len(n)<=1150:
                        payloads=[n]
                    else:
                        rest=n[1:]
                        chunks=[rest[k:k+1148] for k in range(0,len(rest),1148)]
                        payloads=[bytes([(n[0]&0xe0)|28,(n[0]&31)|(0x80 if k==0 else 0)|
                                         (0x40 if k==len(chunks)-1 else 0)])+chunk for k,chunk in enumerate(chunks)]
                    for k,p in enumerate(payloads):
                        marker=j==len(nalus)-1 and k==len(payloads)-1
                        packet=struct.pack("!BBHII",0x80,96|(0x80 if marker else 0),seq&65535,90000+1500*f,0x1234ABCD)+p
                        rtp.sendto(packet,client)
                        seq+=1
                self.sent=f
        except Exception as e:
            if not self.stop.is_set(): self.error=e

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog",required=True)
    parser.add_argument("--vtr-port",type=int,default=50010)
    parser.add_argument("--rtsp-port",type=int,default=8554)
    parser.add_argument("--frames",type=int,default=600)
    parser.add_argument("--probe",help="Run qualification executable against ephemeral ports")
    parser.add_argument("--evidence",help="Metrics JSON path for --probe")
    args=parser.parse_args()
    if args.probe:
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
            s.bind(("127.0.0.1",0));args.vtr_port=s.getsockname()[1]
        args.rtsp_port=0
        if not args.evidence: parser.error("--probe requires --evidence")
    source=Source(args.catalog,args.vtr_port,args.frames,args.rtsp_port)
    print(f"{source.url} | VTR port {args.vtr_port} session {SESSION} hash {source.hash:016x}",flush=True)
    try:
        if args.probe:
            subprocess.run([args.probe,source.url,str(args.vtr_port),args.catalog,args.evidence],check=True,timeout=60)
        else:
            while source.thread.is_alive(): source.thread.join(.25)
    except KeyboardInterrupt:
        pass
    finally:
        source.close()
    print(f"synthetic source sent {source.sent} video frames",flush=True)
if __name__=="__main__":
    main()
